#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "platform/Input.h"
#include "platform/PlayStationPad.h"

#ifdef _WIN32
#include <windows.h>
#else
struct SDL_Window;
#endif

// Display mode: window, borderless fullscreen (window at screen size, quick switching with Alt+Tab) or fullscreen
// (Linux/SDL: exclusive display mode; Windows: borderless and always on top, minimizes when switching – a real
// exclusive mode would need a Windows extension under Vulkan, but the drivers switch a screen-sized window to direct
// output anyway)
enum class DisplayMode : uint8_t { Windowed, Borderless, Fullscreen };

// Shape of the mouse cursor (editor): the arrow, or the double arrow over an edge that can be dragged left/right
// (ResizeHorizontal) or up/down (ResizeVertical), or the four arrows while something is moved (Move); in the game the
// hand over what a click presses (Hand)
enum class CursorShape : uint8_t { Arrow, ResizeHorizontal, ResizeVertical, Move, Hand, Count };

// Game window with unaccelerated mouse motion. The game captures the mouse itself (setMouseCaptured), losing focus
// releases it. Windows: Win32 + raw input (Window.cpp). Linux: SDL3, X11 or Wayland (WindowSdl.cpp).
// All texts are UTF-8. Sizes and mouse positions are in pixels of the drawing surface.
class Window {
public:
    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // monitor: open on this monitor (name as monitorName(), empty or unknown = as the system wants) – so the game
    // starts where it was closed. mode: open like this right away. Under Wayland the window manager places a window
    // itself; only a fullscreen requested at creation gets the monitor.
    // maximized: in windowed mode, open maximized right away (editor)
    // ownTitleBar: window without the system's title bar and frame – the program draws its own bar and tells the
    // window where it lies (setTitleBarArea); the edges still resize the window (editor)
    void create(const char* title, int clientWidth, int clientHeight, const std::string& monitor = {},
                DisplayMode mode = DisplayMode::Windowed, bool maximized = false, bool ownTitleBar = false);
    // Before create: name the window system knows the program by (Wayland app id, X11 class). Game and editor have
    // their own, so window rules and scripts of the desktop can tell them apart (a remembered fullscreen of the game
    // must not be applied to the editor). Windows has no such name
    void setAppId(std::string id) { appId_ = std::move(id); }
    // Before create: the window does not appear on the screen (--hidden, test runs: nothing pops up over what the
    // user is doing; rendering and screenshots work as usual). SDL: the "offscreen" video driver; Windows: the window
    // is created but never shown
    void setHidden(bool hidden) { hidden_ = hidden; }
    // Before create: the window appears only with reveal() - after the first picture is drawn, so nobody looks at an
    // empty window while the graphics card starts. Until then it has its place and size but is not on the screen.
    // SDL shows it at once (a window that is not shown has no surface under Wayland), reveal() does nothing there
    void setShowLater(bool later) { showLater_ = later; }
    void reveal();
    // While held back the window is off the screen but keeps drawing, stays in the taskbar and keeps the focus: it takes
    // another size and is let go with its first picture in it - otherwise the system stretches the last picture of the
    // old size over the new one meanwhile. SDL: does nothing (a window hidden there loses its surface under Wayland,
    // and the size changes together with the next picture there anyway)
    void holdBack(bool held);
    // A further window of the same program, with the frame of the system (editor: a tab in its own window). The main
    // window must exist (create) and keeps pumping the messages: its processMessages also begins the input frame of the
    // further windows and hands them their events. It ends with destroy() (before the main window); closeRequested()
    // tells that the user closed it
    void createExtra(const char* title, int clientWidth, int clientHeight);
    bool closeRequested() const { return closeRequested_; }
    void raise();                // bring it to the front
    void hide();                 // off the screen at once: the program ends, tidying up takes a moment (then destroy)
    void destroy();
    // Name of the monitor the window currently sits on (Linux: connector/model according to SDL, Windows: device name)
    std::string monitorName() const;

    // Processes pending messages and starts a new input frame.
    // Returns false as soon as the window should close.
    bool processMessages();
    void waitForMessages() const;

    void setTitle(const char* title);
    // The picture of the window in the task bar (RGBA, rows from the top). Windows takes it from the program file instead
    void setIcon(const std::vector<uint8_t>& rgba, int width, int height);
    void requestClose() { closeRequested_ = true; }

    // Size of the drawing surface in pixels
    int clientWidth() const;
    int clientHeight() const;
    // Capturing only works when the window has focus, and losing the focus ends it. What was asked for last is remembered
    // (captureWaits): the program decides whether it takes the mouse again when the window comes back to the front
    void setMouseCaptured(bool captured);
    bool captureWaits() const { return captureWanted_ && !input_.isMouseCaptured(); }
    // While captured, use absolute pointer input instead of turning the view (a HUD with buttons:
    // ScreenStyle::pointer). Cheap when nothing changes: call it every frame
    void setMousePointer(bool pointer);
    // The program wants no system cursor over its picture: it draws one of its own, or the player uses the gamepad.
    // Holds until the next call (setMouseCaptured(false) ends it too); say it in every picture. Whatever the system shows
    // instead - after another window, a menu, the edge of this window - is put right with the next picture
    void setPointerHidden(bool hidden);
    // Whether the cursor of the system is to be seen over the picture
    bool pointerShown() const { return !pointerHidden_ && (!input_.isMouseCaptured() || input_.isPointer()); }
    bool hasFocus() const;
    // Test runs: a hidden window never has the focus and plays as if it had; this takes it away or gives it back
    void pretendFocus(bool focus) {
        if (!hidden_) return;
        pretended_ = focus ? Pretended::Front : Pretended::Behind;
        if (!focus) loseFocus();
    }

    // A text field has focus: call every frame while typing should be possible. Only then is the system's text input
    // active – on Linux input methods (IBus, Fcitx) would otherwise grab all keys.
    void requestTextInput() const { textInputRequested_ = true; }

    // Text from the clipboard (UTF-8), empty if there is none. Hidden windows (test runs) have one of their own: what
    // the user has copied stays there
    std::string clipboardText() const;
    void        setClipboardText(const std::string& utf8) const;

    bool isMinimized() const { return minimized_; }
    // Maximized – also if it is currently minimized and would come back maximized when restored
    bool isMaximized() const;
    void minimize();
    void toggleMaximized();
    // Maximized, or restored with a drawing surface of this size (pixels), centered on its monitor (editor: the
    // small window of the project selection, the large one of the editor). Wayland: the compositor places it
    void resize(int clientWidth, int clientHeight, bool maximized);

    // Own title bar (create with ownTitleBar): the strip at the top of the drawing surface, height pixels high and
    // from x0 to x1 (pixels), moves the window when dragged; a double click maximizes it. Outside of x0..x1 lie the
    // program's own buttons (minimize, maximize, close). Call when the layout changes (cheap, e.g. every frame).
    void setTitleBarArea(int height, int x0, int x1) {
        titleBarHeight_ = height;
        titleBarX0_ = x0;
        titleBarX1_ = x1;
    }
    bool hasOwnTitleBar() const { return ownTitleBar_; }

    // Shape of the mouse cursor over the drawing surface (stays until the next call; cheap if nothing changes)
    void setCursor(CursorShape shape);
    // Files dragged from the file manager of the system onto the window since the last call (UTF-8 paths)
    std::vector<std::string> takeDroppedFiles() { return std::exchange(droppedFiles_, {}); }
    // The dialog of the system to choose a folder, in front of this window (which takes no input meanwhile but goes on
    // drawing). False = none is opened: one is open already, or a hidden window (test run). The answer comes some
    // frames later, once: Chosen with the folder (UTF-8), Failed if the system has no such dialog (a Linux desktop
    // without portal and zenity); nothing when the user cancels
    enum class FolderAnswer : uint8_t { None, Chosen, Failed };
    bool         chooseFolder(const std::string& title);
    FolderAnswer takeFolderAnswer(std::string& folder) {
        if (!folderChoice_) return FolderAnswer::None;
        const std::shared_ptr<FolderChoice> choice = folderChoice_;
        const std::lock_guard lock(choice->mutex);
        if (!choice->done) return FolderAnswer::None;
        folderChoice_.reset();
        folder = std::move(choice->folder);
        return choice->answer;
    }
    // Scale the system wants for the display the window is on: 1 = 96 dpi, 1.5 or 2 on dense displays. Sizes of the
    // drawing surface are pixels, so an interface with fixed sizes multiplies its units by this
    float displayScale() const;

    void        setDisplayMode(DisplayMode mode);
    DisplayMode displayMode() const { return displayMode_; }

    // true exactly once after each resize
    bool consumeResized() {
        bool r = resized_;
        resized_ = false;
        return r;
    }

    // Vulkan: required instance extensions and surface for this window
    std::vector<const char*> vulkanInstanceExtensions() const;
    VkSurfaceKHR             createVulkanSurface(VkInstance instance) const;

    Input&       input() { return input_; }
    const Input& input() const { return input_; }

    // What pressing the left mouse button at a spot of a window with an own title bar does
    enum class FrameHit : uint8_t { Client, Caption, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };
    // x, y: pixels of the drawing surface (w x h). border: width of the resize edge in pixels (0 = none, e.g.
    // maximized). sides: also left, right and bottom edge (Windows keeps its own invisible edges there)
    FrameHit frameHitAt(int x, int y, int w, int h, int border, bool sides) const {
        if (border > 0) {
            const int corner = border * 2; // corners are easier to hit
            const bool top = y < border, bottom = sides && y >= h - border;
            const bool left = sides && x < border, right = sides && x >= w - border;
            if ((top && x < corner) || (left && y < corner)) return sides ? FrameHit::TopLeft : FrameHit::Top;
            if ((top && x >= w - corner) || (right && y < corner)) return sides ? FrameHit::TopRight : FrameHit::Top;
            if ((bottom && x < corner) || (left && y >= h - corner)) return FrameHit::BottomLeft;
            if ((bottom && x >= w - corner) || (right && y >= h - corner)) return FrameHit::BottomRight;
            if (top) return FrameHit::Top;
            if (bottom) return FrameHit::Bottom;
            if (left) return FrameHit::Left;
            if (right) return FrameHit::Right;
        }
        if (y < titleBarHeight_ && x >= titleBarX0_ && x < titleBarX1_) return FrameHit::Caption;
        return FrameHit::Client;
    }

private:
    void applyCapture(bool captured); // as far as the focus allows it
    void refreshCursor();             // makes the system show the cursor pointerShown() says, if it does not
    void loseFocus() {
        applyCapture(false);
        input_.releaseAllKeys(); // (releasing one does not arrive while another window is in front)
    }
    enum class Pretended : uint8_t { No, Front, Behind } pretended_ = Pretended::No;
    bool captureWanted_ = false;
    inline static std::string testClipboard_; // of the hidden windows of this program
#ifdef _WIN32
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void    clipCursorToClient();
    void    pollGamepad();          // once per frame: XInput, else the state readHid() left
    void    readHid(HRAWINPUT input); // the raw bytes of a gamepad of the PlayStation
    void    askForLongReports(void* device); // by Bluetooth: until then it does not tell its battery
    void    playVibration();        // once per frame: what Input::vibrate asked for goes to the motors
    bool    openMotors();           // of the gamepad of the PlayStation in use
    void    closeMotors();
    void*   sonyPad_ = nullptr;     // the device in use, nullptr = none has reported
    playstation::Model sonyModel_ = playstation::Model::None;
    playstation::State sonyState_;
    int     padIndex_ = -1;         // the controller in use (0..3), -1 = none found
    unsigned long long padNextSearch_ = 0; // ms (GetTickCount64): search again from then on
    unsigned long long batteryNext_ = 0;   // ms: ask XInput for the battery again from then on
    bool    sonyCable_ = false;     // plugged in, not by Bluetooth
    unsigned long long vibrationAt_ = 0; // ms: playVibration() ran last
    int     xinputMotors_ = -1;     // the controller of XInput that vibrates, -1 = none does
    unsigned xinputLevel_ = 0;      // ... and how: strong << 8 | weak
    // The motors of a gamepad of the PlayStation: a file its reports are written to, in the background (Bluetooth takes
    // some milliseconds). Report and state of the write live here until it is done
    struct SonyMotors {
        HANDLE     file = INVALID_HANDLE_VALUE;
        void*      device = nullptr; // sonyPad_ it belongs to; with a closed file: could not be opened, not tried again
        playstation::Model model = playstation::Model::None;
        bool       cable = false, writing = false;
        unsigned   level = 0;        // what was sent last
        uint8_t    counter = 0;
        DWORD      size = 0;         // bytes the device takes per report
        OVERLAPPED write{};
        std::array<uint8_t, 1024> report{};
    } motors_;

    HWND      hwnd_ = nullptr;
    HINSTANCE hinstance_ = nullptr;
    WINDOWPLACEMENT windowedPlace_{}; // place in windowed mode, maximized or not (to return from fullscreen)
    bool      ownFrameActive() const; // own title bar and currently a normal window (not fullscreen)
#else
    void handleEvent(const void* event); // SDL_Event
    void checkFullscreen();              // fullscreen accepted? Otherwise request it again
    void setExclusiveMode(uint32_t display); // SDL_DisplayID

    SDL_Window* window_ = nullptr;
    uint64_t    batteryNext_ = 0;    // ms (SDL_GetTicks): ask for the battery again from then on
    uint32_t    padLast_ = 0;        // SDL_JoystickID: the gamepad used last, 0 = none
    uint64_t    vibrationAt_ = 0;    // ms (SDL_GetTicks): the vibration was looked at last
    uint32_t    vibrationLevel_ = 0; // what the gamepads were told: strong << 16 | weak
    bool        textInputActive_ = false;
    bool        maximized_ = false; // last maximized state (applies while the window is minimized)
    // Own title bar, double click: SDL swallows a press on the bar (it starts moving the window). noteTitleBarPress
    // remembers it; for kDoubleClickMs the same spot then counts as a normal part of the window, so the second
    // press arrives as a click and maximizes
    void     noteTitleBarPress();
    bool     titleBarArmedAt(float x, float y) const; // window points
    uint64_t titleBarPressAt_ = 0;      // ms (SDL_GetTicks), 0 = none
    float    titleBarPressX_ = 0, titleBarPressY_ = 0; // window points
    float    cursorX_ = -1, cursorY_ = -1;             // last mouse position (window points)
    bool     swallowRelease_ = false;   // the release of the double click does not go to the program
#endif
    mutable bool textInputRequested_ = false;
    CursorShape  cursorShape_ = CursorShape::Arrow;
    bool         pointerHidden_ = false;
    bool         extra_ = false; // created by createExtra: does not pump messages, does not end the window system
    std::vector<std::string> droppedFiles_;
    // Written by the thread of the dialog, which may outlive the window: both hold it
    struct FolderChoice {
        std::mutex   mutex;
        bool         done = false;
        FolderAnswer answer = FolderAnswer::None;
        std::string  folder;
        void finish(FolderAnswer how, std::string where = {}) {
            const std::lock_guard lock(mutex);
            done = true, answer = how, folder = std::move(where);
        }
    };
    std::shared_ptr<FolderChoice> folderChoice_; // while a dialog is open
    std::string  appId_ = "best3dgame";
    bool         hidden_ = false;
    bool         showLater_ = false, maximizedAtReveal_ = false; // setShowLater
    bool      ownTitleBar_ = false;
    int       titleBarHeight_ = 0, titleBarX0_ = 0, titleBarX1_ = 0; // setTitleBarArea (pixels)
    bool      closeRequested_ = false;
    bool      minimized_ = false;
    bool      resized_ = false;
    DisplayMode displayMode_ = DisplayMode::Windowed;
    int       fullscreenTries_ = 0;        // SDL: attempts to catch up on a fullscreen that was not accepted (checkFullscreen)
    uint64_t  fullscreenCheckUntil_ = 0;   // check until then (ms, SDL_GetTicks)
    uint64_t  fullscreenNextCheck_ = 0;
    uint32_t  wantedDisplay_ = 0;          // SDL: monitor the fullscreen should go to at startup (0 = any)
    Input     input_;
};
