// Linux-Fenster über SDL3 (X11 oder Wayland). Windows: Window.cpp
#include "platform/Window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cmath>

#include "core/Log.h"
#include "platform/Keys.h"

namespace {

void showFatalDialog(const char* message) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "best3dgame - Fehler", message, nullptr);
}

// SDL-Taste -> Windows-Virtual-Key-Code (das erwartet Input), 0 = ignorieren
int toVirtualKey(SDL_Keycode key) {
    if (key >= SDLK_A && key <= SDLK_Z) return 'A' + (int)(key - SDLK_A);
    if (key >= SDLK_0 && key <= SDLK_9) return '0' + (int)(key - SDLK_0);
    if (key >= SDLK_F1 && key <= SDLK_F12) return VK_F1 + (int)(key - SDLK_F1);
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
    case SDLK_AC_BACK: return VK_ESCAPE; // Android: Zurück-Taste bzw. -Geste wie Esc (Pause, Menü zurück)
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
    default: return 0;
    }
}

// Nächstes Zeichen aus UTF-8 lesen (ungültige Bytes werden übersprungen)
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
                    DisplayMode mode, bool maximized) {
    // Unbeschleunigte relative Mausbewegung (wie Raw Input unter Windows)
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");
    SDL_SetHint(SDL_HINT_APP_ID, "best3dgame");
    if (!SDL_Init(SDL_INIT_VIDEO)) fatal("SDL_Init fehlgeschlagen: {}", SDL_GetError());
    setFatalDialog(&showFatalDialog);

    // Gewünschter Monitor: Fenster mittig darauf anlegen (SDL nimmt diese Lage auch für das Vollbild)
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
                              (maximized && mode == DisplayMode::Windowed ? SDL_WINDOW_MAXIMIZED : 0));
    maximized_ = maximized;
    // Vollbild gleich beim Anlegen: dann geht der Wunsch mitsamt Monitor an den Fenstermanager, bevor das Fenster zum
    // ersten Mal erscheint (KWin will das so; ein später angefordertes Vollbild landet auf dem Monitor, auf den KWin
    // das Fenster gesetzt hat – meist der mit der Maus)
    if (mode != DisplayMode::Windowed) SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#ifdef __ANDROID__
    // Handy: immer ganzer Bildschirm ohne Status- und Navigationsleiste (der Anzeigemodus bleibt "Fenster", damit
    // checkFullscreen nichts nachzuholen versucht)
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#endif
    window_ = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!window_) fatal("Fenster konnte nicht erzeugt werden: {}", SDL_GetError());
    if (mode != DisplayMode::Windowed) {
        if (mode == DisplayMode::Fullscreen) setExclusiveMode(display ? display : SDL_GetDisplayForWindow(window_));
        displayMode_ = mode;
        fullscreenTries_ = 0;
        // KDE nimmt das Vollbild in der ersten Sekunde wieder zurück; geprüft wird erst, wenn die Hauptschleife läuft
        // (nach dem Laden der Welt) – daher länger
        fullscreenCheckUntil_ = SDL_GetTicks() + 10000;
        fullscreenNextCheck_ = 0;
        wantedDisplay_ = display; // KWin setzt das Fenster beim ersten Zeigen auf den aktiven Monitor (checkFullscreen)
    }
    // Texteingabe nur bei Bedarf (requestTextInput), sonst schluckt eine Eingabemethode die Tasten
    SDL_StopTextInput(window_);
}

void Window::destroy() {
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
    // Hat im letzten Frame ein Textfeld Texteingabe angefordert?
    const bool wantText = textInputRequested_;
    textInputRequested_ = false;
    if (wantText != textInputActive_) {
        if (wantText) SDL_StartTextInput(window_);
        else SDL_StopTextInput(window_);
        textInputActive_ = wantText;
    }

    SDL_Event event;
    while (SDL_PollEvent(&event)) handleEvent(&event);
    checkFullscreen();
    input_.beginFrame();
    return !closeRequested_;
}

// Vollbild prüfen: KDE (Wayland) nimmt es kurz nach dem Start wieder zurück – beim ersten Platzieren des Fensters und
// noch einmal etwa 1 s nach dem Programmstart –, SDL meldet es trotzdem als erfüllt, und das Fenster bliebe klein. Daher
// nach jedem Wechsel 5 s lang alle 0,25 s die Größe mit dem Monitor vergleichen und notfalls aus- und wieder einschalten
// (nach Zeit, nicht nach Bildern: in der ersten Sekunde kommen sehr viele schnelle Bilder)
void Window::checkFullscreen() {
    const uint64_t now = SDL_GetTicks(); // ms
    if (displayMode_ == DisplayMode::Windowed || now > fullscreenCheckUntil_ || now < fullscreenNextCheck_) return;
    fullscreenNextCheck_ = now + 250;
    if (fullscreenTries_ >= 5) return;
    // Falscher Monitor: KWin setzt ein neues Fenster beim ersten Zeigen auf den aktiven Monitor, auch wenn das Vollbild
    // für einen anderen angefordert war – nach dem Zeigen erneut anfordern, dann verschiebt KWin es
    const SDL_DisplayID current = SDL_GetDisplayForWindow(window_);
    if (wantedDisplay_ && current != wantedDisplay_) {
        ++fullscreenTries_;
        logInfo("Vollbild auf dem falschen Monitor, verschiebe es");
        // Solange es im Vollbild ist, übergeht KWin einen neuen Monitor: erst aus, Lage auf den Monitor, wieder an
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
    logInfo("Vollbild nicht übernommen ({}x{} statt {}x{}), neuer Versuch", w, h, bounds.w, bounds.h);
    SDL_SetWindowFullscreen(window_, false);
    SDL_SyncWindow(window_);
    SDL_SetWindowFullscreen(window_, true);
    SDL_SyncWindow(window_);
    fullscreenCheckUntil_ = std::max(fullscreenCheckUntil_, now + 3000);
    resized_ = true;
}

void Window::waitForMessages() const { SDL_WaitEvent(nullptr); }

// Exklusives Vollbild im Modus, den der Desktop auf diesem Monitor hat (gleiche Auflösung und Bildrate)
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
    wantedDisplay_ = 0; // im Menü umgeschaltet: der Monitor, auf dem das Fenster gerade liegt
    if (mode == DisplayMode::Windowed) {
        SDL_SetWindowFullscreen(window_, false);
    } else {
        // Randlos: Vollbild im Desktop-Modus (nullptr) auf dem Monitor, auf dem das Fenster liegt; Vollbild: exklusiv im
        // Modus des Desktops (gleiche Auflösung, kein Umschalten des Monitors)
        if (mode == DisplayMode::Fullscreen) setExclusiveMode(SDL_GetDisplayForWindow(window_));
        else SDL_SetWindowFullscreenMode(window_, nullptr);
        SDL_SetWindowFullscreen(window_, true);
    }
    SDL_SyncWindow(window_);
    resized_ = true;
    fullscreenTries_ = 0;
    fullscreenCheckUntil_ = SDL_GetTicks() + 5000; // 5 s lang prüfen (checkFullscreen)
    fullscreenNextCheck_ = SDL_GetTicks() + 250;
}

void Window::setTitle(const char* title) { SDL_SetWindowTitle(window_, title); }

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

bool Window::hasFocus() const { return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0; }

bool Window::isMaximized() const {
    if (!window_) return false;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if (flags & SDL_WINDOW_MINIMIZED) return maximized_; // so war es vor dem Minimieren
    return (flags & SDL_WINDOW_MAXIMIZED) != 0;
}

void Window::setMouseCaptured(bool captured) {
    if (!window_) return;
    if (captured && !hasFocus()) return;
    if (captured == input_.isMouseCaptured()) return;
    input_.setCaptured(captured);
    SDL_SetWindowRelativeMouseMode(window_, captured); // versteckt den Zeiger und hält ihn im Fenster
}

std::string Window::clipboardText() const {
    std::string text;
    if (char* data = SDL_GetClipboardText()) {
        text = data;
        SDL_free(data);
    }
    return text;
}

void Window::setClipboardText(const std::string& utf8) const { SDL_SetClipboardText(utf8.c_str()); }

std::vector<const char*> Window::vulkanInstanceExtensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) fatal("Vulkan wird von SDL nicht unterstützt: {}", SDL_GetError());
    return std::vector<const char*>(names, names + count);
}

VkSurfaceKHR Window::createVulkanSurface(VkInstance instance) const {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface))
        fatal("Vulkan-Surface konnte nicht erzeugt werden: {}", SDL_GetError());
    return surface;
}

void Window::handleEvent(const void* e) {
    const SDL_Event& event = *static_cast<const SDL_Event*>(e);
    // Mauskoordinaten kommen in Fensterpunkten, das Spiel rechnet in Pixeln
    const float scale = SDL_GetWindowPixelDensity(window_);
    // Aus Fingern erzeugte Mausereignisse (SDL_TOUCH_MOUSEID): im Menü tippt man damit wie mit der Maus, im Spiel
    // (Maus gefangen) übernimmt die Touch-Steuerung die Finger selbst – sonst wäre jedes Antippen ein Axthieb
    const bool touchMouse = (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which == SDL_TOUCH_MOUSEID) ||
                            ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                             event.button.which == SDL_TOUCH_MOUSEID);
    if (touchMouse && input_.isMouseCaptured()) return;
    switch (event.type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP: {
        // x, y kommen als Anteil 0..1 des Fensters
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        input_.onFinger((uint64_t)event.tfinger.fingerID, event.tfinger.x * (float)w, event.tfinger.y * (float)h,
                        event.type == SDL_EVENT_FINGER_DOWN, event.type == SDL_EVENT_FINGER_UP);
        break;
    }
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        closeRequested_ = true; // Fenster erst nach dem Renderer-Cleanup zerstören
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        // Taste ohne Umschalt-Wirkung: SDL3 liefert sonst bei gehaltenem Shift z. B. 'W' statt 'w' – die Taste ginge
        // verloren (Shift+W, Sprung beim Sprinten) oder bliebe hängen (W losgelassen, während Shift gedrückt ist)
        if (int vk = toVirtualKey(SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, true)))
            input_.onKey(vk, event.type == SDL_EVENT_KEY_DOWN);
        break;
    case SDL_EVENT_TEXT_INPUT:
        for (const char* p = event.text.text; p && *p;)
            if (char32_t c = nextCodepoint(p); c && c < 0x10000) input_.onChar(c);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (input_.isMouseCaptured()) input_.onMouseMove(event.motion.xrel, event.motion.yrel);
        else input_.onCursor(event.motion.x * scale, event.motion.y * scale);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_LEFT) input_.onClick(event.button.x * scale, event.button.y * scale);
        else if (event.button.button == SDL_BUTTON_RIGHT)
            input_.onRightClick(event.button.x * scale, event.button.y * scale);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT) input_.onRelease(event.button.x * scale, event.button.y * scale);
        else if (event.button.button == SDL_BUTTON_RIGHT) input_.onRightRelease();
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        input_.onWheel(event.wheel.y);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        setMouseCaptured(false);
        input_.releaseAllKeys(); // KEY_UP kommt nicht, wenn woanders losgelassen wird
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
        // Wiederhergestellt aus der Taskleiste kann es maximiert zurückkommen – das sagt dann isMaximized() aus den Flags
        if (event.type == SDL_EVENT_WINDOW_MAXIMIZED) maximized_ = true;
        else if (event.type == SDL_EVENT_WINDOW_RESTORED && !minimized_) maximized_ = false;
        if (minimized_) resized_ = true;
        minimized_ = false;
        break;
    default:
        break;
    }
}
