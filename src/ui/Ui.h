#pragma once

#include <string>
#include <vector>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

class Input;
class Overlay;
class Window;

// Farben der Oberfläche (sRGB, 0xRRGGBBAA). Stil: dunkles, warmes Braun-Schwarz wie altes Holz/Leder,
// Ränder in Bronze, Akzent Gold, Text pergamentweiß – kein kaltes Blau, kein Neon.
namespace UiColor {
constexpr uint32_t kPanel = 0x14100CDC;
constexpr uint32_t kPanelBorder = 0x5A4632FF;
constexpr uint32_t kText = 0xF2EBDDFF;
constexpr uint32_t kTextDim = 0xB5AA96FF;
constexpr uint32_t kAccent = 0xE8BE6AFF;
constexpr uint32_t kError = 0xE0705EFF;
constexpr uint32_t kOk = 0x9CCB78FF;
constexpr uint32_t kButton = 0x2C241CF0;
constexpr uint32_t kButtonHot = 0x6E4424F8; // gebranntes Bronze-Rot unter der Maus
} // namespace UiColor

// Sehr einfache Sofort-Oberfläche (immediate mode): Widgets werden jedes Frame neu aufgerufen und liefern
// direkt zurück, ob sie ausgelöst wurden. Bedienung per Maus oder Tastatur
// (Tab/Pfeile wechseln, Enter löst aus, Tippen schreibt ins gewählte Textfeld, Strg+V fügt ein).
class Ui {
public:
    void begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time);
    void end();

    // Testbarkeit (--ui): jedes Widget merkt sich Beschriftung, Wert und Lage. Ein Testskript klickt darüber gezielt
    // nach Beschriftung, und am Ende stehen die Werte im Log. Einmal je Frame vor allen begin() aufrufen.
    struct WidgetInfo {
        std::string label, value;
        float       x = 0, y = 0, w = 0, h = 0;
        float       backX = -1; // Auswahlzeilen: x-Mitte des "<" (zurück); sonst -1
    };
    void newFrame() {
        lastWidgets_.swap(widgets_);
        widgets_.clear();
    }
    const std::vector<WidgetInfo>& lastWidgets() const { return lastWidgets_; } // aus dem letzten Frame

    bool button(std::string_view label, float x, float y, float w, float h);
    // Eintrag im Hauptmenü: großer, linksbündiger Text ohne Kasten; selected = diese Seite ist offen
    bool menuItem(std::string_view label, float x, float y, float w, float h, bool selected);
    // Einstellung als Zeile "Bezeichnung ....... < Wert >"; Klick oder Enter schaltet weiter
    // Auswahl mit Pfeilen: liefert -1 (Klick auf "<" bzw. Taste links), +1 (Klick sonst, Enter, Taste rechts), 0 nichts.
    // position/count: Stufe 0..count-1 von count (aufsteigend) – dann zeigen Punkte unter dem Wert, wo man steht und
    // wie viele Stufen es gibt (bei vielen ein Balken)
    // valueWidth > 0: feste Breite für den Wert zwischen den Pfeilen (Pixel) – für Zeilen, die nebeneinander ein Raster
    // bilden sollen, aber mehr Platz für den Wert brauchen als die Vorgabe; 0 = nach Zeilenbreite
    int  choice(std::string_view label, std::string_view value, float x, float y, float w, float h, int position = -1,
                int count = 0, float valueWidth = 0);
    // Breite einer Pfeil-Schaltfläche von choice (Pixel), für eigene Berechnungen von valueWidth
    float choiceArrowWidth() const;
    // An/Aus als Zeile "Bezeichnung ......... [x]": Kästchen rechts (an der Stelle des ">" einer Auswahlzeile).
    // Klick auf die Zeile, Enter oder Pfeiltaste schaltet um; liefert true, wenn umgeschaltet wurde.
    // note: kleiner Zusatz links neben dem Kästchen (z. B. eine Anzahl), leer = keiner
    bool checkbox(std::string_view label, bool checked, float x, float y, float w, float h, std::string_view note = {});
    // Reiter einer Seite (nebeneinander): ausgewählt in Akzentfarbe mit Strich darunter
    bool tab(std::string_view label, float x, float y, float w, float h, bool selected);
    // Auswählbare Karte (Inhalt zeichnet der Aufrufer danach hinein); selected = gerade gewählt
    bool card(float x, float y, float w, float h, bool selected);
    // Schieberegler: oben Name links und Wert (valueText) rechts, darunter die Schiene; h für zwei Zeilen wählen.
    // Ziehen mit der Maus ändert value (min..max); liefert true, solange sich der Wert dabei ändert.
    // step > 0: Wert rastet in diesen Schritten ein, Pfeiltasten (mit Fokus) schieben um einen Schritt
    bool slider(std::string_view label, float& value, float min, float max, std::string_view valueText, float x,
                float y, float w, float h, float step = 0);
    // Liefert true, wenn im Feld Enter gedrückt wurde. labelWidth > 0: feste Breite der Beschriftung (Pixel),
    // damit untereinander stehende Felder bündig beginnen
    bool textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h,
                   float labelWidth = 0);

    void focus(int index) { focus_ = index; } // -1: nichts gewählt (Tasten gehen an niemanden)
    // Im letzten Frame hatte ein Textfeld den Fokus (Tastenkürzel dann nicht auslösen)
    bool typing() const { return typing_; }

    // Für den Ton: ausgelöste Elemente bzw. Wechsel der Hervorhebung seit dem letzten Aufruf (setzt zurück)
    int takeClicks() { return std::exchange(clicks_, 0); }
    int takeHovers() { return std::exchange(hovers_, 0); }
    float scale() const { return scale_; }

private:
    bool hovered(float x, float y, float w, float h) const;
    bool report(int index, bool hot, bool triggered); // merkt Hervorhebung und Auslösung, liefert triggered
    // Fokus sichtbar machen bzw. per Enter auslösen nur, wenn gerade mit der Tastatur bedient wird –
    // sonst sähe der erste Knopf immer wie unter der Maus aus
    bool keyboardFocus(int index) const { return keyboardMode_ && focus_ == index; }
    bool takeFocusAndClick(int index, float x, float y, float w, float h);

    Overlay*      overlay_ = nullptr;
    const Input*  input_ = nullptr;
    const Window* window_ = nullptr;
    float         scale_ = 1, time_ = 0;
    int           focus_ = 0;
    int           count_ = 0;
    int           move_ = 0;
    bool          enter_ = false;
    int           sideways_ = 0; // Pfeiltaste links/rechts in diesem Frame (-1/+1)
    std::vector<WidgetInfo> widgets_, lastWidgets_;
    void record(std::string_view label, std::string_view value, float x, float y, float w, float h, float backX = -1) {
        widgets_.push_back({std::string(label), std::string(value), x, y, w, h, backX});
    }
    bool          typing_ = false, typingNow_ = false;
    bool          keyboardMode_ = false; // zuletzt Tab/Pfeile benutzt (statt der Maus)
    int           dragging_ = -1;        // Schieberegler, der gerade gezogen wird
    int           hot_ = -1, lastHot_ = -1; // hervorgehobenes Element in diesem bzw. im letzten Frame
    int           clicks_ = 0, hovers_ = 0;
    float         lastMouseX_ = -1, lastMouseY_ = -1;
    // Auswahlzeile, deren Pfeil gerade aufleuchtet (nach dem Schalten): Element, Seite -1/+1, bis time_
    int           flashIndex_ = -1, flashSide_ = 0;
    float         flashUntil_ = 0;
};
