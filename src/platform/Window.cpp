// Win32 window (Linux: WindowSdl.cpp)
#include "platform/Window.h"

#include <vulkan/vulkan_win32.h>
#include <dwmapi.h>   // holdBack
#include <shellapi.h> // DragAcceptFiles, WM_DROPFILES
#include <shobjidl.h> // IFileOpenDialog (chooseFolder)
#include <xinput.h>   // gamepads
#include <hidsdi.h>   // the motors of a gamepad of the PlayStation

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <thread>

#include "core/Log.h"
#include "renderer/vulkan/VkCheck.h"

static const wchar_t* kClassName = L"best3dgame";

// Cursor of the system for a shape (Window::setCursor)
static HCURSOR systemCursor(CursorShape shape) {
    switch (shape) {
    case CursorShape::ResizeHorizontal: return LoadCursor(nullptr, IDC_SIZEWE);
    case CursorShape::ResizeVertical: return LoadCursor(nullptr, IDC_SIZENS);
    case CursorShape::Move: return LoadCursor(nullptr, IDC_SIZEALL);
    case CursorShape::Hand: return LoadCursor(nullptr, IDC_HAND);
    default: return LoadCursor(nullptr, IDC_ARROW);
    }
}

// Further windows (createExtra): the main window begins their input frames (their messages reach them through
// their own window procedure)
static std::vector<Window*>& extraWindows() {
    static std::vector<Window*> windows;
    return windows;
}

static std::wstring widen(const char* utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 1, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    w.resize(wcslen(w.c_str()));
    return w;
}

static std::string narrow(const wchar_t* wide) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? (size_t)n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wide, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// Shows the dialog and waits for it. S_OK with the folder, ERROR_CANCELLED as an HRESULT, or what went wrong
static HRESULT askForFolder(HWND owner, const std::wstring& title, std::string& folder) {
    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) return hr;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title.c_str());
    hr = dialog->Show(owner);
    IShellItem* item = nullptr;
    if (SUCCEEDED(hr)) hr = dialog->GetResult(&item);
    PWSTR path = nullptr;
    if (SUCCEEDED(hr)) hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
    if (SUCCEEDED(hr)) folder = narrow(path);
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
    return hr;
}

bool Window::chooseFolder(const std::string& title) {
    if (hidden_ || !hwnd_ || folderChoice_) return false;
    folderChoice_ = std::make_shared<FolderChoice>();
    // A thread of its own: the dialog runs its own message loop until it is closed, the window goes on drawing
    std::thread([choice = folderChoice_, owner = hwnd_, wide = widen(title.c_str())] {
        std::string folder;
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(hr)) {
            hr = askForFolder(owner, wide, folder);
            CoUninitialize();
        }
        if (SUCCEEDED(hr)) choice->finish(FolderAnswer::Chosen, std::move(folder));
        else choice->finish(hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? FolderAnswer::None : FolderAnswer::Failed);
    }).detach();
    return true;
}

void Window::create(const char* titleUtf8, int clientWidth, int clientHeight, const std::string& monitor,
                    DisplayMode mode, bool maximized, bool ownTitleBar) {
    ownTitleBar_ = ownTitleBar; // before CreateWindow: WM_NCCALCSIZE already arrives while creating
    const std::wstring title = widen(titleUtf8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    hinstance_ = GetModuleHandleW(nullptr);

    const WNDCLASSEXW wc{
        .cbSize = sizeof(WNDCLASSEXW),
        .style = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc = &Window::staticWndProc,
        .hInstance = hinstance_,
        .hIcon = LoadIconW(hinstance_, MAKEINTRESOURCEW(1)), // (that of a finished game, editor/GameExport.cpp; else none)
        .hCursor = LoadCursor(nullptr, IDC_ARROW),
        .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH), // (what shows where nothing is drawn yet: not white)
        .lpszClassName = kClassName,
    };
    RegisterClassExW(&wc);

    RECT r{0, 0, clientWidth, clientHeight};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    // Requested monitor (device name as monitorName()): window centered on its work area
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (!monitor.empty()) {
        struct Search {
            std::wstring name;
            RECT         work{};
            bool         found = false;
        } search{widen(monitor.c_str())};
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            auto& s = *reinterpret_cast<Search*>(data);
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(m, &info) && s.name == info.szDevice) {
                s.work = info.rcWork;
                s.found = true;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        if (search.found) {
            x = (search.work.left + search.work.right - (r.right - r.left)) / 2;
            y = (search.work.top + search.work.bottom - (r.bottom - r.top)) / 2;
        }
    }
    CreateWindowExW(0, kClassName, title.c_str(), WS_OVERLAPPEDWINDOW, x, y, r.right - r.left, r.bottom - r.top, nullptr,
                    nullptr, hinstance_, this);
    if (!hwnd_) fatal("CreateWindow failed.");
    // Created no larger than the desktop; now WM_GETMINMAXINFO reaches this object and allows more
    if (hidden_) SetWindowPos(hwnd_, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    DragAcceptFiles(hwnd_, TRUE); // files dragged onto the window arrive as WM_DROPFILES (editor: import)
    // Own title bar: have the frame computed anew once (WM_NCCALCSIZE with the final window)
    if (ownTitleBar_) SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);

    const RAWINPUTDEVICE rid{
        .usUsagePage = 0x01, // Generic Desktop
        .usUsage = 0x02,     // mouse
        .hwndTarget = hwnd_,
    };
    if (!RegisterRawInputDevices(&rid, 1, sizeof rid)) fatal("RegisterRawInputDevices failed.");
    // Gamepads that XInput does not know (PlayStation) report as raw bytes too; the game runs without them
    const RAWINPUTDEVICE pads{.usUsagePage = 0x01, .usUsage = 0x05, .dwFlags = RIDEV_DEVNOTIFY, .hwndTarget = hwnd_};
    if (!RegisterRawInputDevices(&pads, 1, sizeof pads)) logInfo("Gamepads without XInput are not available.");

    // Maximized on the monitor it now sits on. Windows may replace the first ShowWindow with the caller's start mode
    // (shortcut "Normal") – then a second time
    if (hidden_) return; // (test run without a window on the screen: it exists, but is never shown)
    if (showLater_) { // it already has the place and size of its display mode, reveal() shows it
        maximizedAtReveal_ = maximized;
        setDisplayMode(mode);
        return;
    }
    ShowWindow(hwnd_, maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    if (maximized && !IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_MAXIMIZE);
    setDisplayMode(mode); // on the monitor the window now sits on
}

void Window::reveal() {
    if (!showLater_) return;
    showLater_ = false;
    if (hidden_ || !hwnd_) return;
    ShowWindow(hwnd_, maximizedAtReveal_ ? SW_SHOWMAXIMIZED : SW_SHOW);
    if (maximizedAtReveal_ && !IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_MAXIMIZE);
    SetForegroundWindow(hwnd_);
}

void Window::holdBack(bool held) {
    if (hidden_ || showLater_ || !hwnd_) return;
    // (without the animation of a window that becomes maximized: it would still run when the window is let go)
    const BOOL on = held ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &on, sizeof on);
    DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &on, sizeof on);
}

bool Window::isMaximized() const {
    WINDOWPLACEMENT placement{.length = sizeof(WINDOWPLACEMENT)};
    if (!hwnd_ || !GetWindowPlacement(hwnd_, &placement)) return false;
    return placement.showCmd == SW_SHOWMAXIMIZED ||
           (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED));
}

void Window::minimize() {
    if (hwnd_) ShowWindow(hwnd_, SW_MINIMIZE);
}

void Window::toggleMaximized() {
    if (hwnd_) ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
}

void Window::resize(int clientWidth, int clientHeight, bool maximized) {
    if (!hwnd_) return;
    if (maximized) {
        ShowWindow(hwnd_, SW_MAXIMIZE);
        return;
    }
    if (IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    // The frame around the drawing surface as it is now (an own title bar has none), then centered on the work area
    RECT outer{}, inner{};
    GetWindowRect(hwnd_, &outer);
    GetClientRect(hwnd_, &inner);
    const int w = clientWidth + (outer.right - outer.left) - (inner.right - inner.left);
    const int h = clientHeight + (outer.bottom - outer.top) - (inner.bottom - inner.top);
    MONITORINFO info{.cbSize = sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info);
    const RECT& work = info.rcWork;
    const int x = work.left + std::max(0, (int)(work.right - work.left - w) / 2);
    const int y = work.top + std::max(0, (int)(work.bottom - work.top - h) / 2);
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    resized_ = true;
}

// Fullscreen and borderless switch the window to WS_POPUP: no frame to replace there
bool Window::ownFrameActive() const {
    return ownTitleBar_ && hwnd_ && (GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_THICKFRAME) != 0;
}

void Window::createExtra(const char* titleUtf8, int clientWidth, int clientHeight) {
    extra_ = true;
    hinstance_ = GetModuleHandleW(nullptr);
    RECT r{0, 0, clientWidth, clientHeight};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    // (the window class of the main window; no raw mouse input: that stays with the main window)
    CreateWindowExW(0, kClassName, widen(titleUtf8).c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                    r.right - r.left, r.bottom - r.top, nullptr, nullptr, hinstance_, this);
    if (!hwnd_) {
        logInfo("Could not create a further window.");
        return;
    }
    extraWindows().push_back(this);
    if (!hidden_) ShowWindow(hwnd_, SW_SHOW);
}

void Window::raise() {
    if (hwnd_) SetForegroundWindow(hwnd_);
}

void Window::hide() {
    if (hwnd_ && !hidden_) ShowWindow(hwnd_, SW_HIDE);
}

void Window::destroy() {
    if (extra_) { // a further window: only itself goes, the window class stays
        std::erase(extraWindows(), this);
        if (hwnd_) DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return;
    }
    setMouseCaptured(false);
    input_.onPadGone(); // nothing goes on vibrating without the program
    playVibration();
    closeMotors();
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    UnregisterClassW(kClassName, hinstance_);
}

void Window::setTitle(const char* title) { SetWindowTextW(hwnd_, widen(title).c_str()); }

void Window::setIcon(const std::vector<uint8_t>&, int, int) {} // (create takes the one of the program file)

std::string Window::monitorName() const {
    if (!hwnd_) return {};
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info)) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, info.szDevice, -1, nullptr, 0, nullptr, nullptr);
    std::string name(bytes > 0 ? bytes - 1 : 0, '\0');
    if (bytes > 1) WideCharToMultiByte(CP_UTF8, 0, info.szDevice, -1, name.data(), bytes, nullptr, nullptr);
    return name;
}

void Window::setDisplayMode(DisplayMode mode) {
    if (mode == displayMode_ || !hwnd_) return;
    // The place in windowed mode, maximized included (the editor usually is): to return to it
    if (displayMode_ == DisplayMode::Windowed) {
        windowedPlace_.length = sizeof(WINDOWPLACEMENT);
        GetWindowPlacement(hwnd_, &windowedPlace_);
    }
    displayMode_ = mode;
    // (a test run without a window on the screen stays hidden, a window shown later waits for reveal)
    const bool  offScreen = hidden_ || showLater_;
    const DWORD visible = offScreen ? 0 : WS_VISIBLE;
    const UINT  show = offScreen ? 0 : SWP_SHOWWINDOW;
    if (mode == DisplayMode::Windowed) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_OVERLAPPEDWINDOW | visible);
        if (offScreen) windowedPlace_.showCmd = SW_HIDE;
        SetWindowPlacement(hwnd_, &windowedPlace_);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | show);
    } else {
        // Without a frame exactly over the screen the window currently sits on
        MONITORINFO info{.cbSize = sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info);
        const RECT& r = info.rcMonitor;
        SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_POPUP | visible);
        SetWindowPos(hwnd_, mode == DisplayMode::Fullscreen ? HWND_TOPMOST : HWND_NOTOPMOST, r.left, r.top,
                     r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | show);
    }
    resized_ = true;
    if (input_.isMouseCaptured()) clipCursorToClient();
}

void Window::waitForMessages() const { WaitMessage(); }

bool Window::hasFocus() const { return hidden_ ? pretended_ == Pretended::Front : GetForegroundWindow() == hwnd_; }

std::vector<const char*> Window::vulkanInstanceExtensions() const {
    return {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
}

VkSurfaceKHR Window::createVulkanSurface(VkInstance instance) const {
    const VkWin32SurfaceCreateInfoKHR ci{
        .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = hinstance_,
        .hwnd = hwnd_,
    };
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VK_CHECK(vkCreateWin32SurfaceKHR(instance, &ci, nullptr, &surface));
    return surface;
}

bool Window::processMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) closeRequested_ = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    refreshCursor();
    pollGamepad();
    playVibration();
    input_.beginFrame();
    for (Window* extra : extraWindows()) extra->input_.beginFrame();
    return !closeRequested_;
}

// Gamepad: its state goes to Input once per frame like the events of the keyboard. XInput answers for the controllers of
// the Xbox family and everything a tool maps onto them; only the first one found counts, and while none is plugged in the
// search runs only every two seconds (asking for a missing controller is slow). Without one a gamepad of the PlayStation
// counts, whose reports readHid() has taken in (in this order: with such a tool the same device is there twice)
void Window::pollGamepad() {
    if (!hwnd_ || GetForegroundWindow() != hwnd_) { // another program has the keyboard: nothing is held here
        if (padIndex_ >= 0 || sonyPad_) input_.onPadGone();
        padIndex_ = -1;
        padNextSearch_ = 0;
        sonyPad_ = nullptr; // (its reports go to the other program now)
        return;
    }
    const ULONGLONG now = GetTickCount64(); // ms
    auto useSony = [&] {
        if (!sonyPad_) return;
        for (int i = 0; i < input::kPadCodes; ++i) {
            const auto code = (InputCode)(input::kPadFirst + i);
            if (code <= input::kPadRight && code != input::kPadLT && code != input::kPadRT) input_.onPadButton(code, sonyState_.buttons[(size_t)i]);
        }
        for (int axis = 0; axis < input::kAxisCount; ++axis) input_.onPadAxis(axis, sonyState_.axes[(size_t)axis]);
        input_.setPadBattery(sonyState_.battery, sonyState_.charging);
    };
    if (padIndex_ < 0 && now < padNextSearch_) return useSony();
    XINPUT_STATE state{};
    int found = -1;
    if (padIndex_ >= 0 && XInputGetState((DWORD)padIndex_, &state) == ERROR_SUCCESS) found = padIndex_;
    for (DWORD i = 0; found < 0 && i < XUSER_MAX_COUNT; ++i)
        if (XInputGetState(i, &state) == ERROR_SUCCESS) found = (int)i;
    if (found < 0) {
        if (padIndex_ >= 0) input_.onPadGone();
        padIndex_ = -1;
        padNextSearch_ = now + 2000;
        if (sonyPad_) input_.setPadBrand(input::PadBrand::PlayStation);
        else input_.setPadBattery(-1);
        return useSony();
    }
    if (padIndex_ != found) {
        logInfo("Gamepad: controller {}", found + 1);
        input_.setPadBrand(input::PadBrand::Xbox);
        batteryNext_ = 0;
    }
    padIndex_ = found;
    if (now >= batteryNext_) { // (four levels, and they change slowly)
        batteryNext_ = now + 20'000;
        static constexpr int kPercent[] = {5, 30, 65, 100}; // BATTERY_LEVEL_EMPTY, LOW, MEDIUM, FULL
        XINPUT_BATTERY_INFORMATION battery{};
        const bool told = XInputGetBatteryInformation((DWORD)found, BATTERY_DEVTYPE_GAMEPAD, &battery) == ERROR_SUCCESS &&
                          (battery.BatteryType == BATTERY_TYPE_ALKALINE || battery.BatteryType == BATTERY_TYPE_NIMH);
        input_.setPadBattery(told ? kPercent[std::min<int>(battery.BatteryLevel, 3)] : -1);
    }
    static constexpr struct {
        WORD      mask;
        InputCode code;
    } kButtons[] = {
        {XINPUT_GAMEPAD_A, input::kPadA},
        {XINPUT_GAMEPAD_B, input::kPadB},
        {XINPUT_GAMEPAD_X, input::kPadX},
        {XINPUT_GAMEPAD_Y, input::kPadY},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, input::kPadLB},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, input::kPadRB},
        {XINPUT_GAMEPAD_BACK, input::kPadBack},
        {XINPUT_GAMEPAD_START, input::kPadStart},
        {XINPUT_GAMEPAD_LEFT_THUMB, input::kPadLeftStick},
        {XINPUT_GAMEPAD_RIGHT_THUMB, input::kPadRightStick},
        {XINPUT_GAMEPAD_DPAD_UP, input::kPadUp},
        {XINPUT_GAMEPAD_DPAD_DOWN, input::kPadDown},
        {XINPUT_GAMEPAD_DPAD_LEFT, input::kPadLeft},
        {XINPUT_GAMEPAD_DPAD_RIGHT, input::kPadRight},
    };
    const XINPUT_GAMEPAD& pad = state.Gamepad;
    for (const auto& button : kButtons) input_.onPadButton(button.code, (pad.wButtons & button.mask) != 0);
    input_.onPadAxis(input::kAxisLeftTrigger, (float)pad.bLeftTrigger / 255.0f);
    input_.onPadAxis(input::kAxisRightTrigger, (float)pad.bRightTrigger / 255.0f);
    // Sticks: -32768..32767; XInput counts up as positive, Input down (as the other platforms report it)
    auto axis = [](SHORT value) { return value < -32767 ? -1.0f : (float)value / 32767.0f; };
    input_.onPadAxis(input::kAxisLeftX, axis(pad.sThumbLX));
    input_.onPadAxis(input::kAxisLeftY, -axis(pad.sThumbLY));
    input_.onPadAxis(input::kAxisRightX, axis(pad.sThumbRX));
    input_.onPadAxis(input::kAxisRightY, -axis(pad.sThumbRY));
}

// The motors run until they are told otherwise, so only a change is sent - also "stop" once another window has the
// keyboard or the gamepad in use has changed
void Window::playVibration() {
    const ULONGLONG now = GetTickCount64();
    const Input::Vibration wish = input_.nextVibration(vibrationAt_ ? (float)(now - vibrationAt_) / 1000.0f : 0.0f);
    vibrationAt_ = now;
    auto step = [](float share) { return (unsigned)(share * 255.0f + 0.5f); };
    const unsigned level = step(wish.strong) << 8 | step(wish.weak);

    const bool xinput = padIndex_ >= 0;
    if (xinputMotors_ >= 0 && (xinputMotors_ != padIndex_ || !level)) {
        XINPUT_VIBRATION still{};
        XInputSetState((DWORD)xinputMotors_, &still);
        xinputMotors_ = -1;
        xinputLevel_ = 0;
    }
    if (xinput && level != xinputLevel_) {
        XINPUT_VIBRATION run{.wLeftMotorSpeed = (WORD)((level >> 8) * 257), .wRightMotorSpeed = (WORD)((level & 0xFF) * 257)};
        if (XInputSetState((DWORD)padIndex_, &run) == ERROR_SUCCESS) xinputMotors_ = padIndex_, xinputLevel_ = level;
    }

    SonyMotors& m = motors_;
    if (!xinput && sonyPad_ && level && m.device != sonyPad_ && !openMotors()) return;
    if (m.file == INVALID_HANDLE_VALUE) return;
    if (m.writing) {
        DWORD written = 0;
        if (!GetOverlappedResult(m.file, &m.write, &written, FALSE)) {
            if (GetLastError() != ERROR_IO_INCOMPLETE) closeMotors(); // (switched off, out of reach)
            return;                                                   // still under way: the next frame sends the rest
        }
        m.writing = false;
    }
    const unsigned sonyLevel = !xinput && sonyPad_ == m.device ? level : 0;
    if (sonyLevel == m.level) return;
    const playstation::MotorReport report =
        playstation::motors(m.model, m.cable, (uint8_t)(sonyLevel >> 8), (uint8_t)sonyLevel, m.counter++);
    m.report.fill(0);
    std::copy_n(report.bytes.begin(), report.size, m.report.begin());
    m.write = {};
    if (!WriteFile(m.file, m.report.data(), std::max(m.size, (DWORD)report.size), nullptr, &m.write) &&
        GetLastError() != ERROR_IO_PENDING) {
        logInfo("Gamepad: it does not take the vibration (error {})", GetLastError());
        CloseHandle(m.file);
        m.file = INVALID_HANDLE_VALUE; // (device stays: not tried again with every effect)
        return;
    }
    m.writing = true;
    m.level = sonyLevel;
}

bool Window::openMotors() {
    closeMotors();
    motors_.device = sonyPad_;
    motors_.model = sonyModel_;
    motors_.cable = sonyCable_;
    wchar_t path[512]{};
    UINT    length = (UINT)std::size(path);
    if (GetRawInputDeviceInfoW(sonyPad_, RIDI_DEVICENAME, path, &length) == (UINT)-1) return false;
    const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        logInfo("Gamepad: no vibration, another program keeps it for itself (error {})", GetLastError());
        return false;
    }
    PHIDP_PREPARSED_DATA about = nullptr;
    HIDP_CAPS caps{};
    if (HidD_GetPreparsedData(file, &about)) {
        HidP_GetCaps(about, &caps);
        HidD_FreePreparsedData(about);
    }
    motors_.size = caps.OutputReportByteLength;
    if (motors_.size == 0 || motors_.size > motors_.report.size()) {
        CloseHandle(file);
        return false;
    }
    motors_.file = file;
    return true;
}

void Window::closeMotors() {
    if (motors_.file != INVALID_HANDLE_VALUE) {
        if (motors_.writing) { // the last word was "stop": let it arrive, but do not wait for a gamepad that is gone
            DWORD written = 0;
            if (!GetOverlappedResultEx(motors_.file, &motors_.write, &written, 100, FALSE)) {
                CancelIoEx(motors_.file, &motors_.write);
                GetOverlappedResult(motors_.file, &motors_.write, &written, TRUE);
            }
        }
        CloseHandle(motors_.file);
    }
    motors_.file = INVALID_HANDLE_VALUE;
    motors_.device = nullptr;
    motors_.writing = false;
    motors_.level = 0;
}

void Window::readHid(HRAWINPUT handle) {
    alignas(RAWINPUT) BYTE bytes[sizeof(RAWINPUT) + 1024]; // (a report of these gamepads has at most 547 bytes)
    UINT size = sizeof bytes;
    if (GetRawInputData(handle, RID_INPUT, bytes, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1) return;
    const auto& raw = *reinterpret_cast<const RAWINPUT*>(bytes);
    if (raw.header.dwType != RIM_TYPEHID || !raw.data.hid.dwCount || (sonyPad_ && raw.header.hDevice != sonyPad_)) return;
    if (!sonyPad_) { // the first one that reports is the one in use
        RID_DEVICE_INFO info{.cbSize = sizeof info};
        UINT infoSize = sizeof info;
        if (GetRawInputDeviceInfoW(raw.header.hDevice, RIDI_DEVICEINFO, &info, &infoSize) == (UINT)-1) return;
        const playstation::Model model = playstation::modelOf(info.hid.dwVendorId, info.hid.dwProductId);
        if (model == playstation::Model::None) return;
        if (model != sonyModel_) logInfo("Gamepad: {}", model == playstation::Model::DualSense ? "DualSense" : "DualShock 4");
        sonyModel_ = model;
        sonyState_ = {};
        sonyPad_ = raw.header.hDevice;
        sonyCable_ = playstation::byCable(raw.data.hid.dwSizeHid);
        if (padIndex_ < 0) input_.setPadBrand(input::PadBrand::PlayStation);
        if (!sonyCable_ && raw.data.hid.bRawData[0] == 0x01) askForLongReports(raw.header.hDevice);
    }
    // Several reports may come at once: the last one tells how things stand
    const RAWHID& hid = raw.data.hid;
    playstation::read(sonyModel_, {hid.bRawData + (size_t)hid.dwSizeHid * (hid.dwCount - 1), hid.dwSizeHid}, sonyState_);
}

// By Bluetooth such a gamepad sends short reports until a program reads its calibration - what the calibration says does not
// matter here. It keeps to the long ones until it is switched off (the first vibration has the same effect). The answer comes
// through the air and takes some milliseconds: not in the frame
void Window::askForLongReports(void* device) {
    wchar_t path[512]{};
    UINT    length = (UINT)std::size(path);
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, path, &length) == (UINT)-1) return;
    std::thread([name = std::wstring(path)] {
        const HANDLE file = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return; // (another program keeps it for itself: no battery, the rest works)
        PHIDP_PREPARSED_DATA about = nullptr;
        HIDP_CAPS caps{};
        if (HidD_GetPreparsedData(file, &about)) {
            HidP_GetCaps(about, &caps);
            HidD_FreePreparsedData(about);
        }
        std::array<uint8_t, 1024> calibration{0x05}; // the number of the report, the same for both models
        if (caps.FeatureReportByteLength > 0 && caps.FeatureReportByteLength <= calibration.size())
            HidD_GetFeature(file, calibration.data(), caps.FeatureReportByteLength);
        CloseHandle(file);
    }).detach();
}

void Window::clipCursorToClient() {
    RECT r;
    GetClientRect(hwnd_, &r);
    MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&r), 2);
    ClipCursor(&r);
}

void Window::setCursor(CursorShape shape) {
    if (shape == cursorShape_ || shape >= CursorShape::Count) return;
    cursorShape_ = shape;
    refreshCursor(); // (right away; WM_SETCURSOR keeps it on every further move)
}

// The system asks for the cursor only when the mouse moves (WM_SETCURSOR), and other windows set theirs meanwhile: a
// notification, a tool on top, the window that was in front. What it shows now is compared in every frame, so the arrow
// never stays over a picture that wants none
void Window::refreshCursor() {
    if (!hwnd_ || hidden_ || showLater_) return;
    RECT client;
    if (!GetClientRect(hwnd_, &client)) return;
    if (input_.isMouseCaptured()) { // the system lets go of the clipping whenever another window comes to the front
        RECT area = client, now{};
        MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&area), 2);
        const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const RECT desktop{left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
        RECT reachable{};
        if (IntersectRect(&reachable, &area, &desktop) && GetClipCursor(&now) && !EqualRect(&reachable, &now)) ClipCursor(&area);
    }
    POINT p;
    if (!GetCursorPos(&p) || (GetCapture() != hwnd_ && WindowFromPoint(p) != hwnd_)) return;
    // (at the edge of a window with a title bar of its own the system shows its arrows for resizing)
    if (ownFrameActive() && SendMessageW(hwnd_, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) != HTCLIENT) return;
    if (!ScreenToClient(hwnd_, &p) || !PtInRect(&client, p)) return;
    const HCURSOR want = pointerShown() ? systemCursor(cursorShape_) : nullptr;
    CURSORINFO shown{.cbSize = sizeof(CURSORINFO)};
    if (!GetCursorInfo(&shown) || shown.hCursor != want) SetCursor(want);
}

float Window::displayScale() const { return hwnd_ ? (float)GetDpiForWindow(hwnd_) / 96.0f : 1.0f; }

void Window::setMouseCaptured(bool captured) {
    captureWanted_ = captured;
    if (!captured) pointerHidden_ = false;
    applyCapture(captured);
}

void Window::applyCapture(bool captured) {
    if (hidden_) { // a test run without a window on the screen never has the focus: it plays as if it had the mouse
        if (captured && pretended_ == Pretended::Behind) return;
        input_.setCaptured(captured); // (so --hold, --walk and the like work), the real cursor stays untouched
        return;
    }
    if (captured && !hasFocus()) return;
    if (captured == input_.isMouseCaptured()) return;
    input_.setCaptured(captured);
    if (captured) {
        clipCursorToClient();
        // (it may have been moved while another window was in front, and does not have to move again to be known)
        POINT p;
        if (GetCursorPos(&p) && ScreenToClient(hwnd_, &p)) input_.placeCursor((float)p.x, (float)p.y);
    } else {
        ClipCursor(nullptr);
    }
    refreshCursor();
}

void Window::setMousePointer(bool pointer) {
    if (pointer == input_.isPointer()) return;
    input_.setPointer(pointer);
    refreshCursor();
}

void Window::setPointerHidden(bool hidden) {
    if (hidden == pointerHidden_) return;
    pointerHidden_ = hidden;
    refreshCursor();
}

int Window::clientWidth() const {
    RECT r{};
    GetClientRect(hwnd_, &r);
    return r.right - r.left;
}

int Window::clientHeight() const {
    RECT r{};
    GetClientRect(hwnd_, &r);
    return r.bottom - r.top;
}

std::string Window::clipboardText() const {
    if (hidden_) return testClipboard_;
    std::string text;
    if (!OpenClipboard(hwnd_)) return text;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(data))) {
            int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
            if (bytes > 1) {
                text.resize((size_t)bytes - 1);
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), bytes, nullptr, nullptr);
            }
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return text;
}

void Window::setClipboardText(const std::string& utf8) const {
    if (hidden_) {
        testClipboard_ = utf8;
        return;
    }
    const std::wstring wide = widen(utf8.c_str());
    if (!OpenClipboard(hwnd_)) return;
    EmptyClipboard();
    // The clipboard takes ownership of the memory (GlobalAlloc), we do not free it afterwards
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t))) {
        if (auto* dst = static_cast<wchar_t*>(GlobalLock(mem))) {
            memcpy(dst, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

LRESULT CALLBACK Window::staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->handleMessage(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_GETMINMAXINFO:
        if (!hidden_) break; // a window nobody sees (tests) may be larger than the screen
        reinterpret_cast<MINMAXINFO*>(lp)->ptMaxTrackSize = {16384, 16384};
        return 0;
    case WM_INPUT: {
        RAWINPUT ri;
        UINT size = sizeof ri;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            input_.onMouseMove((float)ri.data.mouse.lLastX, (float)ri.data.mouse.lLastY);
        } else {
            readHid(reinterpret_cast<HRAWINPUT>(lp));
        }
        break; // DefWindowProc must still run for WM_INPUT
    }
    case WM_INPUT_DEVICE_CHANGE:
        if (wp == GIDC_REMOVAL && sonyPad_ && reinterpret_cast<void*>(lp) == sonyPad_) { // switched off or out of reach
            sonyPad_ = nullptr;
            sonyModel_ = playstation::Model::None;
            if (padIndex_ < 0) { // (else one of the Xbox is in use)
                input_.onPadGone();
                input_.setPadBattery(-1);
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        input_.onClick((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (!input_.isMouseCaptured()) SetCapture(hwnd); // notice the release even outside the window
        return 0;
    case WM_LBUTTONUP:
        input_.onRelease((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    case WM_RBUTTONDOWN:
        input_.onRightClick((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        return 0;
    case WM_RBUTTONUP:
        input_.onRightRelease();
        return 0;
    case WM_MBUTTONDOWN: // middle button: arrives as the key VK_MBUTTON
    case WM_MBUTTONUP:
        input_.onKey(VK_MBUTTON, msg == WM_MBUTTONDOWN);
        return 0;
    case WM_XBUTTONDOWN: // side buttons of the mouse (back, forward): they arrive as the keys VK_XBUTTON1/2
    case WM_XBUTTONUP:
        input_.onKey(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2, msg == WM_XBUTTONDOWN);
        return TRUE; // (as the documentation of these messages asks)
    case WM_MOUSEWHEEL:
        input_.onWheel((float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA);
        return 0;
    case WM_MOUSEMOVE:
        input_.onCursor((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        return 0;
    case WM_NCCALCSIZE: {
        // Own title bar: the drawing surface reaches up to the top edge of the window (no system title bar). Left,
        // right and bottom the system's invisible resize edges stay as they are – they also carry the shadow and
        // the snapping. lp points to the window rectangle in both forms of the message (RECT or NCCALCSIZE_PARAMS,
        // whose first member it is); what is left of it is the drawing surface
        if (!ownFrameActive()) break;
        const UINT dpi = GetDpiForWindow(hwnd);
        const int  padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        const int  frameX = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + padding;
        const int  frameY = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + padding;
        RECT*      r = reinterpret_cast<RECT*>(lp);
        r->left += frameX;
        r->right -= frameX;
        r->bottom -= frameY;
        // Maximized, the window sticks out of the screen by the frame on all sides, also at the top
        WINDOWPLACEMENT placement{.length = sizeof(WINDOWPLACEMENT)};
        if (GetWindowPlacement(hwnd, &placement) && placement.showCmd == SW_SHOWMAXIMIZED) r->top += frameY;
        return 0;
    }
    case WM_NCHITTEST: {
        // Own title bar: the top edge resizes, the bar itself moves the window (the system then also handles double
        // click, snapping to screen edges and the window menu); everything else as usual
        if (!ownFrameActive()) break;
        const LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
        POINT         p{(short)LOWORD(lp), (short)HIWORD(lp)}; // screen
        ScreenToClient(hwnd, &p);
        RECT client{};
        GetClientRect(hwnd, &client);
        const UINT dpi = GetDpiForWindow(hwnd);
        const int  border = IsZoomed(hwnd) ? 0 : GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
                                                      GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        // The system's side edges also run next to our top edge: corners there
        if (hit == HTLEFT && p.y < border * 2) return HTTOPLEFT;
        if (hit == HTRIGHT && p.y < border * 2) return HTTOPRIGHT;
        if (hit != HTCLIENT) return hit;
        switch (frameHitAt(p.x, p.y, client.right, client.bottom, border, false)) {
        case FrameHit::Top: return HTTOP;
        case FrameHit::Caption: return HTCAPTION;
        default: return HTCLIENT;
        }
    }
    case WM_NCMOUSEMOVE:
        // Over the own title bar the mouse counts as outside the drawing surface: report it anyway, otherwise a
        // button of the bar the mouse just left would stay highlighted
        if (ownFrameActive()) {
            POINT p{(short)LOWORD(lp), (short)HIWORD(lp)}; // screen
            ScreenToClient(hwnd, &p);
            input_.onCursor((float)p.x, (float)p.y);
        }
        break;
    case WM_KEYDOWN:
        input_.onKey((int)wp, true);
        return 0;
    case WM_CHAR:
        if (wp < 0xD800 || wp > 0xDFFF) input_.onChar((char32_t)wp); // ignore characters outside the BMP
        return 0;
    case WM_KEYUP:
        input_.onKey((int)wp, false);
        return 0;
    case WM_SYSKEYDOWN: // Alt, and keys pressed while it is held – the system still gets them (Alt+F4, Alt+Tab)
    case WM_SYSKEYUP:
        input_.onKey((int)wp, msg == WM_SYSKEYDOWN);
        break;
    case WM_SYSCOMMAND:
        // Alt alone would open the menu of the window (there is none): the input would hang until the next key
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) return 0;
        break;
    case WM_ACTIVATEAPP:
        // Fullscreen behaves like an exclusive mode: minimize when switching to another program (otherwise it always
        // stays on top of everything), restore when coming back
        if (displayMode_ == DisplayMode::Fullscreen) ShowWindow(hwnd, wp ? SW_RESTORE : SW_MINIMIZE);
        break;
    case WM_KILLFOCUS:
        loseFocus();
        return 0;
    case WM_DROPFILES: {
        const HDROP drop = (HDROP)wp;
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            std::wstring wide(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            DragQueryFileW(drop, i, wide.data(), (UINT)wide.size());
            std::string path = narrow(wide.c_str());
            if (!path.empty()) droppedFiles_.push_back(std::move(path));
        }
        DragFinish(drop);
        return 0;
    }
    case WM_SETCURSOR:
        // Over the drawing surface the program chooses the shape (setCursor) or none; at the frame the system keeps its own
        if (LOWORD(lp) != HTCLIENT) break;
        SetCursor(pointerShown() ? systemCursor(cursorShape_) : nullptr);
        return TRUE;
    case WM_SIZE:
        resized_ = true;
        minimized_ = (wp == SIZE_MINIMIZED);
        if (input_.isMouseCaptured()) clipCursorToClient();
        return 0;
    case WM_MOVE:
        if (input_.isMouseCaptured()) clipCursorToClient();
        return 0;
    case WM_CLOSE:
        closeRequested_ = true; // destroy the window only after the renderer cleanup
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
