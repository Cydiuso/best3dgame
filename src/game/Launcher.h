#pragma once

// What the engine's own menu shows instead of a world (Launcher.cpp): a painted backdrop that belongs to no genre, the
// pictures of the projects, and the projects and last played worlds of the start page.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "server/WorldStore.h"

class Overlay;
class Renderer;

// The section x, y, w, h of an RGBA image (rows from the top; stride: pixels per row) scaled down into cellW x cellH
// pixels: the largest part of it with that shape from its middle, each pixel the mean of its block
void shrinkPicture(const uint32_t* rgba, int stride, int x, int y, int w, int h, uint32_t* to, int toStride, int cellW, int cellH);
// The same as the picture of a project (a BMP file of 320 x 180, logic/Project.h autoProjectPicture)
bool writeProjectPicture(const std::filesystem::path& file, const uint32_t* rgba, int stride, int x, int y, int w, int h);

class LauncherArt {
public:
    // Takes the saved worlds, reads the projects anew and puts backdrop and pictures into the renderer's image atlas
    void refresh(Renderer& renderer, std::vector<WorldInfo> worlds);
    void outdate() { fresh_ = false; }
    bool fresh() const { return fresh_; }

    // The whole screen (pixels); project: its picture lies softly in it, empty = the plain backdrop
    void drawBackdrop(Overlay& o, float w, float h, std::string_view project) const;
    // The picture of a project filling this rectangle; one without a picture: painted in colors made of its name
    void drawPicture(Overlay& o, float x, float y, float w, float h, std::string_view project) const;

    const std::vector<WorldInfo>&   recent() const { return recent_; }     // played worlds, last played first
    const std::vector<std::string>& projects() const { return projects_; } // those played last first

private:
    int cellOf(std::string_view project) const; // of its picture in the atlas, -1 = it has none

    std::vector<WorldInfo>   recent_;
    std::vector<std::string> projects_;
    std::vector<std::string> pictures_; // the projects with a picture, by their cell
    bool                     fresh_ = false;
};
