#pragma once

#include <windows.h>

#include <string>

#include "platform/Input.h"

// Win32-Fenster mit Raw-Mouse-Input. Das Spiel fängt die Maus selbst (setMouseCaptured), Fokusverlust gibt sie frei.
class Window {
public:
    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void create(const wchar_t* title, int clientWidth, int clientHeight);
    void destroy();

    // Verarbeitet anstehende Nachrichten und startet einen neuen Eingabe-Frame.
    // Liefert false, sobald das Fenster geschlossen werden soll.
    bool processMessages();
    void waitForMessages() const { WaitMessage(); }

    void setTitle(const wchar_t* title) { SetWindowTextW(hwnd_, title); }
    void requestClose() { closeRequested_ = true; }

    // Größe der Zeichenfläche in Pixeln
    int clientWidth() const;
    int clientHeight() const;
    // Fangen klappt nur, wenn das Fenster den Fokus hat
    void setMouseCaptured(bool captured);
    bool hasFocus() const { return GetForegroundWindow() == hwnd_; }

    // Text aus der Zwischenablage (UTF-8), leer wenn keiner da ist
    std::string clipboardText() const;

    HWND      handle() const { return hwnd_; }
    HINSTANCE instance() const { return hinstance_; }
    bool      isMinimized() const { return minimized_; }

    // true genau einmal nach jeder Größenänderung
    bool consumeResized() {
        bool r = resized_;
        resized_ = false;
        return r;
    }

    Input&       input() { return input_; }
    const Input& input() const { return input_; }

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void    clipCursorToClient();

    HWND      hwnd_ = nullptr;
    HINSTANCE hinstance_ = nullptr;
    bool      closeRequested_ = false;
    bool      minimized_ = false;
    bool      resized_ = false;
    Input     input_;
};
