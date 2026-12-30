#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Content of the world that a client cannot generate from the seed: the templates of the project (logic/Project.h) with
// their models and the map (scene from the editor, scene/Scene.h). The server packs them into one block once at
// startup; the client downloads it in chunks when connecting (ContentRequestMsg/ContentMsg, see Protocol.h) and builds
// the same world from it. So no fellow player needs the project's files – and everyone has exactly the server's state.
//
// A project every player has (Project::sendContent false, "content installed") sends none of the map and the files:
// the block then names the project and its map and, for each of them, what the server has (checks: name, size,
// checksum). The client takes them from its own copy of the project and compares (Game::takeInstalledContent) - so
// they may be as large as they like, nothing of them goes over the network.
//
// The rules (the graph) are not included: the logic runs only on the server.
struct ContentPack {
    std::string          templates; // templates (text as in templates.txt)
    std::string          scene;     // map (text as in scene.txt); empty = the landscape from seed and settings
    std::vector<uint8_t> heights;   // heights of a custom map (as heights.bin)
    // Models of the templates (.glb from the project's "models" folder): file name and content
    struct File {
        std::string          name;
        std::vector<uint8_t> bytes;
    };
    std::vector<File>    files;
    std::string          landscape; // the landscape template whose look is shown (Project::groundDefOf, detailsOf, lifeOf)
    std::string          rules;     // characters and cameras of the match (rules/PlayStyle.h playStylesText)
    // A project the players have (see above): its name (empty = everything is in this block), its map, and what the
    // server has of the map (kMapCheck: Scene::text, kHeightsCheck: its heights) and of every file it would send
    std::string          project;
    std::string          map;
    struct Check {
        std::string name;
        uint32_t    size = 0;
        uint32_t    hash = 0; // contentHash
    };
    std::vector<Check>   checks;
    // What was chosen for the settings of the world where it differs from the standard: lines "NAME=NUMBER" (as --setting
    // takes them). The templates above have the numbers already - this is to name the world (Game::toggleCameraInfo)
    std::string          settings;
    bool installed() const { return !project.empty(); }
};
// Names of the checks of the map (a file name always has an extension and never begins with "*")
inline constexpr std::string_view kMapCheck = "*map", kHeightsCheck = "*heights";
// ... and what the name of a file begins with that is the text of a 2D scene a template names (a screen rune shows it)
inline constexpr std::string_view kSceneFile = "*scene/";

constexpr uint32_t kMaxContentBytes = 16u << 20; // largest map: ±1200 m = 3.7 MB of heights

std::vector<uint8_t> packContent(const ContentPack& pack);
bool                 unpackContent(std::span<const uint8_t> bytes, ContentPack& pack);
// One file of a packed block without unpacking the rest; empty if the block has none of that name
std::span<const uint8_t> contentFile(std::span<const uint8_t> bytes, std::string_view name);
// Checksum over the block (FNV-1a): lets the client tell whether all chunks arrived correctly
uint32_t contentHash(std::span<const uint8_t> bytes);
