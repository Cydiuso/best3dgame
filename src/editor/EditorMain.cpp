// Editor: best3dgame_editor [--project NAME] [--scene NAME | --new custom|seed] [--workspace scene|logic|templates]
//                           [--frames N --screenshot FILE] [--script "..."] [--cam X Y Z YAW PITCH] [--time HOURS]
//                           [--novsync] [--hidden] [--new-thumbnails] [--lang CODE]
//                           [--theme graphite|slate|light|bronze]
// Without a project, scene, workspace or script it starts with the project selection.
#include <cstdlib>
#include <cstring>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "editor/Editor.h"
#include "audio/SoundBank.h"
#include "math/Math.h"
#include "renderer/passes/CloudRenderer.h"
#include "renderer/passes/TerrainTextures.h"

int main() {
    // What needs only the processor is computed beside the start of window and GPU (together about 0.5 s)
    CloudRenderer::precompute();
    TerrainTextures::precompute();
    SoundBank::precompute();
    const std::vector<std::string> args = utf8Arguments();
    EditorOptions options;
    auto arg = [&](size_t i) -> const char* { return i < args.size() ? args[i].c_str() : ""; };
    for (size_t i = 1; i < args.size(); ++i) {
        const char* a = args[i].c_str();
        if (std::strcmp(a, "--frames") == 0) options.maxFrames = std::atoi(arg(++i));
        else if (std::strcmp(a, "--screenshot") == 0) options.screenshotPath = arg(++i);
        else if (std::strcmp(a, "--scene") == 0) options.openScene = arg(++i);
        else if (std::strcmp(a, "--new") == 0) options.newScene = arg(++i);
        else if (std::strcmp(a, "--script") == 0) options.script = arg(++i);
        else if (std::strcmp(a, "--project") == 0) options.project = arg(++i);
        else if (std::strcmp(a, "--workspace") == 0) options.workspace = arg(++i);
        else if (std::strcmp(a, "--time") == 0) options.hours = (float)std::atof(arg(++i));
        else if (std::strcmp(a, "--novsync") == 0) options.vsync = false;
        else if (std::strcmp(a, "--hidden") == 0) options.hidden = true;
        else if (std::strcmp(a, "--lang") == 0) options.language = arg(++i);
        else if (std::strcmp(a, "--theme") == 0) options.theme = arg(++i);
        else if (std::strcmp(a, "--new-thumbnails") == 0) options.rebuildThumbnails = true;
        else if (std::strcmp(a, "--cam") == 0) {
            Camera c;
            c.position = {(float)std::atof(arg(i + 1)), (float)std::atof(arg(i + 2)), (float)std::atof(arg(i + 3))};
            c.yaw = radians((float)std::atof(arg(i + 4)));
            c.pitch = radians((float)std::atof(arg(i + 5)));
            options.camera = c;
            i += 5;
        } else logInfo("Unknown argument {}", a);
    }
    Editor editor;
    return editor.run(options);
}
