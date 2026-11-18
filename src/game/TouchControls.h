#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "platform/Input.h"

class Overlay;

// Touch-Steuerung fürs Handy, wie sie in Handyspielen üblich ist:
//  - linke Bildschirmhälfte: Analogstick, der dort entsteht, wo der Daumen aufsetzt. Die Richtung wird zu W/A/S/D
//    (acht Richtungen wie mit der Tastatur – das Netzprotokoll kennt nur Tasten); über den Ring hinaus gezogen = sprinten
//  - rechte Hälfte: Wischen dreht die Kamera wie die Maus
//  - Knöpfe unten rechts: Angriff (halten wie die linke Maustaste; dabei weiterwischen dreht die Kamera mit),
//    Springen, Benutzen (E); oben in der Mitte: Menü (Esc) und Tasche (Charakteransicht, C)
// Sie erscheint erst, wenn ein Finger den Schirm berührt hat, und speist alles als Tasten und Maus in Input ein: Spiel,
// Vorhersage und Mehrspieler bleiben unverändert. In Menüs tippt man wie mit der Maus (SDL macht daraus Klicks).
class TouchControls {
public:
    // Jedes Frame aufrufen. playing: Spielansicht (Maus gefangen, keine Charakteransicht, kein Chat) – sonst wird
    // alles Gedrückte losgelassen. scale: HUD-Maßstab (Game::hudScale), alle Maße sind Vielfache davon
    void update(Input& input, float width, float height, float scale, bool playing);
    void draw(Overlay& o) const; // Stick und Knöpfe, nur wenn aktiv
    bool active() const { return active_; }

private:
    enum class Control : uint8_t { None, Stick, Look, Attack, Jump, Use, Menu, Bag };
    struct Button {
        Control     control;
        float       x, y, r; // Mitte und Radius (Pixel)
        const char* label;
        int         key; // eingespeiste Taste (Virtual-Key), 0 = linke Maustaste
    };
    struct Finger {
        uint64_t id;
        Control  control;
        float    lastX, lastY; // Lage im letzten Frame (Wischen: Unterschied = Drehung)
    };
    // Tasten, die die Steuerung einspeist (Index in sentKeys_)
    static constexpr std::array<int, 9> kKeys = {'W', 'A', 'S', 'D', 0x10 /*Shift*/, 0x20 /*Leertaste*/, 'E',
                                                 0x1B /*Esc*/, 'C'};

    void          layout(float width, float height, float scale);
    Control       controlAt(float x, float y) const;
    const Button* button(Control control) const;
    bool          held(Control control) const; // ein Finger liegt darauf
    void          releaseAll(Input& input);

    std::array<Button, 5> buttons_{};
    std::vector<Finger>   fingers_;
    float                 width_ = 0, height_ = 0; // Fenster (Pixel)
    float                 scale_ = 1;
    float                 stickRadius_ = 0;          // Pixel
    float                 stickHomeX_ = 0, stickHomeY_ = 0; // dort ruht der Stick
    float                 stickX_ = 0, stickY_ = 0;  // Mitte, solange ein Daumen darauf liegt
    float                 knobX_ = 0, knobY_ = 0;    // Versatz des Knaufs von der Mitte (Pixel, höchstens Radius)
    bool                  sprinting_ = false;
    bool                  active_ = false;
    std::array<bool, kKeys.size()> sentKeys_{}; // zuletzt eingespeist – nur Änderungen weitergeben (echte Tastatur
    bool                           sentMouse_ = false; // bleibt sonst unberührt)
};
