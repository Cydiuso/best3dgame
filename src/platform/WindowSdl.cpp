// Linux window via SDL3 (X11 or Wayland). Windows: Window.cpp
#include "platform/Window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/System.h"
#include "platform/Keys.h"

namespace {

// Own title bar (Window::create with ownTitleBar), in window points
constexpr float    kResizeBorder = 6;     // width of the edge that resizes the window
constexpr uint64_t kDoubleClickMs = 500;  // second press on the bar within this time = double click
constexpr float    kDoubleClickSlop = 4;  // ... and at most this far from the first

void showFatalDialog(const char* message) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, programName().c_str(), message, nullptr);
}

// SDL key -> Windows virtual key code (what Input expects), 0 = ignore
int toVirtualKey(SDL_Keycode key) {
    if (key >= SDLK_A && key <= SDLK_Z) return 'A' + (int)(key - SDLK_A);
    if (key >= SDLK_0 && key <= SDLK_9) return '0' + (int)(key - SDLK_0);
    if (key >= SDLK_F1 && key <= SDLK_F12) return VK_F1 + (int)(key - SDLK_F1);
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return VK_NUMPAD0 + 1 + (int)(key - SDLK_KP_1);
    switch (key) {
    case SDLK_BACKSPACE: return VK_BACK;
    case SDLK_TAB: return VK_TAB;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return VK_RETURN;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT: return VK_SHIFT;
    case SDLK_LCTRL:
    case SDLK_RCTRL: return VK_CONTROL;
    case SDLK_LALT:
    case SDLK_RALT: return VK_MENU;
    case SDLK_ESCAPE:
    case SDLK_AC_BACK: return VK_ESCAPE; // Android: back button or gesture like Esc (pause, menu back)
    case SDLK_SPACE: return VK_SPACE;
    case SDLK_PAGEUP: return VK_PRIOR;
    case SDLK_PAGEDOWN: return VK_NEXT;
    case SDLK_END: return VK_END;
    case SDLK_HOME: return VK_HOME;
    case SDLK_LEFT: return VK_LEFT;
    case SDLK_UP: return VK_UP;
    case SDLK_RIGHT: return VK_RIGHT;
    case SDLK_DOWN: return VK_DOWN;
    case SDLK_INSERT: return VK_INSERT;
    case SDLK_DELETE: return VK_DELETE;
    case SDLK_PLUS:
    case SDLK_EQUALS:
    case SDLK_KP_PLUS: return VK_OEM_PLUS;
    case SDLK_MINUS:
    case SDLK_KP_MINUS: return VK_OEM_MINUS;
    case SDLK_LEFTBRACKET: return VK_OEM_4;
    case SDLK_RIGHTBRACKET: return VK_OEM_6;
    case SDLK_HASH:
    case SDLK_SLASH: return VK_OEM_2;
    case SDLK_KP_0: return VK_NUMPAD0; // (SDL orders the number pad 1..9, 0)
    default: return 0;
    }
}

// Button of a gamepad -> code of Input (core/InputCode.h), 0 = ignore
InputCode toPadCode(Uint8 button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return input::kPadA;
    case SDL_GAMEPAD_BUTTON_EAST: return input::kPadB;
    case SDL_GAMEPAD_BUTTON_WEST: return input::kPadX;
    case SDL_GAMEPAD_BUTTON_NORTH: return input::kPadY;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return input::kPadLB;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return input::kPadRB;
    case SDL_GAMEPAD_BUTTON_BACK: return input::kPadBack;
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return input::kPadBack; // (easier to find than the small button)
    case SDL_GAMEPAD_BUTTON_START: return input::kPadStart;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return input::kPadLeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return input::kPadRightStick;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return input::kPadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return input::kPadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return input::kPadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return input::kPadRight;
    default: return input::kNone;
    }
}

// Read the next character from UTF-8 (invalid bytes are skipped)
char32_t nextCodepoint(const char*& p) {
    const auto c = (unsigned char)*p++;
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
    if (extra < 0) return 0;
    char32_t cp = c & (0x3F >> extra);
    for (int i = 0; i < extra; ++i) {
        const auto d = (unsigned char)*p;
        if ((d & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (d & 0x3F);
        ++p;
    }
    return cp;
}

} // namespace

void Window::create(const char* title, int clientWidth, int clientHeight, const std::string& monitor,
                    DisplayMode mode, bool maximized, bool ownTitleBar) {
    ownTitleBar_ = ownTitleBar;
    // Unaccelerated relative mouse motion (like raw input on Windows)
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");
    SDL_SetHint(SDL_HINT_APP_ID, appId_.c_str());
    if (hidden_) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen"); // no window on the screen (Vulkan: headless surface)
    if (!SDL_Init(SDL_INIT_VIDEO)) fatal("SDL_Init failed: {}", SDL_GetError());
    // Gamepads: SDL reports every one plugged in (now or later) as an event; the game runs without them too
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) logInfo("Gamepads are not available: {}", SDL_GetError());
    setFatalDialog(&showFatalDialog);

    // Requested monitor: create the window centered on it (SDL also uses this position for fullscreen)
    SDL_DisplayID display = 0;
    if (!monitor.empty()) {
        int count = 0;
        if (SDL_DisplayID* ids = SDL_GetDisplays(&count)) {
            for (int i = 0; i < count && !display; ++i)
                if (const char* name = SDL_GetDisplayName(ids[i]); name && monitor == name) display = ids[i];
            SDL_free(ids);
        }
    }
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, clientWidth);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, clientHeight);
    if (display) {
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    }
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                          SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                              (ownTitleBar ? SDL_WINDOW_BORDERLESS : 0) |
                              (maximized && mode == DisplayMode::Windowed ? SDL_WINDOW_MAXIMIZED : 0));
    maximized_ = maximized;
    // Fullscreen right at creation: then the request goes to the window manager together with the monitor before the
    // window first appears (KWin wants it that way; a fullscreen requested later lands on the monitor KWin put the
    // window on – usually the one with the mouse)
    if (mode != DisplayMode::Windowed) SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#ifdef __ANDROID__
    // Phone: always the whole screen without status and navigation bar (the display mode stays "window", so
    // checkFullscreen does not try to catch up on anything)
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#endif
    window_ = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!window_) fatal("Could not create the window: {}", SDL_GetError());
    if (ownTitleBar) {
        // Without the system's frame the window says itself which spots move and resize it; SDL asks on every mouse
        // movement and hands a press there to the window manager (X11 and Wayland) instead of to the program
        const auto hitTest = [](SDL_Window* window, const SDL_Point* area, void* data) -> SDL_HitTestResult {
            const Window& self = *static_cast<const Window*>(data);
            if (self.displayMode_ != DisplayMode::Windowed) return SDL_HITTEST_NORMAL;
            if (self.titleBarArmedAt((float)area->x, (float)area->y)) return SDL_HITTEST_NORMAL; // second press: a click
            const float scale = SDL_GetWindowPixelDensity(window);
            int w = 0, h = 0;
            SDL_GetWindowSizeInPixels(window, &w, &h);
            const bool maximizedNow = (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0;
            const int border = maximizedNow ? 0 : (int)std::lround(kResizeBorder * scale);
            switch (self.frameHitAt((int)((float)area->x * scale), (int)((float)area->y * scale), w, h, border, true)) {
            case FrameHit::Caption: return SDL_HITTEST_DRAGGABLE;
            case FrameHit::Left: return SDL_HITTEST_RESIZE_LEFT;
            case FrameHit::Right: return SDL_HITTEST_RESIZE_RIGHT;
            case FrameHit::Top: return SDL_HITTEST_RESIZE_TOP;
            case FrameHit::Bottom: return SDL_HITTEST_RESIZE_BOTTOM;
            case FrameHit::TopLeft: return SDL_HITTEST_RESIZE_TOPLEFT;
            case FrameHit::TopRight: return SDL_HITTEST_RESIZE_TOPRIGHT;
            case FrameHit::BottomLeft: return SDL_HITTEST_RESIZE_BOTTOMLEFT;
            case FrameHit::BottomRight: return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
            case FrameHit::Client: break;
            }
            return SDL_HITTEST_NORMAL;
        };
        if (!SDL_SetWindowHitTest(window_, hitTest, this)) {
            // Then the window could neither be moved nor resized: rather with the system's frame
            logInfo("Own title bar not possible ({}), using the system's", SDL_GetError());
            SDL_SetWindowBordered(window_, true);
            ownTitleBar_ = false;
        }
    }
    if (mode != DisplayMode::Windowed) {
        if (mode == DisplayMode::Fullscreen) setExclusiveMode(display ? display : SDL_GetDisplayForWindow(window_));
        displayMode_ = mode;
        fullscreenTries_ = 0;
        // KDE takes the fullscreen back within the first second; checking only starts once the main loop runs (after
        // loading the world) – hence longer
        fullscreenCheckUntil_ = SDL_GetTicks() + 10000;
        fullscreenNextCheck_ = 0;
        wantedDisplay_ = display; // KWin puts the window on the active monitor when it is first shown (checkFullscreen)
    }
    // Text input only when needed (requestTextInput), otherwise an input method swallows the keys
    SDL_StopTextInput(window_);
}

namespace {
// Further windows (createExtra): the main window hands them their events and begins their input frames
std::vector<Window*>& extraWindows() {
    static std::vector<Window*> windows;
    return windows;
}
} // namespace

void Window::createExtra(const char* title, int clientWidth, int clientHeight) {
    extra_ = true;
    window_ = SDL_CreateWindow(title, clientWidth, clientHeight,
                               SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) {
        logInfo("Could not create a further window: {}", SDL_GetError());
        return;
    }
    SDL_StopTextInput(window_); // only when needed, like the main window
    extraWindows().push_back(this);
}

void Window::raise() {
    if (window_) SDL_RaiseWindow(window_);
}

void Window::hide() {
    if (window_ && !hidden_) SDL_HideWindow(window_);
}

void Window::destroy() {
    if (extra_) { // a further window: only itself goes, the window system stays
        std::erase(extraWindows(), this);
        if (window_) SDL_DestroyWindow(window_);
        window_ = nullptr;
        return;
    }
    setMouseCaptured(false);
    setFatalDialog(nullptr);
    if (window_) {
        if (textInputActive_) SDL_StopTextInput(window_);
        textInputActive_ = false;
        SDL_DestroyWindow(window_);
    }
    window_ = nullptr;
    SDL_Quit();
}

bool Window::processMessages() {
    // Did a text field request text input in the last frame? (per window: the further ones too)
    auto updateTextInput = [](Window& w) {
        const bool wantText = w.textInputRequested_;
        w.textInputRequested_ = false;
        if (wantText == w.textInputActive_ || !w.window_) return;
        if (wantText) SDL_StartTextInput(w.window_);
        else SDL_StopTextInput(w.window_);
        w.textInputActive_ = wantText;
    };
    updateTextInput(*this);
    for (Window* extra : extraWindows()) updateTextInput(*extra);

    // Every event goes to the window it belongs to; those without a window (quit) to this one
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        Window* target = this;
        if (SDL_Window* of = SDL_GetWindowFromEvent(&event))
            for (Window* extra : extraWindows())
                if (extra->window_ == of) target = extra;
        target->handleEvent(&event);
    }
    checkFullscreen();
    refreshCursor();
    // Vibration (Input::vibrate): only a change is sent; SDL stops by itself when the time given here is over
    const uint64_t now = SDL_GetTicks();
    Input::Vibration wish = input_.nextVibration(vibrationAt_ ? (float)(now - vibrationAt_) / 1000.0f : 0.0f);
    vibrationAt_ = now;
    if (!hasFocus()) wish = {};
    const auto strong = (uint16_t)(wish.strong * 65535.0f), weak = (uint16_t)(wish.weak * 65535.0f);
    if (const uint32_t level = (uint32_t)strong << 16 | weak; level != vibrationLevel_) {
        vibrationLevel_ = level;
        int count = 0;
        if (SDL_JoystickID* pads = SDL_GetGamepads(&count)) {
            for (int i = 0; i < count; ++i)
                if (SDL_Gamepad* pad = SDL_GetGamepadFromID(pads[i]))
                    SDL_RumbleGamepad(pad, strong, weak, (uint32_t)(Input::kLongestVibration * 1000));
            SDL_free(pads);
        }
    }
    // The battery of the gamepad used last (SDL knows it from the events of the device: asking costs nothing much)
    if (now >= batteryNext_) {
        batteryNext_ = now + 5000;
        int  percent = -1;
        bool charging = false;
        if (SDL_Gamepad* pad = padLast_ ? SDL_GetGamepadFromID(padLast_) : nullptr) {
            const SDL_PowerState power = SDL_GetGamepadPowerInfo(pad, &percent);
            charging = power == SDL_POWERSTATE_CHARGING;
            if (power != SDL_POWERSTATE_ON_BATTERY && power != SDL_POWERSTATE_CHARGED && !charging) percent = -1;
        }
        input_.setPadBattery(percent, charging);
    }
    input_.beginFrame();
    for (Window* extra : extraWindows()) extra->input_.beginFrame();
    return !closeRequested_;
}

// Check fullscreen: KDE (Wayland) takes it back shortly after startup – when first placing the window and once more
// about 1 s after program start –, SDL still reports it as fulfilled, and the window would stay small. Hence after
// every change compare the size with the monitor every 0.25 s for 5 s and toggle it off and on again if needed (by
// time, not by frames: very many fast frames arrive in the first second)
void Window::checkFullscreen() {
    const uint64_t now = SDL_GetTicks(); // ms
    if (displayMode_ == DisplayMode::Windowed || now > fullscreenCheckUntil_ || now < fullscreenNextCheck_) return;
    fullscreenNextCheck_ = now + 250;
    if (fullscreenTries_ >= 5) return;
    // Wrong monitor: KWin puts a new window on the active monitor when it is first shown, even if the fullscreen was
    // requested for another one – request again after showing, then KWin moves it
    const SDL_DisplayID current = SDL_GetDisplayForWindow(window_);
    if (wantedDisplay_ && current != wantedDisplay_) {
        ++fullscreenTries_;
        logInfo("Fullscreen on the wrong monitor, moving it");
        // As long as it is fullscreen, KWin ignores a new monitor: first off, position onto the monitor, on again
        SDL_SetWindowFullscreen(window_, false);
        SDL_SyncWindow(window_);
        SDL_SetWindowPosition(window_, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(wantedDisplay_),
                              (int)SDL_WINDOWPOS_CENTERED_DISPLAY(wantedDisplay_));
        if (displayMode_ == DisplayMode::Fullscreen) setExclusiveMode(wantedDisplay_);
        SDL_SetWindowFullscreen(window_, true);
        SDL_SyncWindow(window_);
        fullscreenCheckUntil_ = std::max(fullscreenCheckUntil_, now + 3000);
        resized_ = true;
        return;
    }
    int w = 0, h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    SDL_Rect bounds{};
    if (!SDL_GetDisplayBounds(current, &bounds) || (w >= bounds.w && h >= bounds.h)) return;
    ++fullscreenTries_;
    logInfo("Fullscreen not accepted ({}x{} instead of {}x{}), trying again", w, h, bounds.w, bounds.h);
    SDL_SetWindowFullscreen(window_, false);
    SDL_SyncWindow(window_);
    SDL_SetWindowFullscreen(window_, true);
    SDL_SyncWindow(window_);
    fullscreenCheckUntil_ = std::max(fullscreenCheckUntil_, now + 3000);
    resized_ = true;
}

void Window::waitForMessages() const { SDL_WaitEvent(nullptr); }

// Exclusive fullscreen in the mode the desktop has on this monitor (same resolution and refresh rate)
void Window::setExclusiveMode(uint32_t display) {
    SDL_DisplayMode exclusive{};
    const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
    const bool found = desktop && SDL_GetClosestFullscreenDisplayMode(display, desktop->w, desktop->h,
                                                                      desktop->refresh_rate, true, &exclusive);
    SDL_SetWindowFullscreenMode(window_, found ? &exclusive : nullptr);
}

void Window::setDisplayMode(DisplayMode mode) {
    if (mode == displayMode_ || !window_) return;
    displayMode_ = mode;
    wantedDisplay_ = 0; // switched in the menu: the monitor the window currently sits on
    if (mode == DisplayMode::Windowed) {
        SDL_SetWindowFullscreen(window_, false);
    } else {
        // Borderless: fullscreen in desktop mode (nullptr) on the monitor the window sits on; fullscreen: exclusive in
        // the desktop's mode (same resolution, no monitor mode switch)
        if (mode == DisplayMode::Fullscreen) setExclusiveMode(SDL_GetDisplayForWindow(window_));
        else SDL_SetWindowFullscreenMode(window_, nullptr);
        SDL_SetWindowFullscreen(window_, true);
    }
    SDL_SyncWindow(window_);
    resized_ = true;
    fullscreenTries_ = 0;
    fullscreenCheckUntil_ = SDL_GetTicks() + 5000; // check for 5 s (checkFullscreen)
    fullscreenNextCheck_ = SDL_GetTicks() + 250;
}

void Window::setTitle(const char* title) { SDL_SetWindowTitle(window_, title); }

void Window::setIcon(const std::vector<uint8_t>& rgba, int width, int height) {
    if (width <= 0 || height <= 0 || rgba.size() < (size_t)width * (size_t)height * 4) return;
    SDL_Surface* picture = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, (void*)rgba.data(), width * 4);
    if (!picture) return;
    SDL_SetWindowIcon(window_, picture); // (copied; a desktop that takes the icon from the .desktop file refuses it)
    SDL_DestroySurface(picture);
}

// (SDL shows the window when it is created: see setShowLater)
void Window::reveal() { showLater_ = false; }

void Window::holdBack(bool) {}

std::string Window::monitorName() const {
    const char* name = window_ ? SDL_GetDisplayName(SDL_GetDisplayForWindow(window_)) : nullptr;
    return name ? name : "";
}

int Window::clientWidth() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return w;
}

int Window::clientHeight() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return h;
}

bool Window::hasFocus() const {
    if (hidden_) return pretended_ == Pretended::Front;
    return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool Window::isMaximized() const {
    if (!window_) return false;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if (flags & SDL_WINDOW_MINIMIZED) return maximized_; // as it was before minimizing
    return (flags & SDL_WINDOW_MAXIMIZED) != 0;
}

void Window::minimize() {
    if (window_) SDL_MinimizeWindow(window_);
}

void Window::toggleMaximized() {
    if (!window_) return;
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window_);
    else SDL_MaximizeWindow(window_);
}

void Window::resize(int clientWidth, int clientHeight, bool maximized) {
    if (!window_) return;
    if (maximized) {
        SDL_MaximizeWindow(window_);
        return;
    }
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window_);
    // SDL sizes windows in points; the drawing surface may have more pixels (dense displays)
    const float density = std::max(SDL_GetWindowPixelDensity(window_), 0.25f);
    SDL_SetWindowSize(window_, (int)std::lround((float)clientWidth / density), (int)std::lround((float)clientHeight / density));
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    SDL_SetWindowPosition(window_, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display), (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    resized_ = true;
}

// A press on the own title bar went to the window manager (moving the window) – the program did not get it.
// X11 reports it (SDL_EVENT_WINDOW_HIT_TEST); under Wayland the window only loses the mouse at that moment
// (xdg_toplevel.move: "the surface will lose the focus of the device"), so leaving the window above the bar counts too
void Window::noteTitleBarPress() {
    if (!ownTitleBar_ || cursorX_ < 0) return;
    const float scale = SDL_GetWindowPixelDensity(window_);
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    if (frameHitAt((int)(cursorX_ * scale), (int)(cursorY_ * scale), w, h, 0, true) != FrameHit::Caption) return;
    titleBarPressAt_ = std::max<uint64_t>(SDL_GetTicks(), 1);
    titleBarPressX_ = cursorX_;
    titleBarPressY_ = cursorY_;
}

bool Window::titleBarArmedAt(float x, float y) const {
    return titleBarPressAt_ != 0 && SDL_GetTicks() - titleBarPressAt_ <= kDoubleClickMs &&
           std::abs(x - titleBarPressX_) <= kDoubleClickSlop && std::abs(y - titleBarPressY_) <= kDoubleClickSlop;
}

void Window::setCursor(CursorShape shape) {
    if (shape == cursorShape_ || shape >= CursorShape::Count) return;
    cursorShape_ = shape;
    // Cursors of the system, created when first needed (they live as long as the program)
    static constexpr SDL_SystemCursor kSystem[(int)CursorShape::Count] = {
        SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_EW_RESIZE, SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_MOVE,
        SDL_SYSTEM_CURSOR_POINTER};
    static SDL_Cursor* cursors[(int)CursorShape::Count] = {};
    SDL_Cursor*& cursor = cursors[(int)shape];
    if (!cursor) cursor = SDL_CreateSystemCursor(kSystem[(int)shape]);
    if (cursor) SDL_SetCursor(cursor);
}

float Window::displayScale() const {
    const float scale = window_ ? SDL_GetWindowDisplayScale(window_) : 0.0f;
    return scale > 0.0f ? scale : 1.0f;
}

void Window::setMouseCaptured(bool captured) {
    captureWanted_ = captured;
    if (!captured) setPointerHidden(false);
    applyCapture(captured);
}

void Window::applyCapture(bool captured) {
    if (!window_) return;
    if (hidden_) { // a test run without a window on the screen never has the focus: it plays as if it had the mouse
        if (captured && pretended_ == Pretended::Behind) return;
        input_.setCaptured(captured);
        return;
    }
    if (captured && !hasFocus()) return;
    if (captured == input_.isMouseCaptured()) return;
    input_.setCaptured(captured);
    if (captured && SDL_GetMouseFocus() == window_) { // (moved while another window was in front: known without moving again)
        float x = 0, y = 0;
        SDL_GetMouseState(&x, &y);
        const float scale = SDL_GetWindowPixelDensity(window_);
        input_.placeCursor(x * scale, y * scale);
    }
    // Relative mode hides and confines the cursor. Absolute input stays free to move.
    SDL_SetWindowRelativeMouseMode(window_, captured && !input_.isPointer());
}

void Window::setMousePointer(bool pointer) {
    if (pointer == input_.isPointer()) return;
    input_.setPointer(pointer);
    if (window_ && !hidden_ && input_.isMouseCaptured()) SDL_SetWindowRelativeMouseMode(window_, !pointer);
}

// The dialog of the desktop (portal or zenity). SDL answers by a callback, maybe from another thread, while the
// events are pumped (processMessages)
bool Window::chooseFolder(const std::string& title) {
    if (hidden_ || !window_ || folderChoice_) return false;
    folderChoice_ = std::make_shared<FolderChoice>();
    struct Request {
        std::shared_ptr<FolderChoice> choice;
        std::string                   title; // (must live as long as the dialog)
    };
    Request* request = new Request{folderChoice_, title};
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window_);
    SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, request->title.c_str());
    SDL_ShowFileDialogWithProperties(
        SDL_FILEDIALOG_OPENFOLDER,
        [](void* data, const char* const* folders, int) {
            const std::unique_ptr<Request> done((Request*)data);
            if (!folders) done->choice->finish(FolderAnswer::Failed); // (SDL_GetError says why)
            else if (!*folders) done->choice->finish(FolderAnswer::None);
            else done->choice->finish(FolderAnswer::Chosen, *folders);
        },
        request, properties);
    SDL_DestroyProperties(properties);
    return true;
}

void Window::setPointerHidden(bool hidden) {
    pointerHidden_ = hidden;
    refreshCursor();
}

// Asked in every frame: what SDL shows is compared, not what it was told last. The visibility is one for all windows,
// including extra ones of the editor, so the cursor is hidden only while the mouse is over this one. (While the mouse
// turns the view SDL hides it by itself: setMouseCaptured)
void Window::refreshCursor() {
    if (!window_ || hidden_ || extra_) return;
    const bool hide = pointerHidden_ && SDL_GetMouseFocus() == window_;
    if (SDL_CursorVisible() != hide) return;
    if (hide) SDL_HideCursor();
    else SDL_ShowCursor();
}

std::string Window::clipboardText() const {
    if (hidden_) return testClipboard_;
    std::string text;
    if (char* data = SDL_GetClipboardText()) {
        text = data;
        SDL_free(data);
    }
    return text;
}

void Window::setClipboardText(const std::string& utf8) const {
    if (hidden_) testClipboard_ = utf8;
    else SDL_SetClipboardText(utf8.c_str());
}

std::vector<const char*> Window::vulkanInstanceExtensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) fatal("Vulkan is not supported by SDL: {}", SDL_GetError());
    return std::vector<const char*>(names, names + count);
}

VkSurfaceKHR Window::createVulkanSurface(VkInstance instance) const {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface))
        fatal("Could not create the Vulkan surface: {}", SDL_GetError());
    return surface;
}

void Window::handleEvent(const void* e) {
    const SDL_Event& event = *static_cast<const SDL_Event*>(e);
    // Mouse coordinates arrive in window points, the game works in pixels
    const float scale = SDL_GetWindowPixelDensity(window_);
    // Mouse events generated from fingers (SDL_TOUCH_MOUSEID): in the menu you tap with them as with the mouse, in the
    // game (mouse captured) the touch controls handle the fingers themselves – otherwise every tap would be an axe blow
    const bool touchMouse = (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which == SDL_TOUCH_MOUSEID) ||
                            ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                             event.button.which == SDL_TOUCH_MOUSEID);
    if (touchMouse && input_.isMouseCaptured()) return;
    switch (event.type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP: {
        // x, y arrive as a fraction 0..1 of the window
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        input_.onFinger((uint64_t)event.tfinger.fingerID, event.tfinger.x * (float)w, event.tfinger.y * (float)h,
                        event.type == SDL_EVENT_FINGER_DOWN, event.type == SDL_EVENT_FINGER_UP);
        break;
    }
    // Gamepads: all that are plugged in feed the same Input (one player per program)
    case SDL_EVENT_GAMEPAD_ADDED:
        if (SDL_Gamepad* pad = SDL_OpenGamepad(event.gdevice.which)) {
            logInfo("Gamepad: {}", SDL_GetGamepadName(pad) ? SDL_GetGamepadName(pad) : "unknown");
            const SDL_GamepadType type = SDL_GetGamepadType(pad);
            const bool sony = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
            input_.setPadBrand(sony ? input::PadBrand::PlayStation : input::PadBrand::Xbox);
            padLast_ = event.gdevice.which, batteryNext_ = 0;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gdevice.which)) SDL_CloseGamepad(pad);
        input_.onPadGone();
        if (padLast_ == event.gdevice.which) padLast_ = 0, batteryNext_ = 0;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (padLast_ != event.gbutton.which) padLast_ = event.gbutton.which, batteryNext_ = 0;
        input_.onPadButton(toPadCode(event.gbutton.button), event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const float value = std::clamp((float)event.gaxis.value / 32767.0f, -1.0f, 1.0f);
        switch (event.gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: input_.onPadAxis(input::kAxisLeftX, value); break;
        case SDL_GAMEPAD_AXIS_LEFTY: input_.onPadAxis(input::kAxisLeftY, value); break;
        case SDL_GAMEPAD_AXIS_RIGHTX: input_.onPadAxis(input::kAxisRightX, value); break;
        case SDL_GAMEPAD_AXIS_RIGHTY: input_.onPadAxis(input::kAxisRightY, value); break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: input_.onPadAxis(input::kAxisLeftTrigger, value); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: input_.onPadAxis(input::kAxisRightTrigger, value); break;
        default: break;
        }
        break;
    }
    case SDL_EVENT_DROP_FILE: // a file dragged onto the window (editor: import)
        if (event.drop.data) droppedFiles_.emplace_back(event.drop.data);
        break;
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        closeRequested_ = true; // destroy the window only after the renderer cleanup
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        // Key without shift effect: otherwise SDL3 delivers e.g. 'W' instead of 'w' while Shift is held – the key would
        // get lost (Shift+W, jump while sprinting) or stick (W released while Shift is pressed)
        if (int vk = toVirtualKey(SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, true)))
            input_.onKey(vk, event.type == SDL_EVENT_KEY_DOWN);
        break;
    case SDL_EVENT_TEXT_INPUT:
        for (const char* p = event.text.text; p && *p;)
            if (char32_t c = nextCodepoint(p); c && c < 0x10000) input_.onChar(c);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        cursorX_ = event.motion.x;
        cursorY_ = event.motion.y;
        if (input_.isMouseCaptured() && !input_.isPointer()) input_.onMouseMove(event.motion.xrel, event.motion.yrel);
        else input_.onCursor(event.motion.x * scale, event.motion.y * scale);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_LEFT && titleBarArmedAt(event.button.x, event.button.y)) {
            // Second press on the own title bar (the first one moved the window): double click
            titleBarPressAt_ = 0;
            swallowRelease_ = true;
            toggleMaximized();
            break;
        }
        if (event.button.button == SDL_BUTTON_LEFT) input_.onClick(event.button.x * scale, event.button.y * scale);
        else if (event.button.button == SDL_BUTTON_RIGHT)
            input_.onRightClick(event.button.x * scale, event.button.y * scale);
        else if (event.button.button == SDL_BUTTON_MIDDLE) input_.onKey(VK_MBUTTON, true);
        else if (event.button.button == SDL_BUTTON_X1) input_.onKey(VK_XBUTTON1, true); // side buttons: back,
        else if (event.button.button == SDL_BUTTON_X2) input_.onKey(VK_XBUTTON2, true); // forward
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT && swallowRelease_) {
            swallowRelease_ = false;
            break;
        }
        if (event.button.button == SDL_BUTTON_LEFT) input_.onRelease(event.button.x * scale, event.button.y * scale);
        else if (event.button.button == SDL_BUTTON_RIGHT) input_.onRightRelease();
        else if (event.button.button == SDL_BUTTON_MIDDLE) input_.onKey(VK_MBUTTON, false);
        else if (event.button.button == SDL_BUTTON_X1) input_.onKey(VK_XBUTTON1, false);
        else if (event.button.button == SDL_BUTTON_X2) input_.onKey(VK_XBUTTON2, false);
        break;
    case SDL_EVENT_WINDOW_HIT_TEST:
        // X11: a press on the title bar or an edge was handed to the window manager. If the spot was still armed
        // (the hit test is not asked again without a mouse movement), this is the second press of a double click
        if (titleBarArmedAt(cursorX_, cursorY_)) {
            titleBarPressAt_ = 0;
            toggleMaximized();
        } else {
            noteTitleBarPress();
        }
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        refreshCursor(); // (over another window it is seen)
        if (!titleBarArmedAt(cursorX_, cursorY_)) noteTitleBarPress(); // Wayland, see noteTitleBarPress
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        input_.onWheel(event.wheel.y);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        loseFocus();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        resized_ = true;
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
        minimized_ = true;
        resized_ = true;
        break;
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_SHOWN:
        // Restored from the taskbar it may come back maximized – isMaximized() then tells from the flags
        if (event.type == SDL_EVENT_WINDOW_MAXIMIZED) maximized_ = true;
        else if (event.type == SDL_EVENT_WINDOW_RESTORED && !minimized_) maximized_ = false;
        if (minimized_) resized_ = true;
        minimized_ = false;
        break;
    default:
        break;
    }
}
