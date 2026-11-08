#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class Input;
class Overlay;
class Window;

// Farben der Oberfläche (sRGB, 0xRRGGBBAA)
namespace UiColor {
constexpr uint32_t kPanel = 0x0E121ADC;
constexpr uint32_t kPanelBorder = 0x3A4458FF;
constexpr uint32_t kText = 0xF2F5FAFF;
constexpr uint32_t kTextDim = 0xA9B4C6FF;
constexpr uint32_t kAccent = 0xFFD27AFF;
constexpr uint32_t kError = 0xFF7A70FF;
constexpr uint32_t kOk = 0x8FE08AFF;
} // namespace UiColor

// Sehr einfache Sofort-Oberfläche (immediate mode): Widgets werden jedes Frame neu aufgerufen und liefern
// direkt zurück, ob sie ausgelöst wurden. Bedienung per Maus oder Tastatur
// (Tab/Pfeile wechseln, Enter löst aus, Tippen schreibt ins gewählte Textfeld, Strg+V fügt ein).
class Ui {
public:
    void begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time);
    void end();

    bool button(std::string_view label, float x, float y, float w, float h);
    // Liefert true, wenn im Feld Enter gedrückt wurde
    bool textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h);

    void focus(int index) { focus_ = index; }
    float scale() const { return scale_; }

private:
    bool hovered(float x, float y, float w, float h) const;
    bool takeFocusAndClick(int index, float x, float y, float w, float h);

    Overlay*      overlay_ = nullptr;
    const Input*  input_ = nullptr;
    const Window* window_ = nullptr;
    float         scale_ = 1, time_ = 0;
    int           focus_ = 0;
    int           count_ = 0;
    int           move_ = 0;
    bool          enter_ = false;
};
