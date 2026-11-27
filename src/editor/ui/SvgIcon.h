#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Small vector images for the interface: reads the simple SVG files icon sets are made of and rasterizes them in
// exactly the size they are shown in (an icon scaled from a fixed image would be blurred or lose thin lines).
//
// Known: the elements path (all commands, also arcs), line, polyline, polygon, circle, ellipse and rect (with rounded
// corners), with the attributes fill, stroke and stroke-width – on the element or on the <svg> itself. Outlines always
// get round ends and round corners. Not known: groups with their own style, transforms, gradients, text, CSS. Colors
// of the file are ignored (only "none" counts): the result is a coverage per pixel, the caller tints it.
struct SvgIcon {
    struct Segment {
        float ax, ay, bx, by; // in units of the file (viewBox)
    };
    struct Part { // one element of the file
        std::vector<Segment> segments;    // its outline, curves as short straight pieces
        std::vector<Segment> closing;     // pieces that close open figures – they only count for the filling
        float                strokeWidth = 0; // in units of the file; 0 = no outline
        bool                 filled = false;
    };
    std::vector<Part> parts;
    float             minX = 0, minY = 0, width = 24, height = 24; // viewBox
    std::string       problem;                                     // what could not be read (empty = everything)
};

SvgIcon parseSvgIcon(std::string_view svg);

// Coverage 0..255 per pixel, size x size pixels (row by row); the viewBox fills the square. Thin outlines are drawn at
// least minStroke pixels wide (below that small icons would turn gray and patchy)
std::vector<uint8_t> rasterizeSvgIcon(const SvgIcon& icon, int size, float minStroke = 1.25f);
