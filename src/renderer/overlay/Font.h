#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

// Schrift der Oberfläche: geglättete Proportionalschrift statt Pixelschrift.
// Die Zeichen 0x20..0xFF (Latin-1) werden je Stil und Zeilenhöhe beim ersten Gebrauch gerastert und in einen
// Graustufen-Atlas (Abdeckung 0..255) gepackt. Der HudRenderer lädt geänderte Zeilen des Atlas auf die GPU.
// Pro Sitzung gibt es nur wenige Größen (UI-Maßstab x 1..4), danach ändert sich der Atlas nicht mehr.
//
// Gerastert wird mit dem, was das System mitbringt: unter Windows GDI (Segoe UI, Georgia),
// unter Linux FreeType mit den Schriften, die fontconfig für "sans-serif" / "serif" wählt.
enum class FontStyle : uint8_t {
    Regular, // Fließtext
    Bold,    // Knöpfe, Überschriften kleiner Abschnitte
    Title,   // große Titel (Serifenschrift, fett)
};

struct GlyphInfo {
    int16_t x = 0, y = 0;           // Lage im Atlas (Pixel)
    int16_t w = 0, h = 0;           // Größe der Bitmap (Pixel), 0 = nichts zu zeichnen (z. B. Leerzeichen)
    int16_t offsetX = 0, offsetY = 0; // Bitmap relativ zu Stift (x) und Oberkante der Textzeile (y)
    int16_t advance = 0;            // Stiftvorschub (Pixel)
    bool    loaded = false;         // schon gerastert (Zeichen kommen erst bei Bedarf in den Atlas)
};

// Eine Schriftgröße: Latin-1-Zeichen für eine Textzeile von lineHeight Pixeln. Gerastert wird jedes Zeichen erst,
// wenn es gebraucht wird (FontAtlas::glyph) – große Schrift (Vollbild in 4K, große Oberfläche) belegt so nur Platz
// für die Zeichen, die wirklich vorkommen, statt für alle 224.
struct FontSize {
    FontStyle                  style = FontStyle::Regular;
    int                        lineHeight = 0;
    int                        emPixels = 0; // Schriftgröße für den Rasterer
    int                        baseline = 0; // Grundlinie von der Oberkante der Zeile (Pixel)
    std::array<GlyphInfo, 256> glyphs{};
};

class FontAtlas {
public:
    static constexpr int kSize = 2048; // Atlas: kSize x kSize Bytes (4 MB)
    // Mitte eines weißen 4x4-Blocks oben links: dort lesen Rechtecke, damit alles mit einer Pipeline geht
    static constexpr float kWhiteUv = 2.0f / kSize;

    FontAtlas();
    ~FontAtlas();
    FontAtlas(const FontAtlas&) = delete;
    FontAtlas& operator=(const FontAtlas&) = delete;

    // Legt die Größe beim ersten Aufruf an; die Referenz bleibt bis zum nächsten resetIfFull gültig
    FontSize& get(FontStyle style, int lineHeight);
    // Zeichen c (Latin-1) dieser Größe; rastert es beim ersten Mal in den Atlas
    const GlyphInfo& glyph(FontSize& size, uint32_t c);

    const std::vector<uint8_t>& pixels() const { return pixels_; }
    // Liefert die seit dem letzten Aufruf geänderten Zeilen [y0, y1) des Atlas; false, wenn nichts geändert wurde
    bool takeDirtyRows(int& y0, int& y1);
    // Ist der Atlas voll gelaufen (viele Fenstergrößen über lange Zeit), alles verwerfen: die gebrauchten Größen
    // werden danach neu gerastert. Nur zwischen zwei Frames aufrufen (Referenzen aus get() werden ungültig).
    void resetIfFull();

private:
    class Rasterizer; // je Plattform: GDI oder FreeType (Font.cpp)

    void prepare(FontSize& size);                 // Schriftgröße und Grundlinie bestimmen
    void rasterizeGlyph(FontSize& size, uint32_t c);
    void useSize(FontStyle style, int emPixels); // Rasterer nur umstellen, wenn nötig
    bool place(int w, int h, int& x, int& y); // Platz im Atlas suchen (Regale von links nach rechts)

    std::unique_ptr<Rasterizer>                               rasterizer_;
    std::map<std::pair<FontStyle, int>, std::unique_ptr<FontSize>> sizes_;
    std::vector<uint8_t>                                      pixels_;
    int  shelfX_ = 0, shelfY_ = 0, shelfH_ = 0; // aktuelles Regal beim Packen
    int  dirtyY0_ = 0, dirtyY1_ = 0;            // geänderte Zeilen seit dem letzten Hochladen
    bool full_ = false;                         // übergelaufen: beim nächsten resetIfFull neu anfangen
    FontStyle rasterStyle_ = FontStyle::Regular; // worauf der Rasterer gerade eingestellt ist
    int       rasterEm_ = 0;
};

// Der eine Atlas des Spiels: Overlay (Textbreiten, Zeichen setzen) und HudRenderer (Textur) teilen ihn.
// Nur im Haupt-Thread des Spiels benutzen (der Server braucht keine Schrift).
FontAtlas& uiFont();
