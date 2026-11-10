#include "platform/Window.h"

#include "core/Log.h"

static const wchar_t* kClassName = L"best3dgame";

void Window::create(const wchar_t* title, int clientWidth, int clientHeight) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    hinstance_ = GetModuleHandleW(nullptr);

    const WNDCLASSEXW wc{
        .cbSize = sizeof(WNDCLASSEXW),
        .style = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc = &Window::staticWndProc,
        .hInstance = hinstance_,
        .hCursor = LoadCursor(nullptr, IDC_ARROW),
        .lpszClassName = kClassName,
    };
    RegisterClassExW(&wc);

    RECT r{0, 0, clientWidth, clientHeight};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    CreateWindowExW(0, kClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                    r.bottom - r.top, nullptr, nullptr, hinstance_, this);
    if (!hwnd_) fatal("CreateWindow fehlgeschlagen.");

    const RAWINPUTDEVICE rid{
        .usUsagePage = 0x01, // Generic Desktop
        .usUsage = 0x02,     // Maus
        .hwndTarget = hwnd_,
    };
    if (!RegisterRawInputDevices(&rid, 1, sizeof rid)) fatal("RegisterRawInputDevices fehlgeschlagen.");

    ShowWindow(hwnd_, SW_SHOW);
}

void Window::destroy() {
    setMouseCaptured(false);
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    UnregisterClassW(kClassName, hinstance_);
}

bool Window::processMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) closeRequested_ = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    input_.beginFrame();
    return !closeRequested_;
}

void Window::clipCursorToClient() {
    RECT r;
    GetClientRect(hwnd_, &r);
    MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&r), 2);
    ClipCursor(&r);
}

void Window::setMouseCaptured(bool captured) {
    if (captured && !hasFocus()) return;
    if (captured == input_.isMouseCaptured()) return;
    input_.setCaptured(captured);
    if (captured) {
        clipCursorToClient();
        SetCursor(nullptr);
    } else {
        ClipCursor(nullptr);
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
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
    case WM_INPUT: {
        RAWINPUT ri;
        UINT size = sizeof ri;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            input_.onMouseMove((float)ri.data.mouse.lLastX, (float)ri.data.mouse.lLastY);
        }
        break; // DefWindowProc muss für WM_INPUT trotzdem laufen
    }
    case WM_LBUTTONDOWN:
        input_.onClick((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (!input_.isMouseCaptured()) SetCapture(hwnd); // Loslassen auch außerhalb des Fensters mitbekommen
        return 0;
    case WM_LBUTTONUP:
        input_.onRelease((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    case WM_RBUTTONDOWN:
        input_.onRightClick((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        return 0;
    case WM_MOUSEMOVE:
        input_.onCursor((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        return 0;
    case WM_KEYDOWN:
        input_.onKey((int)wp, true);
        return 0;
    case WM_CHAR:
        if (wp < 0xD800 || wp > 0xDFFF) input_.onChar((char32_t)wp); // Zeichen außerhalb der BMP ignorieren
        return 0;
    case WM_KEYUP:
        input_.onKey((int)wp, false);
        return 0;
    case WM_KILLFOCUS:
        setMouseCaptured(false);
        input_.releaseAllKeys(); // KEYUP kommt nicht, wenn woanders losgelassen wird
        return 0;
    case WM_SETCURSOR:
        if (input_.isMouseCaptured() && LOWORD(lp) == HTCLIENT) {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_SIZE:
        resized_ = true;
        minimized_ = (wp == SIZE_MINIMIZED);
        if (input_.isMouseCaptured()) clipCursorToClient();
        return 0;
    case WM_MOVE:
        if (input_.isMouseCaptured()) clipCursorToClient();
        return 0;
    case WM_CLOSE:
        closeRequested_ = true; // Fenster erst nach dem Renderer-Cleanup zerstören
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
