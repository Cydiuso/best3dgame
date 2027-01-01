// best3dgame – first person through a grassland with trees and a pond, alone or in multiplayer.
// Win32 or Linux (SDL3) + Vulkan 1.3 (dynamic rendering, synchronization2).
//
// Main menu: "Lokal spielen", "Spiel hosten ..." (choose or create a world) or enter server address + name and
// "Verbinden".
// The dedicated server is a separate program: best3dgame_server (see src/server/main.cpp).
//
// Controls: WASD = walk, mouse = look around, Shift = sprint, Space = jump,
//           C = character (equipment and bag), Tab = player list (online), Esc = pause menu.
//           Top left: FPS and connection.
//
// Options:
// A finished game (exported by the editor, logic/FinishedGame.h) is this program under the name of the game: it takes the
// same options, except those that lead to another project or to pages and tools of the engine.
//
//   --connect HOST[:PORT] connect directly to a server
//   --host                host a game directly (friends connect to this address, port 8172)
//                         "hosted"); in the menu: single player or "Spiel hosten ..."
//   --project NAME        play this project: its title and its menu (a folder with a project.txt works too); see below
//   --alone               ... or only its landscape or map without its rules, locally and without save state: with --seed,
//                         --setting and --cam every spot of every world can be shown again (F3 copies that command)
//   --seed N              seed in case the world is created anew (default 1337), also of the landscape of --alone
//   --name NAME           player name
//   --race NAME           race of the project (its name or its number from 1) for new characters
//   --faction N           the side wished for in a project with factions: 1 = its first (otherwise the smallest side)
//   --key HEX32           player key (save state on the server) instead of the saved one
//
// Developer options:
//   --frames N            render N frames and exit, errors on stderr (starts locally without --menu)
//   --menu                show menus in test mode (main menu or pause menu)
//   --page PAGE           open this page in the main menu: singleplayer, new-world, multiplayer, character, options
//                         (options-display/-sound/-controls); pause, pause-options or debug play locally with the
//                         pause menu (its options, the debug panel) open
//   --host-menu           start with the world selection for hosting
//   --fps                 a finished game shows frames per second and times in a match, as the engine always does
//   --bot                 the figure walks in a circle by itself and swaps equipment (network tests)
//   --character           start with the character view open
//   --viewer [MODEL]      model viewer: figure, sprout, banner, enemy, crystal; with --project also the name of one
//                         of its races, figures or plants
//   --anim NAME           animation in the model viewer: idle, walk, run, jump, strike, hit, die
//   --studio              model viewer in front of a white background without control panels (only the model)
//   --zoom F              model viewer: distance (factor, < 1 closer; the anime figure then shows the face);
//                         --view YAW PITCH gives the view angle there (0 0 = from the front)
//   --chop                keep striking with the axe (tests of felling trees)
//   --lights N            N test torches (floating flames) in a 7 m grid around the start point (measure point lights)
//   --attack              turn to the nearest opponent and keep attacking it (combat tests)
//   --collision           debug: show collision shapes (trunks, lying trunks, building pieces, figures)
//   --no-ambience         without ambience (fog banks, falling leaves, birds, insects) – for comparing performance
//   --water-view N        debug: water shows 0 normal, 1 only Fresnel, 2 normals, 3 only reflection,
//                         4 SSR confidence (green SSR, red probe/sky)
//   --no-grass            without grass (check ground textures)
//   --stop-npcs           turn on the debug switch "stop NPCs" at the start (computer players on foot stand still)
//   --run-npcs            turn the switch off at the start (the default; like F9)
//   --walk                walk stubbornly straight ahead (collision tests)
//   --random N            the rules of the own server draw the same random numbers in every run (tests)
//   --net-trouble DELAY_MS JITTER_MS LOSS_PERCENT   what this program sends arrives late or not at all; in a game of
//                         its own that is both directions (the server has the same option)
//   --project NAME        new worlds get this project (game mode, runes, templates; from the editor) instead of
//                         the example "Verteidigung"
//   --setting NAME=NUMBER new worlds have this number for the setting NAME of their project (e.g. --setting
//                         Runden=5; without: the standard of the project). NAME may also be a field of a template of
//                         the project: --setting "Tal.lakes=3"
//   --match             create new worlds (--world, --host) as matches of a project; --ready taps the first action
//                         of the character once (the example "Verteidigung": the vote "Bereit" – alone the attack
//                         begins immediately), --debug-match N sends the debug command N once (1 as if the time of
//                         the phase were up, 2 defeat all enemies, 3 restart the match); --gather picks up all
//                         gathering spots within reach, --craft N crafts recipe N as soon as possible; --place NAME
//                         places a structure of the template NAME (one players place: a wall, a bed) in front of the
//                         figure as soon as the bag pays for it, --tear-down tears down the one the figure looks at;
//                         --debug-match 4 gives resources, 7 halves the own health; --server "A; B" sends these lines
//                         to the console of the own hosted server (every command of the server API, e.g.
//                         "spawn 10 0 40"); --rest lies down as soon as a structure one can rest in
//                         (a bed) is within reach
//   --chat TEXT           send this chat line after connecting (e.g. "/ki spawn einen Gegner vor mir")
//   --fly                 start flying (like F4; with --walk fly in the view direction, --view sets the pitch)
//   --equip ID,ID,...     equip or unequip these items (IDs from src/rules/Equipment.cpp; 28 = torch)
//   --aa 1|2|4            antialiasing (MSAA) for this start, 1 = off
//   --shadows 0|1|2|3|4   shadows for this start: off, ray tracing, shadow maps, shadow maps low (a ground in depth: off,
//                         very high, medium, low, high)
//   --reflections 0|1|2   water reflection for this start: off, simple (probe only), high (SSR + probe)
//   --cloud-quality 0|1|2 detail level of the clouds for this start: low, medium, high
//   --shafts 0|1|2        light shafts for this start: off, simple (screen space), high (+ volumetric)
//   --mobile 0|1          lean path for phone GPUs off/on (otherwise by GPU; on the PC for testing: then also picks
//                         its levels, 32-bit scene and coarse shading)
//   --hdr32 0|1           compute the scene in 64 or 32 bits per pixel (otherwise by GPU: 32 on phone GPUs)
//   --vrs 0|1             shading per 2x2 pixels off/on (otherwise by GPU: on with phone GPUs that support it)
//   --prepass 0|1         depth prepass for the leaves off/on (for measuring; otherwise on)
//   --shading 0|1|2       shader detail for this start: simple (weak GPUs, phone), full, rich (only a ground in depth)
//   --quality 0..3        all graphics levels at once for this start: low, medium, high, very high (the flags of single
//                         ones change it afterwards)
//   --plants 0..3         how densely things grow on a ground in depth for this start: few, normal, dense, lush
//   --skip A,B,...        do not draw these object kinds, to measure their share of the GPU time: sky, trees,
//                         far, props, figures, grass, terrain, water, particles, hud (output "GPU per section")
//   --fullscreen          test run in borderless fullscreen instead of a 1280x720 window (performance at screen res.)
//   --render-scale P      render resolution for this start: scene at P % of the window size (40..100, 0 = automatic)
//   --bloom 0|1           bloom (bright things glow over) off/on for this start
//   --ssao 0|1            ambient occlusion off/on for this start
//   --grading 0|1         color grading (LUT) off/on for this start
//   --post-view 0|1|2     image normal, only ambient occlusion, only bloom (also debug panel "Bild")
//   --motion-vectors 0|1|2  motion vectors for an upscaler: off, made, shown in place of the picture (128 = stands, 4 steps
//                         of red to the right and of green down per pixel moved since the picture before)
//   --jitter X Y          with motion vectors: the scene moved by this share of a pixel (-0.5..0.5)
//   --grading-export FOLDER  save the built-in color tables (grading.bmp, grading-golden-hour.bmp, grading-night.bmp)
//                         as strips (edit them, put them into textures/ next to the program)
//   --time HOURS          start at this time of day (e.g. 22.5 = 22:30; day 6 am - 8 pm = 15 min, night 5 min)
//   --moon PHASE          moon phase 0..1 (0 new moon, 0.25 waxing half moon, 0.5 full moon)
//   --clouds B            cloud cover 0..1 fixed (0 clear, 1 overcast), -1 = weather changes by itself
//   --cirrus M            cirrus 0..1 fixed (0 none), -1 = change by themselves
//   --wind S              wind strength 0..1 fixed (0 calm, 0.3 breeze, 1 storm), -1 = changes with the weather
//   --novsync             do not tie the frame rate to the monitor (measure performance)
//   --test-size W H       request a window size for frame-limited tests (default 1280 720)
//   --hidden              test runs: no window on the screen (rendering and --screenshot work as usual)
//   --sound               output sound in test mode too (test runs are otherwise silent)
//   --cam X Y Z YAW PITCH picture from this camera instead of from the figure (world coordinates in m, angles in
//   degrees)
//   --cam-fov DEG         vertical field of view of --cam in degrees (e.g. 24 for a portrait)
//   --cam-turn DEG        the --cam camera rotates this many degrees per second (check afterimages during movement)
//   --audio-out FILE      record the sound as WAV instead of outputting it (test mode, checks the mix without speakers)
//   --screenshot FILE     save the last frame as BMP (together with --frames); then computes with fixed 1/60 s per
//                         frame, so the same commands give the same images
//   --screenshot-from N   with --screenshot: save every frame from frame N on, FILE with the number of the frame
//                         before its extension (shot.bmp -> shot_0300.bmp): a motion as a sequence of stills
//   --screenshot-every N  with --screenshot-from: only every Nth of them (one run through several views)
//   --pos X Z [Y]         start position in meters (online: a request to the server); Y: drop from this height
//                         (a floor of a map above the ground; local only)
//   --view YAW PITCH      view direction at the start in degrees

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "core/System.h"
#include "game/Game.h"
#include "logic/FinishedGame.h"
#include "logic/Project.h"
#include "net/Socket.h"
#include "world/WorldSettings.h"

#ifdef __ANDROID__
// Android: SDLActivity (Java) calls SDL_main – SDL_main.h renames main to it. Arguments come from the intent
// (android/java/.../B3dActivity.java)
#include <SDL3/SDL_main.h>
#include "platform/AndroidApp.h"
#endif

namespace {

// args[0] is the program name, the options follow (described above)
int runGame(const std::vector<std::string>& args) {
#ifndef __ANDROID__ // (there the program is a library inside the app: no folder of a finished game)
    // First of all: the rest asks for folders. (A test run tells the problem in the log, everybody else in a window)
    setHeadless(std::ranges::find(args, "--frames") != args.end());
    if (std::string problem; !startFinishedGame(problem)) fatalMessage(problem);
#endif
    usePreciseWaiting(); // (the limit of the frame rate and the server of an own game wait by the millisecond)
    GameOptions options;
    float cameraFov = 0;
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    for (int i = 1; i < argc; ++i) {
        const char* a = args[i].c_str();
        if (strcmp(a, "--frames") == 0) {
            options.maxFrames = atoi(arg(++i));
            setHeadless(true);
        } else if (strcmp(a, "--test-size") == 0) {
            options.testWidth = std::clamp(atoi(arg(++i)), 320, 8192);
            options.testHeight = std::clamp(atoi(arg(++i)), 240, 8192);
        } else if (strcmp(a, "--screenshot") == 0) {
            options.screenshotPath = arg(++i);
        } else if (strcmp(a, "--screenshot-from") == 0) {
            options.screenshotFrom = atoi(arg(++i));
        } else if (strcmp(a, "--screenshot-every") == 0) {
            options.screenshotEvery = atoi(arg(++i));
        } else if (strcmp(a, "--fps") == 0) {
            options.performance = true;
        } else if (strcmp(a, "--bot") == 0) {
            options.bot = true;
        } else if (strcmp(a, "--viewer") == 0) {
            // optional model after it (not another switch)
            options.viewer = i + 1 < argc && arg(i + 1)[0] != '-' ? std::string(arg(++i)) : std::string();
        } else if (strcmp(a, "--zoom") == 0) {
            options.zoom = (float)atof(arg(++i));
        } else if (strcmp(a, "--studio") == 0) {
            options.studio = true;
        } else if (strcmp(a, "--anim") == 0) {
            options.animation = arg(++i);
        } else if (strcmp(a, "--character") == 0) {
            options.character = true;
        } else if (strcmp(a, "--chop") == 0) {
            options.autoChop = true;
        } else if (strcmp(a, "--lights") == 0) {
            options.testLights = std::max(0, atoi(arg(++i)));
        } else if (strcmp(a, "--equip") == 0) {
            for (const char* p = arg(++i); *p;) {
                options.equip.push_back(atoi(p));
                while (*p && *p != ',') ++p;
                if (*p == ',') ++p;
            }
        } else if (strcmp(a, "--menu") == 0) {
            options.showMenu = true;
        } else if (strcmp(a, "--ui") == 0) {
            options.uiScript = arg(++i);
        } else if (strcmp(a, "--page") == 0) {
            options.menuPage = arg(++i);
        } else if (strcmp(a, "--lang") == 0) {
            options.language = arg(++i);
        } else if (strcmp(a, "--pos") == 0) {
            options.hasSpawn = true;
            options.spawnX = (float)atof(arg(++i));
            options.spawnZ = (float)atof(arg(++i));
            if (const char* next = arg(i + 1); isdigit((unsigned char)next[0]) || (next[0] == '-' && isdigit((unsigned char)next[1])))
                options.spawnY = (float)atof(arg(++i)); // (an optional third number: a height)
        } else if (strcmp(a, "--view") == 0) {
            options.yawDegrees = (float)atof(arg(++i));
            options.pitchDegrees = (float)atof(arg(++i));
        } else if (strcmp(a, "--cam-fov") == 0) {
            cameraFov = (float)atof(arg(++i));
        } else if (strcmp(a, "--cam-turn") == 0) {
            options.cameraTurn = radians((float)atof(arg(++i)));
        } else if (strcmp(a, "--cam") == 0) {
            Camera cam;
            cam.position = {(float)atof(arg(++i)), (float)atof(arg(++i)), (float)atof(arg(++i))};
            cam.yaw = radians((float)atof(arg(++i)));
            cam.pitch = radians((float)atof(arg(++i)));
            options.freeCamera = cam;
        } else if (strcmp(a, "--host") == 0) {
            options.host = true;
        } else if (strcmp(a, "--world") == 0) {
            options.hostWorld = arg(++i);
        } else if (strcmp(a, "--scene") == 0) {
            options.sceneName = arg(++i);
        } else if (strcmp(a, "--random") == 0) {
            options.random = strtoull(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--net-trouble") == 0) {
            NetTrouble trouble;
            trouble.delayMs = std::clamp(atoi(arg(++i)), 0, 5000);
            trouble.jitterMs = std::clamp(atoi(arg(++i)), 0, 5000);
            trouble.loss = std::clamp((float)atof(arg(++i)) / 100.0f, 0.0f, 0.95f);
            setNetTrouble(trouble);
        } else if (strcmp(a, "--seed") == 0) {
            options.seed = (uint32_t)strtoul(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--host-menu") == 0) {
            options.hostMenu = true;
        } else if (strcmp(a, "--attack") == 0) {
            options.autoAttack = true;
        } else if (strcmp(a, "--stop-npcs") == 0) {
            options.npcs = 1;
        } else if (strcmp(a, "--run-npcs") == 0) {
            options.npcs = 0;
        } else if (strcmp(a, "--water-view") == 0) {
            options.waterView = atoi(arg(++i));
        } else if (strcmp(a, "--collision") == 0) {
            options.collision = true;
        } else if (strcmp(a, "--no-ambience") == 0) {
            options.ambience = false;
        } else if (strcmp(a, "--no-grass") == 0) {
            options.grass = false;
        } else if (strcmp(a, "--walk") == 0) {
            options.walk = true;
        } else if (strcmp(a, "--project") == 0) {
            options.project = projectFromArgument(arg(++i));
        } else if (strcmp(a, "--try-scene") == 0 && i + 1 < argc) {
            options.tryScene = arg(++i);
        } else if (strcmp(a, "--alone") == 0) {
            options.alone = true;
        } else if (strcmp(a, "--title-page") == 0 && i + 1 < argc) {
            options.titlePage = std::clamp(atoi(arg(++i)), 0, 99);
        } else if (strcmp(a, "--continue") == 0 && i + 1 < argc) {
            options.continueWorld = arg(++i);
        } else if (strcmp(a, "--setting") == 0 && i + 1 < argc) { // --setting NAME=NUMBER
            const std::string text = arg(++i);
            const size_t equals = text.rfind('=');
            if (equals != std::string::npos && equals > 0)
                options.settings.push_back({text.substr(0, equals), atof(text.c_str() + equals + 1)});
        } else if (strcmp(a, "--match") == 0 || strcmp(a, "--defense") == 0) { // (--defense: its older name)
            options.match = true;
        } else if (strcmp(a, "--ready") == 0) {
            options.ready = true;
        } else if (strcmp(a, "--chat") == 0 && i + 1 < argc) {
            options.chat = arg(++i);
        } else if (strcmp(a, "--rest") == 0) {
            options.rest = true;
        } else if (strcmp(a, "--gather") == 0) {
            options.gather = true;
        } else if (strcmp(a, "--place") == 0 && i + 1 < argc) {
            options.place = arg(++i);
        } else if (strcmp(a, "--tear-down") == 0) {
            options.tearDown = true;
        } else if (strcmp(a, "--craft") == 0 && i + 1 < argc) {
            options.craft = atoi(arg(++i));
        } else if ((strcmp(a, "--debug-match") == 0 || strcmp(a, "--debug-defense") == 0) && i + 1 < argc) {
            for (std::string_view list = arg(++i); !list.empty();) { // "5,1,6"
                const size_t comma = list.find(',');
                options.debugMatch.push_back(atoi(std::string(list.substr(0, comma)).c_str()));
                list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
            }
        } else if (strcmp(a, "--server") == 0 && i + 1 < argc) {
            for (std::string_view list = arg(++i); !list.empty();) { // "spawn 10 0 40; time 22"
                const size_t semi = list.find(';');
                std::string line(list.substr(0, semi));
                if (const size_t first = line.find_first_not_of(' '); first != std::string::npos)
                    options.serverLines.push_back(line.substr(first));
                list = semi == std::string_view::npos ? std::string_view() : list.substr(semi + 1);
            }
        } else if (strcmp(a, "--fly") == 0) {
            options.fly = true;
        } else if (strcmp(a, "--faction") == 0) {
            const int side = atoi(arg(++i)); // 1 = the first faction of the project
            if (side >= 1 && side <= kMaxFactions) options.faction = (Faction)(side - 1);
            else logInfo("Unknown faction \"{}\" - allowed: 1 to {} (the factions of the project in their order)", arg(i), kMaxFactions);
        } else if (strcmp(a, "--race") == 0) {
            options.race = arg(++i);
        } else if (strcmp(a, "--hold") == 0 && i + 1 < argc) { // hold keys or gamepad buttons for the whole run (tests)
            // Names as in core/InputCode.h, separated by commas: --hold w,shift  --hold pad-ls-up,pad-a
            const std::string_view list = arg(++i);
            for (size_t pos = 0; pos <= list.size();) {
                const size_t end = std::min(list.find(',', pos), list.size());
                if (const InputCode code = inputCodeFromKey(list.substr(pos, end - pos))) options.hold.push_back(code);
                else logInfo("Unknown key \"{}\" for --hold", list.substr(pos, end - pos));
                pos = end + 1;
            }
        } else if (strcmp(a, "--act") == 0 && i + 1 < argc) { // press action N of the character once per second (tests)
            options.act = atoi(arg(++i));
        } else if (strcmp(a, "--figure") == 0) { // figure choice: choose right away (tests) - a figure of the project
            options.figure = arg(++i);           // by its name or its look (person, sprout, car, kart ...)
        } else if (strcmp(a, "--connect") == 0) {
            options.connectAddress = arg(++i);
        } else if (strcmp(a, "+connect_lobby") == 0) {
            options.joinLobby = strtoull(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--online") == 0) {
            options.onlinePlugin = arg(++i);
            options.onlineApp = arg(++i);
        } else if (strcmp(a, "--name") == 0) {
            options.playerName = arg(++i);
        } else if (strcmp(a, "--sound") == 0) {
            options.sound = true;
        } else if (strcmp(a, "--audio-out") == 0) {
            options.audioOut = arg(++i);
        } else if (strcmp(a, "--max-fps") == 0) { // the frame limit of the options, which test runs leave out otherwise
            options.maxFps = atoi(arg(++i));
        } else if (strcmp(a, "--novsync") == 0) {
            options.vsync = false;
        } else if (strcmp(a, "--hidden") == 0) {
            options.hidden = true;
        } else if (strcmp(a, "--realtime") == 0) {
            options.realTime = true;
        } else if (strcmp(a, "--shadows") == 0) {
            options.shadows = atoi(arg(++i));
        } else if (strcmp(a, "--time") == 0) {
            options.timeHours = (float)atof(arg(++i));
        } else if (strcmp(a, "--moon") == 0) {
            options.moonPhase = (float)atof(arg(++i));
        } else if (strcmp(a, "--wind") == 0) {
            options.wind = (float)atof(arg(++i));
        } else if (strcmp(a, "--rain") == 0) {
            options.rain = (float)atof(arg(++i));
        } else if (strcmp(a, "--mist") == 0) {
            options.mist = (float)atof(arg(++i));
        } else if (strcmp(a, "--cirrus") == 0) {
            options.cirrus = (float)atof(arg(++i));
        } else if (strcmp(a, "--clouds") == 0) {
            options.clouds = (float)atof(arg(++i));
        } else if (strcmp(a, "--shafts") == 0) {
            options.shafts = atoi(arg(++i));
        } else if (strcmp(a, "--mobile") == 0) {
            options.mobilePath = atoi(arg(++i));
        } else if (strcmp(a, "--hdr32") == 0) {
            options.compactHdr = atoi(arg(++i));
        } else if (strcmp(a, "--vrs") == 0) {
            options.coarse = atoi(arg(++i));
        } else if (strcmp(a, "--prepass") == 0) {
            options.prepass = atoi(arg(++i));
        } else if (strcmp(a, "--shading") == 0) {
            options.shading = atoi(arg(++i));
        } else if (strcmp(a, "--quality") == 0) {
            options.quality = atoi(arg(++i));
        } else if (strcmp(a, "--plants") == 0) {
            options.plants = atoi(arg(++i));
        } else if (strcmp(a, "--fullscreen") == 0) {
            options.fullscreen = true;
        } else if (strcmp(a, "--windowed") == 0) {
            options.windowed = true;
        } else if (strcmp(a, "--skip") == 0) {
            options.drawSkip = arg(++i);
        } else if (strcmp(a, "--render-scale") == 0) {
            options.renderScale = atoi(arg(++i));
        } else if (strcmp(a, "--bloom") == 0) {
            options.bloom = atoi(arg(++i));
        } else if (strcmp(a, "--ssao") == 0) {
            options.ssao = atoi(arg(++i));
        } else if (strcmp(a, "--grading") == 0) {
            options.grading = atoi(arg(++i));
        } else if (strcmp(a, "--post-view") == 0) {
            options.postView = atoi(arg(++i));
        } else if (strcmp(a, "--motion-vectors") == 0) {
            options.motionVectors = atoi(arg(++i));
        } else if (strcmp(a, "--jitter") == 0) {
            options.jitterX = (float)atof(arg(++i));
            options.jitterY = (float)atof(arg(++i));
        } else if (strcmp(a, "--grading-export") == 0) {
            options.gradingExport = arg(++i);
        } else if (strcmp(a, "--cloud-quality") == 0) {
            options.cloudQuality = atoi(arg(++i));
        } else if (strcmp(a, "--reflections") == 0) {
            options.reflections = atoi(arg(++i));
        } else if (strcmp(a, "--aa") == 0) {
            options.msaa = atoi(arg(++i));
        } else if (strcmp(a, "--key") == 0) {
            options.playerKey = arg(++i);
        }
    }

    if (const FinishedGame* game = finishedGame()) { // it plays its project and has no pages and tools of the engine
        options.project = game->project;
        options.sceneName.clear();
        options.menuPage.clear();
        options.viewer.reset();
        options.hostMenu = options.showMenu = options.alone = false;
        options.match = true; // (--host and --world make a world that plays it)
    }
    if (options.freeCamera && cameraFov >= 1 && cameraFov <= 150)
        options.freeCamera->fovYDegrees = cameraFov;
    Game game;
    return game.run(options);
}

} // namespace

#ifdef __ANDROID__
int main(int argc, char* argv[]) {
    prepareAndroidApp(); // folders and game files in the app storage
    return runGame(std::vector<std::string>(argv, argv + argc));
}
#else
int main() { return runGame(utf8Arguments()); }
#endif
