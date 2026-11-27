#include "editor/ui/EditorTheme.h"

#include <array>

#include "core/Text.h"

namespace {

// The few colors a theme is made of; everything else follows from them (make)
struct Palette {
    const char* key;
    const char* name;
    uint32_t    window, panel, header, titleBar, border; // surfaces, see EditorTheme.h
    uint32_t    field, fieldBorder;                      // ground and border of rows and text fields
    uint32_t    button, buttonHot;
    uint32_t    text, textDim;
    uint32_t    accent, onAccent;
    uint32_t    selection;
    uint32_t    ok, error;
    bool        light;       // light ground: highlights darken instead of lighten
    bool        textShadows;
};

EditorTheme make(const Palette& p) {
    const uint32_t veil = p.light ? 0x00000000u : 0xFFFFFF00u; // highlight: a thin layer of black or white
    EditorTheme t{};
    t.key = p.key;
    t.name = p.name;
    t.window = p.window;
    t.panel = p.panel;
    t.header = p.header;
    t.titleBar = p.titleBar;
    t.border = p.border;
    t.text = p.text;
    t.textDim = p.textDim;
    t.accent = p.accent;
    t.ok = p.ok;
    t.error = p.error;
    t.selection = p.selection;
    t.hover = veil | 0x16;
    t.closeHot = 0xC4372CFF;
    t.splitter = (p.accent & 0xFFFFFF00u) | 0xB0;
    t.tooltip = p.header;
    t.canvas = p.window;
    t.gridLine = p.panel;
    t.nodeBody = (p.header & 0xFFFFFF00u) | 0xF4;
    t.nodeBorder = p.fieldBorder;
    t.nodeTitle = 0xF4F4F4FF;
    t.execPin = p.light ? 0x303030FF : 0xECECECFF;
    t.backdrop = p.window >> 8;
    t.textShadows = p.textShadows;

    t.ui.text = p.text;
    t.ui.textDim = p.textDim;
    t.ui.accent = p.accent;
    t.ui.onAccent = p.onAccent;
    t.ui.button = p.button;
    t.ui.buttonHot = p.buttonHot;
    t.ui.field = p.field;
    t.ui.fieldBorder = p.fieldBorder;
    t.ui.fieldBorderFocus = p.accent;
    t.ui.rowHot = veil | 0x12;
    t.ui.stepDot = p.textDim;
    t.ui.arrowBox = p.fieldBorder;
    t.ui.card = p.field;
    t.ui.cardSelected = p.selection;
    return t;
}

// clang-format off
const std::array<EditorTheme, 4>& themes() {
    static const std::array<EditorTheme, 4> all = {
        // Neutral dark gray, blue accent (the default: nothing tints the scene or the thumbnails)
        make({.key = "graphite", .name = trKey("Graphite"),
              .window = 0x1B1B1CFF, .panel = 0x252526FF, .header = 0x2F2F31FF, .titleBar = 0x3C3D40FF, .border = 0x111112FF,
              .field = 0x1A1A1BFF, .fieldBorder = 0x48484CFF, .button = 0x3A3A3DFF, .buttonHot = 0x4C4D52FF,
              .text = 0xE2E2E2FF, .textDim = 0x9B9B9FFF, .accent = 0x5AA2F0FF, .onAccent = 0x08121EFF,
              .selection = 0x2C4F7AFF, .ok = 0x82C56EFF, .error = 0xEC6B5CFF, .light = false, .textShadows = false}),
        // Cool blue gray, light turquoise accent
        make({.key = "slate", .name = trKey("Slate"),
              .window = 0x1A1E26FF, .panel = 0x232934FF, .header = 0x2C3441FF, .titleBar = 0x3A4556FF, .border = 0x10131AFF,
              .field = 0x181C24FF, .fieldBorder = 0x455064FF, .button = 0x364052FF, .buttonHot = 0x475570FF,
              .text = 0xDDE3EDFF, .textDim = 0x93A0B6FF, .accent = 0x6FCBDCFF, .onAccent = 0x06191EFF,
              .selection = 0x2B5568FF, .ok = 0x8FCB7AFF, .error = 0xEE7466FF, .light = false, .textShadows = false}),
        // Light gray for bright rooms
        make({.key = "light", .name = trKey("Light##theme"),
              .window = 0xD4D5D8FF, .panel = 0xE9EAECFF, .header = 0xDADBDFFF, .titleBar = 0xBFC3CAFF, .border = 0xA9ABB1FF,
              .field = 0xF8F8F9FF, .fieldBorder = 0x9FA2A9FF, .button = 0xCFD1D6FF, .buttonHot = 0xBCC0C8FF,
              .text = 0x1C1D20FF, .textDim = 0x5C5F66FF, .accent = 0x1E68C8FF, .onAccent = 0xFFFFFFFF,
              .selection = 0xB7D2F3FF, .ok = 0x2D7D32FF, .error = 0xC0281FFF, .light = true, .textShadows = false}),
        // The look of the game: warm brown-black, bronze, gold
        make({.key = "bronze", .name = trKey("Bronze"),
              .window = 0x0B0907FF, .panel = 0x14100CFF, .header = 0x1F1811FF, .titleBar = 0x3B2B1DFF, .border = 0x5A4632FF,
              .field = 0x0B0907FF, .fieldBorder = 0x5A4A38FF, .button = 0x2C241CFF, .buttonHot = 0x6E4424FF,
              .text = 0xF2EBDDFF, .textDim = 0xB5AA96FF, .accent = 0xE8BE6AFF, .onAccent = 0x16110CFF,
              .selection = 0x3A2A18FF, .ok = 0x9CCB78FF, .error = 0xE0705EFF, .light = false, .textShadows = true}),
    };
    return all;
}
// clang-format on

} // namespace

std::span<const EditorTheme> editorThemes() { return themes(); }

const EditorTheme& editorTheme(std::string_view key) {
    for (const EditorTheme& t : themes())
        if (key == t.key) return t;
    return themes().front();
}
