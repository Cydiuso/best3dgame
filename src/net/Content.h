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
// The rules (the graph) are not included: the logic runs only on the server.
struct ContentPack {
    std::string          templates; // templates (text as in templates.txt)
    std::string          scene;     // map (text as in scene.txt); empty = valley from seed and settings
    std::vector<uint8_t> heights;   // heights of a custom map (as heights.bin)
    // Models of the templates (.glb from the project's "models" folder): file name and content
    struct File {
        std::string          name;
        std::vector<uint8_t> bytes;
    };
    std::vector<File>    files;
    std::string          rules;     // play style of the project (text as in project.txt, rules/SideScroller.h playRulesText)
};

constexpr uint32_t kMaxContentBytes = 16u << 20; // largest map: ±1200 m = 3.7 MB of heights

std::vector<uint8_t> packContent(const ContentPack& pack);
bool                 unpackContent(std::span<const uint8_t> bytes, ContentPack& pack);
// Checksum over the block (FNV-1a): lets the client tell whether all chunks arrived correctly
uint32_t contentHash(std::span<const uint8_t> bytes);
