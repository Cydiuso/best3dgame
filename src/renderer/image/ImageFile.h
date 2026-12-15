#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A state of a picture whose cells lie side by side (a line "anim" of a pixel picture): which cells it shows, in this
// order, and how long each (or after how much way - a step of a figure). The names the engine looks for are those of
// a map in 2D (game/FlatView.h: a figure stand, walk, run, rise, top, fall, land, hurt, defeat; an enemy idle, move,
// hurt, defeat; anything else of the map idle)
struct PictureState {
    std::string        name;
    std::vector<int>   cells;        // 0-based, may repeat (1 2 3 2: there and back)
    std::vector<float> seconds;      // how long each cell shows (s; as many as cells)
    float              way = 0;      // m of way per cell instead of the time (> 0): the cell follows how far it went
    float              below = 0;    // m/s: a walk is shown below this speed (0 = the engine's)
    bool               once = false; // it stays on its last cell instead of starting over
    float length() const;            // s: all its cells once
    int   cellAt(float seconds) const;   // the cell this long after it began (looped, or held at the end)
    int   cellAtWay(float meters) const; // the cell after this way (m, looped)
};
// Where a figure holds a torch in a cell (line "hand"): a pixel of the cell from its top left, how far what it
// holds is turned there (a blow swings the torch forward) and which state of its picture it shows (the smear of a
// swing belongs to the torch: it turns with it)
struct PictureHand {
    int         cell = -1; // 0-based, -1 = every cell
    int         x = 0, y = 0;
    float       turn = 0;  // degrees, clockwise for a picture facing right (90: the torch points ahead)
    std::string hold;      // a state of the held picture ("swing"); empty: its "idle"
};
// What a picture says of its cells: its states and the hand of a figure (where it holds a torch)
struct PictureCells {
    std::vector<PictureState> states;
    std::vector<PictureHand>  hands;
    int                       sink = 0; // pixels its bottom reaches below the foot point (line "sink")
    bool                      drape = false; // its columns reach down to an uneven ground (line "drape")
    const PictureState* find(std::string_view name) const; // nullptr = it has no such state
    const PictureHand*  hand(int cell) const;              // nullptr = none said for this cell
};

// Read an image file (PNG, JPG, BMP) – via stb_image (third_party/stb, public domain). For textures next to the
// program. Also a pixel picture: pixel art written as text (decodePixelPicture, file *.pix).
struct ImageFile {
    int                  width = 0, height = 0;
    int                  channels = 0;  // per pixel (as requested)
    std::vector<uint8_t> pixels;        // row by row from the top, channels bytes per pixel
    int                  frames = 1;    // pictures side by side, each width / frames wide (a pixel picture says it)
    PictureCells         cells;         // what a pixel picture says of them (empty for any other file)
    std::string          image;         // a pixel picture whose pixels are another image file (its line "image")

    bool valid() const { return !pixels.empty(); }
};

// channels: 1 = gray, 3 = RGB, 4 = RGBA (converted). Empty result if the file is missing or broken.
ImageFile loadImageFile(const std::filesystem::path& path, int channels);
// As above, from the content of an image file in memory (e.g. embedded in a glTF model). A pixel picture too
ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels);

// A pixel picture: pixel art as text, line by line (a map in 2D draws its built-in looks so, assets/pixel/looks.txt;
// a project may bring its own as images/NAME.pix):
//   pixels W H [FRAMES]   size of one frame in pixels; FRAMES frames lie side by side (W * FRAMES wide)
//   color C #RRGGBB       what the character C stands for ('.' is always transparent; a later line wins)
//   row TEXT              one row from the top, W * FRAMES characters (missing ones are transparent); H rows
//   image FILE            the pixels are those of this image file beside it instead (a PNG strip of FRAMES cells,
//                         each W x H; no rows): a picture drawn elsewhere that gets its states here
//   anim NAME CELLS... [ms T...] [m WAY] [below SPEED] [once]
//                         a state (PictureState): its cells from 1, also ranges ("3-6"); ms: how long each shows (one
//                         value for all or one per cell, default 100); m: way per cell instead (a step); below: m/s
//                         under which a walk shows; once: it stays on its last cell
//   hand [CELL] X Y [turn DEGREES] [hold STATE]
//                         where the hand of a figure is in a cell (from 1; without: every cell) - the pixel X, Y counted
//                         from 0 at the top left of the cell; a carried torch is held there, turned clockwise by DEGREES
//                         about the hand (90: pointing ahead; mirrored with the figure), showing its state STATE (the
//                         torch.held of the engine has "swing": its smear of flame)
//   sink N                its lowest N rows reach below the foot point, into the ground (a soft body that sits in the
//                         grass and still touches an uneven ground where it stands a little higher; at most 8)
//   drape                 standing on a ground of pixels, each of its columns reaches down to the ground below it (at
//                         most 4 pixels: its lowest 3 rows move down, the row above them fills the gap): a soft body
//                         that follows a slope or a hill; the rest stays where it is (what is hit on top keeps its place)
// Other lines are left out (# comments). RGBA; empty if "pixels" is missing or the size is out of 1..1024 (with "image":
// no pixels, only the size, the cells and the name of the image - the caller takes the pixels from it).
ImageFile decodePixelPicture(std::string_view text);
