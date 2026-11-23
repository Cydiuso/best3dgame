#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

#include "platform/Input.h"

#ifdef _WIN32
#include <windows.h>
#else
struct SDL_Window;
#endif

// Anzeigemodus: Fenster, randloses Vollbild (Fenster in Bildschirmgröße, schnelles Wechseln mit Alt+Tab) oder Vollbild
// (Linux/SDL: exklusiver Anzeigemodus; Windows: randlos und immer im Vordergrund, verkleinert sich beim Wechseln – ein
// echter exklusiver Modus bräuchte unter Vulkan eine Windows-Erweiterung, die Treiber schalten ein Fenster in
// Bildschirmgröße aber ohnehin auf direkte Ausgabe)
enum class DisplayMode : uint8_t { Windowed, Borderless, Fullscreen };

// Spielfenster mit unbeschleunigter Mausbewegung. Das Spiel fängt die Maus selbst (setMouseCaptured),
// Fokusverlust gibt sie frei. Windows: Win32 + Raw Input (Window.cpp). Linux: SDL3, X11 oder Wayland (WindowSdl.cpp).
// Alle Texte sind UTF-8. Größen und Mauspositionen sind in Pixeln der Zeichenfläche.
class Window {
public:
    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // monitor: auf diesem Monitor öffnen (Name wie monitorName(), leer oder unbekannt = wie es das System will) –
    // so startet das Spiel dort, wo es beendet wurde. mode: gleich so öffnen. Unter Wayland platziert der
    // Fenstermanager ein Fenster selbst; den Monitor bekommt nur ein Vollbild, das schon beim Anlegen angefordert wird.
    // maximized: im Fenstermodus gleich maximiert öffnen (Editor)
    void create(const char* title, int clientWidth, int clientHeight, const std::string& monitor = {},
                DisplayMode mode = DisplayMode::Windowed, bool maximized = false);
    void destroy();
    // Name des Monitors, auf dem das Fenster gerade liegt (Linux: Anschluss/Modell laut SDL, Windows: Gerätename)
    std::string monitorName() const;

    // Verarbeitet anstehende Nachrichten und startet einen neuen Eingabe-Frame.
    // Liefert false, sobald das Fenster geschlossen werden soll.
    bool processMessages();
    void waitForMessages() const;

    void setTitle(const char* title);
    void requestClose() { closeRequested_ = true; }

    // Größe der Zeichenfläche in Pixeln
    int clientWidth() const;
    int clientHeight() const;
    // Fangen klappt nur, wenn das Fenster den Fokus hat
    void setMouseCaptured(bool captured);
    bool hasFocus() const;

    // Ein Textfeld hat den Fokus: jedes Frame aufrufen, solange getippt werden soll. Nur dann ist die
    // Texteingabe des Systems aktiv – unter Linux fangen Eingabemethoden (IBus, Fcitx) sonst alle Tasten ab.
    void requestTextInput() const { textInputRequested_ = true; }

    // Text aus der Zwischenablage (UTF-8), leer wenn keiner da ist
    std::string clipboardText() const;
    void        setClipboardText(const std::string& utf8) const;

    bool isMinimized() const { return minimized_; }
    // Maximiert – auch wenn es gerade minimiert ist und beim Wiederherstellen maximiert zurückkäme
    bool isMaximized() const;

    void        setDisplayMode(DisplayMode mode);
    DisplayMode displayMode() const { return displayMode_; }

    // true genau einmal nach jeder Größenänderung
    bool consumeResized() {
        bool r = resized_;
        resized_ = false;
        return r;
    }

    // Vulkan: nötige Instanz-Erweiterungen und Surface für dieses Fenster
    std::vector<const char*> vulkanInstanceExtensions() const;
    VkSurfaceKHR             createVulkanSurface(VkInstance instance) const;

    Input&       input() { return input_; }
    const Input& input() const { return input_; }

private:
#ifdef _WIN32
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void    clipCursorToClient();

    HWND      hwnd_ = nullptr;
    HINSTANCE hinstance_ = nullptr;
    RECT      windowedRect_{}; // Lage im Fenstermodus (zum Zurückkehren aus dem Vollbild)
#else
    void handleEvent(const void* event); // SDL_Event
    void checkFullscreen();              // Vollbild übernommen? Sonst erneut anfordern
    void setExclusiveMode(uint32_t display); // SDL_DisplayID

    SDL_Window* window_ = nullptr;
    bool        textInputActive_ = false;
    bool        maximized_ = false; // zuletzt maximiert (gilt, solange das Fenster minimiert ist)
#endif
    mutable bool textInputRequested_ = false;
    bool      closeRequested_ = false;
    bool      minimized_ = false;
    bool      resized_ = false;
    DisplayMode displayMode_ = DisplayMode::Windowed;
    int       fullscreenTries_ = 0;        // SDL: Versuche, ein nicht übernommenes Vollbild nachzuholen (checkFullscreen)
    uint64_t  fullscreenCheckUntil_ = 0;   // bis dahin prüfen (ms, SDL_GetTicks)
    uint64_t  fullscreenNextCheck_ = 0;
    uint32_t  wantedDisplay_ = 0;          // SDL: Monitor, auf den das Vollbild beim Start soll (0 = egal)
    Input     input_;
};
