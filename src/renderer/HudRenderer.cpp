#include "renderer/HudRenderer.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#endif

#include <cstddef>
#include <span>
#include <string>

#include "core/Log.h"
#include "renderer/Overlay.h"
#include "renderer/Pipeline.h"

namespace {

const uint32_t kVertSpv[] = {
#include "hud.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "hud.frag.inc"
};

// muss zum push_constant-Block in hud.vert/.frag passen
struct PushConstants {
    float screen[2];
    float srgbTarget; // 1 = Ziel speichert sRGB, Farben vorher linearisieren
    float pad_;
};

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(HudRenderer::Instance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, rect)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(HudRenderer::Instance, color)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_UINT, .offset = (uint32_t)offsetof(HudRenderer::Instance, bits)},
};

#ifdef _WIN32
// Rastert die Zeichen 0x20..0xFF einer nicht geglätteten Systemschrift in 8x16-Bitmasken
std::array<std::array<uint32_t, 4>, 256> rasterizeFont() {
    constexpr int W = Overlay::kGlyphWidth, H = Overlay::kGlyphHeight;
    std::array<std::array<uint32_t, 4>, 256> glyphs{};

    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = W, .biHeight = -H, .biPlanes = 1, .biBitCount = 32};
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!dc || !bitmap || !pixels) fatal("Schrift konnte nicht erzeugt werden (GDI).");
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

    // größte Schriftgröße, deren Zeichen in die Zelle passen
    HFONT font = nullptr;
    TEXTMETRICW tm{};
    for (int size = H; size >= 8; --size) {
        HFONT candidate = CreateFontW(-size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                      CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        SelectObject(dc, candidate);
        GetTextMetricsW(dc, &tm);
        SIZE extent{};
        GetTextExtentPoint32W(dc, L"W", 1, &extent);
        if (tm.tmHeight <= H && extent.cx <= W) {
            font = candidate;
            break;
        }
        SelectObject(dc, GetStockObject(SYSTEM_FONT));
        DeleteObject(candidate);
    }
    if (!font) fatal("Keine passende Schrift gefunden.");

    SetTextColor(dc, RGB(255, 255, 255));
    SetBkColor(dc, RGB(0, 0, 0));
    SetBkMode(dc, OPAQUE);
    SIZE cell{};
    GetTextExtentPoint32W(dc, L"W", 1, &cell);
    const int offsetX = (W - cell.cx) / 2;
    const int offsetY = (H - tm.tmHeight) / 2;
    const RECT full{0, 0, W, H};

    for (int c = 0x20; c < 0x100; ++c) {
        if (c >= 0x7F && c < 0xA0) continue; // Steuerzeichen
        wchar_t wc = (wchar_t)c;             // Latin-1 = erste 256 Unicode-Zeichen
        ExtTextOutW(dc, offsetX, offsetY, ETO_OPAQUE, &full, &wc, 1, nullptr);
        GdiFlush();
        const auto* px = static_cast<const uint32_t*>(pixels);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if ((px[y * W + x] & 0xFF) > 127) {
                    int bit = y * W + x;
                    glyphs[c][bit >> 5] |= 1u << (bit & 31);
                }
    }

    SelectObject(dc, oldBitmap);
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return glyphs;
}

#else
// Rastert die Zeichen 0x20..0xFF einer nicht geglätteten Festbreitenschrift (fontconfig: "monospace:bold")
// mit FreeType in 8x16-Bitmasken
std::string findMonospaceFont() {
    std::string file;
    if (!FcInit()) return file;
    FcPattern* pattern = FcNameParse(reinterpret_cast<const FcChar8*>("monospace:bold"));
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    FcResult result = FcResultNoMatch;
    if (FcPattern* match = FcFontMatch(nullptr, pattern, &result)) {
        FcChar8* path = nullptr;
        if (FcPatternGetString(match, FC_FILE, 0, &path) == FcResultMatch && path)
            file = reinterpret_cast<const char*>(path);
        FcPatternDestroy(match);
    }
    FcPatternDestroy(pattern);
    return file;
}

std::array<std::array<uint32_t, 4>, 256> rasterizeFont() {
    constexpr int W = Overlay::kGlyphWidth, H = Overlay::kGlyphHeight;
    std::array<std::array<uint32_t, 4>, 256> glyphs{};

    const std::string fontFile = findMonospaceFont();
    if (fontFile.empty()) fatal("Keine Festbreitenschrift gefunden (fontconfig: monospace).");
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    if (FT_Init_FreeType(&library) != 0) fatal("FreeType konnte nicht initialisiert werden.");
    if (FT_New_Face(library, fontFile.c_str(), 0, &face) != 0) fatal("Schrift {} konnte nicht geladen werden.", fontFile);

    constexpr FT_Int32 kLoadFlags = FT_LOAD_TARGET_MONO | FT_LOAD_MONOCHROME;
    // größte Schriftgröße, deren Zeichen in die Zelle passen
    int ascender = 0, height = 0, advance = 0;
    bool found = false;
    for (int size = H; size >= 8 && !found; --size) {
        if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)size) != 0) continue;
        ascender = (int)(face->size->metrics.ascender >> 6);
        height = ascender - (int)(face->size->metrics.descender >> 6);
        if (FT_Load_Char(face, 'W', kLoadFlags) != 0) continue;
        advance = (int)(face->glyph->advance.x >> 6);
        found = height <= H && advance <= W;
    }
    if (!found) fatal("Keine passende Schriftgröße in {} gefunden.", fontFile);

    const int offsetX = (W - advance) / 2;
    const int baseline = (H - height) / 2 + ascender;

    for (int c = 0x20; c < 0x100; ++c) {
        if (c >= 0x7F && c < 0xA0) continue; // Steuerzeichen
        // Latin-1 = erste 256 Unicode-Zeichen
        if (FT_Load_Char(face, (FT_ULong)c, FT_LOAD_RENDER | kLoadFlags) != 0) continue;
        const FT_GlyphSlot slot = face->glyph;
        const FT_Bitmap& bm = slot->bitmap;
        for (int row = 0; row < (int)bm.rows; ++row) {
            const int y = baseline - slot->bitmap_top + row;
            if (y < 0 || y >= H) continue;
            const unsigned char* line = bm.buffer + row * bm.pitch;
            for (int col = 0; col < (int)bm.width; ++col) {
                const int x = offsetX + slot->bitmap_left + col;
                if (x < 0 || x >= W) continue;
                const bool on = bm.pixel_mode == FT_PIXEL_MODE_MONO ? (line[col >> 3] & (0x80 >> (col & 7))) != 0
                                                                    : line[col] > 127;
                if (on) {
                    int bit = y * W + x;
                    glyphs[c][bit >> 5] |= 1u << (bit & 31);
                }
            }
        }
    }

    FT_Done_Face(face);
    FT_Done_FreeType(library);
    return glyphs;
}
#endif

} // namespace

void HudRenderer::init(VkDevice device) {
    glyphs_ = rasterizeFont();
    layout_ = createPipelineLayout(device, sizeof(PushConstants));
}

void HudRenderer::createPipelines(VkDevice device, const TargetFormat& target) {
    srgbTarget_ = target.color == VK_FORMAT_B8G8R8A8_SRGB || target.color == VK_FORMAT_R8G8B8A8_SRGB;
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
    });
}

void HudRenderer::destroy(VkDevice device) {
    buffer_.destroy(device);
    destroyPipelines(device);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    layout_ = VK_NULL_HANDLE;
}

void HudRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void HudRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkExtent2D screen,
                         const Overlay& overlay) {
    instances_.clear();
    for (const OverlayQuad& q : overlay.quads()) {
        Instance inst{.rect = {q.x, q.y, q.w, q.h}};
        // 0xRRGGBBAA -> Bytes R, G, B, A im Speicher
        inst.color = ((q.color >> 24) & 0xFF) | ((q.color >> 8) & 0xFF00) | ((q.color << 8) & 0xFF0000) |
                     ((q.color & 0xFF) << 24);
        if (q.glyph == Overlay::kSolid) {
            for (uint32_t& b : inst.bits) b = 0xFFFFFFFF;
        } else {
            const Glyph& g = glyphs_[q.glyph & 0xFF];
            for (int i = 0; i < 4; ++i) inst.bits[i] = g[i];
        }
        instances_.push_back(inst);
    }
    if (instances_.empty()) return;

    VkBuffer buffer = buffer_.upload(ctx, frameSlot, std::as_bytes(std::span(instances_)));
    const PushConstants pc{
        .screen = {(float)screen.width, (float)screen.height},
        .srgbTarget = srgbTarget_ ? 1.0f : 0.0f,
    };
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &offset);
    vkCmdDraw(cmd, 6, (uint32_t)instances_.size(), 0, 0);
}
