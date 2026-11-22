#pragma once

#include <cstdint>
#include <deque>

#include "rules/Equipment.h"
#include "net/Protocol.h"

// Ausrüstung und Tasche der eigenen Figur auf dem Client.
// Lokal wird direkt verschoben. Online gehört das Inventar dem Server: jede Aktion wird sofort
// vorhergesagt (view() zeigt sie also ohne Verzögerung) und bis zur Bestätigung mitgeschickt.
// Kommt der Serverstand, werden die noch offenen Aktionen darauf erneut angewendet – wie bei der Bewegung.
class PlayerInventory {
public:
    void reset(const Inventory& inventory, bool online);

    // Inhalt inklusive noch unbestätigter Aktionen
    const Inventory& view() const { return predicted_; }

    // Verschiebt bzw. tauscht; false, wenn das nicht erlaubt ist (oder zu viele Aktionen offen sind)
    bool move(int from, int to);
    // Online: Axthieb gegen einen Baum an den Server schicken (das Ergebnis kommt mit Inventory/Forest zurück).
    // Wie viele davon für einen Baum noch unbestätigt sind, liefert pendingChops.
    bool chop(int tree);
    int  pendingChops(int tree) const;
    // Online: Hieb gegen den Spieler mit dieser ID (Schaden entscheidet der Server)
    bool attack(uint8_t playerId);
    // Online: Debug-Schalter "NPC anhalten" an den Server schicken
    bool debugNpcs(bool paused);
    bool debugTime(uint16_t fraction); // Uhrzeit setzen: Anteil am Tag-Nacht-Durchlauf in 1/65535
    bool debugMoon(uint8_t phase);     // Mondphase in 1/255
    bool debugClouds(uint8_t clouds);  // Bewölkung in 1/254, 255 = Wetter wechselt
    bool debugCirrus(uint8_t cirrus);  // Schleierwolken in 1/254, 255 = wechseln von selbst
    bool debugWind(uint8_t wind);      // Windstärke in 1/254, 255 = wechselt mit dem Wetter
    bool debugClockStop(bool stopped);
    // Verteidigung: bereit für die nächste Runde, Hieb gegen einen Gegner, Debug (1 Phase weiter, 2 alle besiegen,
    // 3 neu beginnen)
    bool vote(bool ready);
    bool hitMonster(uint16_t id);
    bool debugDefense(uint8_t what);
    bool placeBed(float x, float z, float yaw); // eigenes Bett aufstellen bzw. versetzen
    bool lieDown();                             // ins eigene Bett legen (aufstehen: einfach loslaufen)
    bool chooseFigure(uint8_t figure);          // Seitenansicht: mit dieser Figur spielen
    bool moveNexus(float x, float z);           // Nexus versetzen (vor der ersten Runde, einmal)
    bool pickBillet(int tree, int index);       // Holzscheit aufheben (online; lokal macht es das Spiel selbst)
    bool pendingBillet(int tree, int index) const; // schon aufgehoben, Server hat es noch nicht bestätigt
    bool gather(uint16_t node, bool mine);      // Sammelstelle aufheben (Hand) bzw. mit der Spitzhacke abbauen
    bool craftRecipe(uint8_t index);            // Rezept herstellen (Index in recipes())
    bool build(uint8_t kind, int i, int j, int dir); // Bauteil (rules/Building.h) auf Feld bzw. Kante i/j
    bool removePiece(uint16_t id);
    // Lokales Spiel: Gegenstände bekommen (z. B. Holz vom Fällen); liefert, wie viele in die Tasche passten
    int grant(ItemId item, int count);

    void onServerInventory(const InventoryMsg& msg);

    // Noch nicht bestätigte Aktionen, älteste zuerst
    const std::deque<InventoryAction>& pendingActions() const { return pending_; }
    // Wie oft die Vorhersage vom Server abwich (sollte 0 sein)
    int  mispredictions() const { return mispredictions_; }
    bool hasServerState() const { return !online_ || hasServerState_; }

private:
    Inventory                   confirmed_, predicted_;
    std::deque<InventoryAction> pending_;
    uint32_t                    nextSequence_ = 1;
    uint32_t                    ack_ = 0, revision_ = 0, grants_ = 0;
    bool                        online_ = false;
    bool                        hasServerState_ = false;
    int                         mispredictions_ = 0;
};
