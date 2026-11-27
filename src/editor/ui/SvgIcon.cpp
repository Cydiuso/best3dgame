#include "editor/ui/SvgIcon.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace {

constexpr float kPi = 3.14159265f;

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Reads the numbers and letters of a path ("M6 9l6 6 6-6") or of a list of points; commas and spaces separate
struct Reader {
    std::string_view text;
    size_t           at = 0;

    void skip() {
        while (at < text.size() && (std::isspace((unsigned char)text[at]) || text[at] == ',')) ++at;
    }
    bool done() {
        skip();
        return at >= text.size();
    }
    // Numbers may follow each other without a separator ("1.5.5" = 1.5 and 0.5, "6-6" = 6 and -6)
    bool number(float& value) {
        skip();
        size_t i = at, digits = 0;
        if (i < text.size() && (text[i] == '-' || text[i] == '+')) ++i;
        for (; i < text.size() && isDigit(text[i]); ++i) ++digits;
        if (i < text.size() && text[i] == '.')
            for (++i; i < text.size() && isDigit(text[i]); ++i) ++digits;
        if (digits == 0) return false;
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
            size_t j = i + 1;
            if (j < text.size() && (text[j] == '-' || text[j] == '+')) ++j;
            if (j < text.size() && isDigit(text[j])) {
                while (j < text.size() && isDigit(text[j])) ++j;
                i = j;
            }
        }
        // strtof instead of from_chars: libc++ (Android) cannot do that for floating-point numbers yet
        value = std::strtof(std::string(text.substr(at, i - at)).c_str(), nullptr);
        at = i;
        return true;
    }
    // The two flags of an arc are single digits, often written without a separator ("0 01 2 2")
    bool flag(bool& value) {
        skip();
        if (at >= text.size() || (text[at] != '0' && text[at] != '1')) return false;
        value = text[at++] == '1';
        return true;
    }
    bool command(char& c) {
        skip();
        if (at >= text.size() || !std::isalpha((unsigned char)text[at])) return false;
        c = text[at++];
        return true;
    }
};

// Collects the figures of one element: a pen that moves and draws straight pieces
struct Pen {
    SvgIcon::Part& part;
    float          startX = 0, startY = 0; // where the current figure began
    float          x = 0, y = 0;

    void moveTo(float nx, float ny) {
        close(false);
        startX = x = nx;
        startY = y = ny;
    }
    void lineTo(float nx, float ny) {
        part.segments.push_back({x, y, nx, ny});
        x = nx;
        y = ny;
    }
    // Back to the start of the figure. drawn: the way there belongs to the outline ("Z"); otherwise it only closes
    // the figure for the filling
    void close(bool drawn) {
        if (x != startX || y != startY) (drawn ? part.segments : part.closing).push_back({x, y, startX, startY});
        x = startX;
        y = startY;
    }
    void cubicTo(float x1, float y1, float x2, float y2, float x3, float y3) {
        constexpr int kSteps = 12;
        const float   x0 = x, y0 = y;
        for (int i = 1; i <= kSteps; ++i) {
            const float t = (float)i / kSteps, u = 1 - t;
            const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
            lineTo(a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3);
        }
    }
    void quadTo(float x1, float y1, float x2, float y2) {
        // the same curve as a cubic one
        cubicTo(x + (x1 - x) * 2 / 3, y + (y1 - y) * 2 / 3, x2 + (x1 - x2) * 2 / 3, y2 + (y1 - y2) * 2 / 3, x2, y2);
    }
    // Arc of an ellipse as SVG describes it: radii, rotation (degrees), "the large one of the two", "clockwise", end
    // point – converted to center and angles (SVG 1.1, appendix F.6.5)
    void arcTo(float rx, float ry, float rotation, bool large, bool sweep, float x2, float y2) {
        rx = std::fabs(rx);
        ry = std::fabs(ry);
        if (rx < 1e-6f || ry < 1e-6f || (x == x2 && y == y2)) {
            lineTo(x2, y2);
            return;
        }
        const float phi = rotation * kPi / 180, cosP = std::cos(phi), sinP = std::sin(phi);
        const float dx = (x - x2) * 0.5f, dy = (y - y2) * 0.5f;
        const float px = cosP * dx + sinP * dy, py = -sinP * dx + cosP * dy;
        const float lambda = px * px / (rx * rx) + py * py / (ry * ry);
        if (lambda > 1) { // radii too small to reach the end point: enlarged until they do
            rx *= std::sqrt(lambda);
            ry *= std::sqrt(lambda);
        }
        const float num = rx * rx * ry * ry - rx * rx * py * py - ry * ry * px * px;
        const float den = rx * rx * py * py + ry * ry * px * px;
        const float coef = (large != sweep ? 1.0f : -1.0f) * std::sqrt(std::max(0.0f, num / den));
        const float cxp = coef * rx * py / ry, cyp = -coef * ry * px / rx;
        const float cx = cosP * cxp - sinP * cyp + (x + x2) * 0.5f, cy = sinP * cxp + cosP * cyp + (y + y2) * 0.5f;
        const float from = std::atan2((py - cyp) / ry, (px - cxp) / rx);
        float       turn = std::atan2((-py - cyp) / ry, (-px - cxp) / rx) - from;
        if (!sweep && turn > 0) turn -= 2 * kPi;
        if (sweep && turn < 0) turn += 2 * kPi;
        const int steps = std::max(2, (int)std::ceil(std::fabs(turn) / (kPi / 16)));
        for (int i = 1; i < steps; ++i) {
            const float t = from + turn * (float)i / (float)steps, c = std::cos(t), s = std::sin(t);
            lineTo(cx + rx * c * cosP - ry * s * sinP, cy + rx * c * sinP + ry * s * cosP);
        }
        lineTo(x2, y2); // exactly the end point
    }
    void ellipse(float cx, float cy, float rx, float ry) {
        constexpr int kSteps = 40;
        moveTo(cx + rx, cy);
        for (int i = 1; i < kSteps; ++i) {
            const float t = 2 * kPi * (float)i / kSteps;
            lineTo(cx + rx * std::cos(t), cy + ry * std::sin(t));
        }
        close(true);
    }
};

// The attribute "d" of a path. false = something in it could not be read (what came before it stays)
bool readPath(std::string_view d, Pen& pen) {
    Reader r{d};
    char   cmd = 0, before = 0;        // before: the command before this one, in capitals
    float  controlX = 0, controlY = 0; // last control point (S and T continue the curve from it)
    while (!r.done()) {
        char c;
        if (r.command(c)) cmd = c;
        else if (cmd == 'M') cmd = 'L'; // further pairs after a "move" are lines
        else if (cmd == 'm') cmd = 'l';
        else if (cmd == 0 || cmd == 'Z' || cmd == 'z') return false;
        const bool  relative = std::islower((unsigned char)cmd) != 0;
        const float ox = relative ? pen.x : 0, oy = relative ? pen.y : 0;
        const char  kind = (char)std::toupper((unsigned char)cmd);
        float       a[6] = {};
        auto read = [&](int count) {
            for (int i = 0; i < count; ++i)
                if (!r.number(a[i])) return false;
            return true;
        };
        switch (kind) {
        case 'M':
            if (!read(2)) return false;
            pen.moveTo(ox + a[0], oy + a[1]);
            break;
        case 'L':
            if (!read(2)) return false;
            pen.lineTo(ox + a[0], oy + a[1]);
            break;
        case 'H':
            if (!read(1)) return false;
            pen.lineTo(ox + a[0], pen.y);
            break;
        case 'V':
            if (!read(1)) return false;
            pen.lineTo(pen.x, oy + a[0]);
            break;
        case 'C':
            if (!read(6)) return false;
            controlX = ox + a[2];
            controlY = oy + a[3];
            pen.cubicTo(ox + a[0], oy + a[1], controlX, controlY, ox + a[4], oy + a[5]);
            break;
        case 'S': { // first control point = the last one mirrored at the current point
            if (!read(4)) return false;
            const bool  follows = before == 'C' || before == 'S';
            const float x1 = follows ? 2 * pen.x - controlX : pen.x, y1 = follows ? 2 * pen.y - controlY : pen.y;
            controlX = ox + a[0];
            controlY = oy + a[1];
            pen.cubicTo(x1, y1, controlX, controlY, ox + a[2], oy + a[3]);
            break;
        }
        case 'Q':
            if (!read(4)) return false;
            controlX = ox + a[0];
            controlY = oy + a[1];
            pen.quadTo(controlX, controlY, ox + a[2], oy + a[3]);
            break;
        case 'T': {
            if (!read(2)) return false;
            const bool follows = before == 'Q' || before == 'T';
            controlX = follows ? 2 * pen.x - controlX : pen.x;
            controlY = follows ? 2 * pen.y - controlY : pen.y;
            pen.quadTo(controlX, controlY, ox + a[0], oy + a[1]);
            break;
        }
        case 'A': {
            bool large = false, sweep = false;
            if (!read(3) || !r.flag(large) || !r.flag(sweep) || !r.number(a[3]) || !r.number(a[4])) return false;
            pen.arcTo(a[0], a[1], a[2], large, sweep, ox + a[3], oy + a[4]);
            break;
        }
        case 'Z': pen.close(true); break;
        default: return false;
        }
        before = kind;
    }
    return true;
}

// The attributes of one tag: name="value" (or with single quotes)
using Attributes = std::vector<std::pair<std::string_view, std::string_view>>;

Attributes readAttributes(std::string_view tag) {
    Attributes out;
    size_t     i = 0;
    while (i < tag.size()) {
        while (i < tag.size() && (std::isspace((unsigned char)tag[i]) || tag[i] == '/')) ++i;
        const size_t nameStart = i;
        while (i < tag.size() && tag[i] != '=' && !std::isspace((unsigned char)tag[i])) ++i;
        const std::string_view name = tag.substr(nameStart, i - nameStart);
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) ++i;
        if (i >= tag.size() || tag[i] != '=') continue; // attribute without a value
        ++i;
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) ++i;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) break;
        const char   quote = tag[i++];
        const size_t end = tag.find(quote, i);
        if (end == std::string_view::npos) break;
        out.emplace_back(name, tag.substr(i, end - i));
        i = end + 1;
    }
    return out;
}

const std::string_view* find(const Attributes& attributes, std::string_view name) {
    for (const auto& [key, value] : attributes)
        if (key == name) return &value;
    return nullptr;
}

float numberOf(const Attributes& attributes, std::string_view name, float fallback = 0) {
    const std::string_view* value = find(attributes, name);
    float                   v = fallback;
    if (value) {
        Reader r{*value};
        if (!r.number(v)) v = fallback;
    }
    return v;
}

// Distance² of the point to the piece a-b
float distance2(const SvgIcon::Segment& s, float px, float py) {
    const float dx = s.bx - s.ax, dy = s.by - s.ay, length2 = dx * dx + dy * dy;
    float       t = length2 > 0 ? ((px - s.ax) * dx + (py - s.ay) * dy) / length2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    const float ex = s.ax + dx * t - px, ey = s.ay + dy * t - py;
    return ex * ex + ey * ey;
}

// How a ray from the point to the right crosses the piece: +1 upwards, -1 downwards, 0 not at all (winding number)
int crossing(const SvgIcon::Segment& s, float px, float py) {
    const float side = (s.bx - s.ax) * (py - s.ay) - (px - s.ax) * (s.by - s.ay);
    if (s.ay <= py) return s.by > py && side > 0 ? 1 : 0;
    return s.by <= py && side < 0 ? -1 : 0;
}

} // namespace

SvgIcon parseSvgIcon(std::string_view svg) {
    SvgIcon icon;
    auto    note = [&](std::string text) {
        if (!icon.problem.empty()) icon.problem += "; ";
        icon.problem += text;
    };
    // Style of the <svg>: applies to every element that does not say otherwise (SVG itself: filled black, no outline)
    bool  fillDefault = true, strokeDefault = false;
    float widthDefault = 1;

    size_t at = 0;
    while ((at = svg.find('<', at)) != std::string_view::npos) {
        if (svg.substr(at, 4) == "<!--") { // a comment may contain ">"
            at = svg.find("-->", at);
            if (at == std::string_view::npos) break;
            continue;
        }
        const size_t end = svg.find('>', at);
        if (end == std::string_view::npos) break;
        const std::string_view tag = svg.substr(at + 1, end - at - 1);
        at = end + 1;
        if (tag.empty() || tag[0] == '/' || tag[0] == '!' || tag[0] == '?') continue;
        size_t nameEnd = 0;
        while (nameEnd < tag.size() && !std::isspace((unsigned char)tag[nameEnd]) && tag[nameEnd] != '/') ++nameEnd;
        const std::string_view name = tag.substr(0, nameEnd);
        const Attributes       attributes = readAttributes(tag.substr(nameEnd));

        const std::string_view* fill = find(attributes, "fill");
        const std::string_view* stroke = find(attributes, "stroke");
        if (name == "svg") {
            if (fill) fillDefault = *fill != "none";
            if (stroke) strokeDefault = *stroke != "none";
            widthDefault = numberOf(attributes, "stroke-width", widthDefault);
            icon.width = numberOf(attributes, "width", icon.width);
            icon.height = numberOf(attributes, "height", icon.height);
            if (const std::string_view* box = find(attributes, "viewBox")) {
                Reader r{*box};
                float  v[4];
                if (r.number(v[0]) && r.number(v[1]) && r.number(v[2]) && r.number(v[3]) && v[2] > 0 && v[3] > 0) {
                    icon.minX = v[0];
                    icon.minY = v[1];
                    icon.width = v[2];
                    icon.height = v[3];
                }
            }
            continue;
        }
        if (name == "title" || name == "desc" || name == "defs" || name == "metadata") continue;
        if (name == "g") {
            if (fill || stroke || find(attributes, "transform") || find(attributes, "stroke-width"))
                note("a group with its own style or transform is not applied");
            continue;
        }

        SvgIcon::Part part;
        part.filled = fill ? *fill != "none" : fillDefault;
        const bool stroked = stroke ? *stroke != "none" : strokeDefault;
        part.strokeWidth = stroked ? numberOf(attributes, "stroke-width", widthDefault) : 0;
        Pen pen{part};
        if (name == "path") {
            const std::string_view* d = find(attributes, "d");
            if (!d || !readPath(*d, pen)) note("a path could not be read completely");
            pen.close(false);
        } else if (name == "line") {
            pen.moveTo(numberOf(attributes, "x1"), numberOf(attributes, "y1"));
            pen.lineTo(numberOf(attributes, "x2"), numberOf(attributes, "y2"));
        } else if (name == "polyline" || name == "polygon") {
            const std::string_view* points = find(attributes, "points");
            Reader r{points ? *points : std::string_view{}};
            float  x, y;
            for (bool first = true; r.number(x) && r.number(y); first = false) {
                if (first) pen.moveTo(x, y);
                else pen.lineTo(x, y);
            }
            pen.close(name == "polygon");
        } else if (name == "circle") {
            const float radius = numberOf(attributes, "r");
            pen.ellipse(numberOf(attributes, "cx"), numberOf(attributes, "cy"), radius, radius);
        } else if (name == "ellipse") {
            pen.ellipse(numberOf(attributes, "cx"), numberOf(attributes, "cy"), numberOf(attributes, "rx"),
                        numberOf(attributes, "ry"));
        } else if (name == "rect") {
            const float x = numberOf(attributes, "x"), y = numberOf(attributes, "y");
            const float w = numberOf(attributes, "width"), h = numberOf(attributes, "height");
            // Rounded corners: one radius given applies to both directions
            float rx = numberOf(attributes, "rx", -1), ry = numberOf(attributes, "ry", -1);
            if (rx < 0) rx = std::max(ry, 0.0f);
            if (ry < 0) ry = rx;
            rx = std::min(rx, w * 0.5f);
            ry = std::min(ry, h * 0.5f);
            pen.moveTo(x + rx, y);
            pen.lineTo(x + w - rx, y);
            pen.arcTo(rx, ry, 0, false, true, x + w, y + ry);
            pen.lineTo(x + w, y + h - ry);
            pen.arcTo(rx, ry, 0, false, true, x + w - rx, y + h);
            pen.lineTo(x + rx, y + h);
            pen.arcTo(rx, ry, 0, false, true, x, y + h - ry);
            pen.lineTo(x, y + ry);
            pen.arcTo(rx, ry, 0, false, true, x + rx, y);
            pen.close(true);
        } else {
            note("element <" + std::string(name) + "> is not known");
            continue;
        }
        if (find(attributes, "transform")) note("a transform is not applied");
        if (!part.segments.empty() && (part.filled || part.strokeWidth > 0)) icon.parts.push_back(std::move(part));
    }
    if (icon.parts.empty()) note("nothing to draw in it");
    return icon;
}

// Per pixel the distance to the outlines decides: within half the line width fully covered, one pixel of transition
// around it. That gives round ends and corners by itself and smooth edges without sampling a pixel several times.
std::vector<uint8_t> rasterizeSvgIcon(const SvgIcon& icon, int size, float minStroke) {
    std::vector<uint8_t> out((size_t)size * (size_t)size, 0);
    if (size <= 0 || icon.width <= 0 || icon.height <= 0) return out;
    const float scale = (float)size / std::max(icon.width, icon.height); // pixels per unit of the file
    const float offsetX = ((float)size - icon.width * scale) * 0.5f, offsetY = ((float)size - icon.height * scale) * 0.5f;
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px) {
            const float x = ((float)px + 0.5f - offsetX) / scale + icon.minX;
            const float y = ((float)py + 0.5f - offsetY) / scale + icon.minY;
            float       cover = 0;
            for (const SvgIcon::Part& part : icon.parts) {
                float outline2 = 1e12f, edge2 = 1e12f;
                int   winding = 0;
                for (const SvgIcon::Segment& s : part.segments) {
                    outline2 = std::min(outline2, distance2(s, x, y));
                    if (part.filled) winding += crossing(s, x, y);
                }
                if (part.strokeWidth > 0) {
                    const float half = std::max(part.strokeWidth * scale, minStroke) * 0.5f;
                    cover = std::max(cover, half + 0.5f - std::sqrt(outline2) * scale);
                }
                if (part.filled) {
                    edge2 = outline2;
                    for (const SvgIcon::Segment& s : part.closing) {
                        edge2 = std::min(edge2, distance2(s, x, y));
                        winding += crossing(s, x, y);
                    }
                    const float edge = std::sqrt(edge2) * scale; // pixels to the border of the figure
                    cover = std::max(cover, winding != 0 ? 0.5f + edge : 0.5f - edge);
                }
            }
            out[(size_t)py * (size_t)size + (size_t)px] = (uint8_t)std::lround(std::clamp(cover, 0.0f, 1.0f) * 255.0f);
        }
    return out;
}
