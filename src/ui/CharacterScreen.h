#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "rules/Equipment.h"
#include "renderer/Camera.h"

class Input;
class Overlay;
class PlayerInventory;
class World;

// Charakteransicht: die Kamera schwenkt vor die eigene Figur, links und rechts davon liegen die
// Ausrüstungsplätze, daneben die Tasche (die an der Figur nicht zu sehen ist) und die Werte.
//
// Bedienung: Gegenstand ziehen und auf einem Platz loslassen, oder anklicken und dann das Ziel anklicken.
// Rechtsklick legt an bzw. ab. Ziehen neben den Plätzen dreht die Figur.
class CharacterScreen {
public:
    struct Info {
        std::string name;
        uint32_t    color = 0; // sRGB 0xRRGGBB, Spielerfarbe
        std::string subtitle;  // z. B. Server
    };

    void open();
    void close();
    // Sofort schließen, ohne Übergang (Sitzungswechsel)
    void reset() {
        close();
        blend_ = 0;
    }
    bool isOpen() const { return open_; }
    // Gegenstand "in der Hand" (angeklickt, noch nicht abgelegt)?
    bool isHolding() const { return held_ >= 0; }
    void cancelHold();

    // Übergang zwischen Spielansicht (0) und Charakteransicht (1)
    void  update(float frameTime);
    float blend() const { return blend_; }
    // Kamera für den aktuellen Übergang; feet/bodyYaw = eigene Figur
    // figureScale: Größe der Figur gegenüber einem Menschen (kleine Rassen: Kamera näher und tiefer)
    Camera camera(const Camera& firstPerson, const Vec3& feet, float bodyYaw, float figureScale, const World& world,
                  float aspect) const;

    // Oberfläche zeichnen und Maus auswerten. Liefert true, wenn geschlossen werden soll.
    bool draw(Overlay& overlay, const Input& input, PlayerInventory& inventory, const Info& info, float scale,
              float width, float height, float time);
    // Linker Rand der Ausrüstungsplätze links der Figur (nach draw; Pixel) – links davon ist Platz, z. B. fürs Herstellen
    float leftEdge() const {
        float x = 1e9f;
        for (const SlotRect& r : slots_)
            if (r.slot < kFirstBagSlot) x = std::min(x, r.x);
        return x < 1e8f ? x : 0.0f;
    }

private:
    struct SlotRect {
        int   slot;
        float x, y, size;
    };

    int  slotAt(float x, float y) const;
    void tryMove(PlayerInventory& inventory, int from, int to, float time);
    void message(std::string text, bool error, float time);

    void drawSlot(Overlay& o, const SlotRect& r, const Inventory& inv, int hover, float s) const;
    void drawTooltip(Overlay& o, const Inventory& inv, int slot, float mx, float my, float s, float W, float H) const;
    void drawStats(Overlay& o, const Inventory& inv, int hover, float x, float y, float w, float s) const;

    bool  open_ = false;
    float blend_ = 0;
    float orbit_ = 0;        // Drehung der Figur durch Ziehen (Bogenmaß)
    float screenX_ = 0.37f;  // wo die Figur waagrecht auf dem Bildschirm steht (0..1)

    std::vector<SlotRect> slots_;
    float                 panelX_ = 0, panelY_ = 0, panelW_ = 0, panelH_ = 0;
    int                   held_ = -1;       // Platz des gehaltenen Gegenstands
    bool                  dragging_ = false; // Taste seit dem Aufnehmen noch gedrückt
    bool                  rotating_ = false;
    float                 pressX_ = 0, pressY_ = 0, lastMouseX_ = 0;

    std::string messageText_;
    bool        messageError_ = false;
    float       messageUntil_ = 0;
};
