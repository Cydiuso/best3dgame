#pragma once

#include <atomic>
#include <chrono>

#include <filesystem>
#include <future>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "logic/FinishedGame.h"
#include "logic/Project.h"
#include "models/Materials.h"
#include "world/DayCycle.h"
#include "ui/CharacterScreen.h"
#include "rules/Combat.h"
#include "effects/BulletHoles.h"
#include "effects/CombatEffects.h"
#include "rules/Faction.h"
#include "world/Felling.h"
#include "world/LogPhysics.h"
#include "game/CameraGraph.h"
#include "game/FlatView.h"
#include "game/ScreenGraph.h"
#include "rules/CharacterGraph.h"
#include "scene/LiveObjects.h"
#include "game/MatchView.h"
#include "rules/Resources.h"
#include "rules/SideScroller.h"
#include "game/FpsCounter.h"
#include "game/GameAudio.h"
#include "rules/NpcAi.h"
#include "effects/GrassTrail.h"
#include "game/Player.h"
#include "game/Bindings.h"
#include "game/TouchControls.h"
#include "game/PlayerInventory.h"
#include "game/RemotePlayers.h"
#include "effects/TreeEffects.h"
#include "effects/Ambience.h"
#include "effects/TorchFire.h"
#include "effects/VehicleEffects.h"
#include "world/Wind.h"
#include "game/GrassField.h"
#include "platform/Online.h"
#include "platform/Clock.h"
#include "scene/Scene.h"
#include "game/Launcher.h"
#include "game/ModelViewer.h"
#include "game/ScreenFiles.h"
#include "ui/Ui.h"
#include "world/World.h"
#include "math/Random.h"
#include "net/Discovery.h"
#include "net/NetClient.h"
#include "net/Socket.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/Renderer.h"
#include "server/HostedServer.h"

struct GameOptions {
    int         maxFrames = 0;    // > 0: exit after this many frames (test mode)
    int         testWidth = 1280, testHeight = 720; // initial window size in frame-limited tests
    std::string screenshotPath;   // save the image of the last frame (only with maxFrames)
    int         screenshotFrom = 0; // > 0: every frame from this one on (screenshotPath with the number of the frame)
    int         screenshotEvery = 1; // ... or only every so manyth
    bool        hasSpawn = false; // --pos given
    float       spawnX = 0, spawnZ = 0;
    float       spawnY = -1e9f;   // --pos X Z Y: the feet start no lower (a floor of a map; they fall from there)
    float       yawDegrees = 0, pitchDegrees = 0; // view direction at the start
    std::string connectAddress;   // --connect: connect directly to this server
    uint64_t    joinLobby = 0;    // +connect_lobby NUMBER: a friend's match to join from the title (Steam starts a game so)
    std::string onlinePlugin, onlineApp; // --online PLUGIN NUMBER: in place of what the project names; test runs use none without it
    bool        host = false;     // --host: host a game directly
    std::string hostWorld;        // --world: host this world (name or path), empty = "hosted"
    bool        alone = false;    // --alone: the landscape or map of --project without its rules and its title, locally
    std::string tryScene;         // --try-scene: with --match, the rules begin with this scene of the project
    std::string sceneName;        // --scene: play a scene from the editor (userDataDir()/scenes/NAME), locally
    std::optional<uint32_t> seed; // --seed: seed in case the world is created anew
    bool        hostMenu = false; // --host-menu: show the world selection in test mode
    std::string playerName;       // --name
    std::string playerKey;        // --key: player key instead of the saved one (tests with several clients)
    bool        showMenu = false; // --menu: stay in the main menu in test mode
    std::string uiScript;         // --ui: operate the menu by script (test runs, see runUiScript)
    std::string menuPage;         // --page: open this main menu page (mehrspieler, charakter, optionen) or
                                  // play locally with the pause menu open (pause, pause-optionen)
    bool        performance = false; // --fps: a finished game shows its frame times in a match
    bool        bot = false;      // --bot: the figure walks by itself and swaps equipment (network tests)
    bool        character = false; // --character: start with the character view open
    std::vector<int> equip;        // --equip: equip these items (IDs) locally right away
    int         msaa = 0;          // --aa 1|2|4: antialiasing instead of the saved one (0 = saved)
    int         shadows = -1;      // --shadows 0|1|2|3: off/ray tracing/shadow maps/shadow maps low instead of saved
    int         reflections = -1;  // --reflections 0|1|2: water reflection off/simple/high instead of the saved one
    int         cloudQuality = -1; // --cloud-quality 0|1|2: clouds low/medium/high instead of the saved one
    int         shafts = -1;       // --shafts 0|1|2: light shafts off/simple/high instead of the saved one
    bool        fullscreen = false; // --fullscreen: test run in borderless fullscreen (performance at screen resolution)
    // --windowed: open in a window whatever display mode the settings name (the editor's play mode "In a window" and
    // its two players); the setting itself stays as it is
    bool        windowed = false;
    std::string drawSkip;          // --skip sky,trees,...: do not draw these object kinds (measure the GPU share, Renderer)
    int         mobilePath = -1;   // --mobile 0|1: lean phone path off/on instead of by GPU (test on the PC)
    int         compactHdr = -1;   // --hdr32 0|1: scene in 64/32 bits per pixel instead of by GPU (phone GPU: 32)
    int         coarse = -1;       // --vrs 0|1: shading per 2x2 pixels off/on instead of by GPU (phone GPU: on)
    int         prepass = -1;      // --prepass 0|1: depth prepass for the leaves off/on (measuring; otherwise on)
    int         shading = -1;      // --shading 0|1|2: shader detail simple/full/rich instead of the saved one
    int         quality = -1;      // --quality 0..3: all graphics levels at once (low, medium, high, very high)
    int         plants = -1;       // --plants 0..3: how densely things grow on a ground in depth
    int         renderScale = -1;  // --render-scale PERCENT: render resolution 40..100, 0 = automatic (-1 = saved)
    int         bloom = -1;        // --bloom 0|1: bloom off/on instead of the saved setting
    int         ssao = -1;         // --ssao 0|1: ambient occlusion off/on instead of the saved one
    int         grading = -1;      // --grading 0|1: color grading off/on instead of the saved one
    int         motionVectors = 0; // --motion-vectors 0|1|2: off / made / shown (Renderer::setMotionVectors)
    float       jitterX = 0, jitterY = 0; // --jitter: share of a pixel
    int         postView = 0;      // --post-view 0|1|2: image normal / only ambient occlusion / only bloom
    std::string gradingExport;     // --grading-export FOLDER: save the color tables per mood as strips
    int         maxFps = 0;        // --max-fps: the limit of pictures per second also in a test run (0: none there)
    bool        vsync = true;      // --novsync: do not limit the frame rate (measure performance)
    bool        hidden = false;    // --hidden: test run without a window on the screen
    bool        realTime = false;  // --realtime: real time per frame even with --screenshot instead of fixed 1/60 s (online
                                   // the server computes in real time: only check movement there this way)
    bool        autoChop = false;  // --chop: keep striking with the axe (tests)
    bool        autoAttack = false; // --attack: keep attacking opponents within reach (tests)
    int         testLights = 0;     // --lights N: N test torches on poles around the figure (measure performance)
    int         npcs = -1;          // --stop-npcs (1) / --run-npcs (0): set the debug switch "stop NPCs" like this at the start;
                                    // -1 = as it is (default: stopped)
    bool        collision = false;  // --collision: show collision shapes (debug panel "Kollision zeigen")
    bool        ambience = true;    // --no-ambience: ambience off (debug panel "Ambiente")
    int         waterView = 0;      // --water-view 0..3: water normal / Fresnel / normals / only reflection
    bool        grass = true;       // --no-grass: no grass (check ground textures)
    bool        walk = false;       // --walk: walk stubbornly straight ahead (collision tests)
    bool        fly = false;        // --fly: start flying (F4)
    bool        match = false;      // --match: new worlds are matches of a project (not a flat ground without rules)
    std::string project;            // --project NAME: new worlds with this project (logic/Project.h) instead of the example;
                                    // without a world: its title, or (a test run, --alone) its landscape or map
    int         titlePage = 0;      // --title-page N: the title of the project opens on this page of its menu
    std::string continueWorld;      // --continue NAME: continue this saved world of the project, as its title would
    bool        title = false;      // inside the editor: start as a player does, at the title of the project
    std::vector<MatchSetting> settings; // --setting NAME=NUMBER: what new worlds have for a setting of their project
    bool        ready = false;      // --ready: tap the first action of the character once (a vote "ready")
    bool        rest = false;       // --rest: lie down as soon as a structure one can rest in is within reach (tests)
    std::optional<uint64_t> random;       // --random N: the own server draws the same random numbers in every run
    std::vector<std::string> serverLines; // --server "A; B": console lines (server API) to the own hosted server
    std::vector<int> debugMatch;  // --debug-match N[,N...]: these debug commands one after the other to the server
    bool        gather = false;     // --gather: pick up all gathering spots within reach (tests)
    std::string chat;               // --chat TEXT: send this chat line after connecting (tests, e.g. "/ki ...")
    std::string language;           // --lang CODE: language of the interface (en, de, ...) instead of the saved one;
                                    // test runs are English without it (core/Text.h)
    int         craft = -1;         // --craft N: craft recipe N as soon as possible (tests)
    std::string place;              // --place NAME: place a structure of this template in front of the figure once (tests)
    bool        tearDown = false;   // --tear-down: tear down the structure the figure looks at once (tests)
    std::string race;              // --race: race for new characters instead of the saved wish (name or number from 1)
    std::vector<InputCode> hold;  // --hold KEYS: these keys and gamepad buttons are held for the whole run (tests of the bindings)
    int         act = -1;          // --act N: press action N of the own character once per second (tests of runes)
    std::string figure;            // --figure: figure choice, choose right away this figure of the project (its name or look)
    std::optional<Faction> faction; // --faction N: the side wished for (1st, 2nd ... faction of the project)
    bool        sound = false;      // --sound: output sound in test mode too (otherwise silent)
    std::string audioOut;           // --audio-out: do not output sound but record it as a WAV file (tests)
    std::optional<Camera> freeCamera; // --cam: in the game draw from here instead of from the figure's view (tests)
    float       cameraTurn = 0;    // --cam-turn: the free camera rotates this fast (radians per s)
    float       timeHours = -1;    // --time: start locally at this time of day (hours, e.g. 22.5)
    float       moonPhase = -1;    // --moon: moon phase 0..1 (0 new moon, 0.5 full moon)
    float       clouds = -2;       // --clouds: cloud cover 0..1 fixed, -1 = weather changes; -2 = not given
    float       cirrus = -2;       // --cirrus: cirrus 0..1 fixed, -1 = change by themselves; -2 = not given
    float       wind = -2;         // --wind: wind strength 0..1 fixed, -1 = changes with the weather; -2 = not given
    float       rain = -2;         // --rain: rain 0..1 fixed, -1 = with the weather; -2 = not given
    float       mist = -2;         // --mist: mist 0..1 fixed, -1 = none; -2 = not given
    std::optional<std::string> viewer; // --viewer [MODEL]: start with the model viewer (empty = as last time)
    std::string animation;          // --anim: animation in the model viewer (idle, walk, run, ...)
    bool        studio = false;     // --studio: model viewer in front of a white background, without control panels
    float       zoom = 0;           // --zoom: distance in the model viewer (factor, < 1 closer); 0 = default
};

// Main loop: input -> network -> update -> render.
// Screens: main menu (play locally / host game / connect to server), world selection for hosting, connecting, game
// (with pause menu and character view).
class Game : private ScreenSettings, private ScreenParts {
public:
    // The program best3dgame: the game with a window and a renderer of its own
    Game();
    // Inside the editor ("Play in the editor"): the editor's window and renderer, the editor drives the frames
    Game(Window& window, Renderer& renderer);
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // Returns the exit code of the program
    int run(const GameOptions& options);

    // --- Inside the editor: begin, then one frame per frame of the editor, then end ---
    // Section of the window the game is shown in (pixels): the picture, the HUD and the mouse count from its corner
    struct View {
        int  x = 0, y = 0, w = 1, h = 1;
        bool shown = true; // false: the frame is not drawn (the editor shows something else there)
    };
    bool begin(const GameOptions& options); // starts what the options say (embedded: a session right away)
    // One frame: updates and fills out what the renderer shall draw (the HUD in out.overlay, from 0, 0 of the
    // section; the editor moves it there). false = the game has ended (left the session, "Quit")
    bool frame(const View& view, FrameData& out);
    int  end(); // saves, leaves the session; returns the exit code (validation errors)
    // The screen rune of the project as the editor has it now, in the running match or on its title screen
    // (ScreenGraph::reload). Nothing: neither shows a screen of the project, Errors: the old one goes on
    enum class ScreenReload { Nothing, Applied, Errors };
    ScreenReload reloadScreen(const Project& project);
    // Values of templates that are other ones in the editor now: to the server of the match, which hands them to all
    // players, and to the title screen of the project. now: all templates of the running game with these values
    void changeTemplates(std::span<const TemplateChange> changes, const std::shared_ptr<const TemplateTable>& now);
    // Whether the running game has loaded this image or model file of the project: a template can only name one of them
    bool hasFile(const std::string& name) const;
    // A line for the server this game runs itself, as with --server (test scripts)
    void serverLine(std::string line);

private:
    // Own window and renderer (the program) or those of the editor; declared first: everything below may use them
    std::unique_ptr<Window>   ownWindow_;
    std::unique_ptr<Renderer> ownRenderer_;
    Window&                   window_;
    Renderer&                 renderer_;
    const bool                embedded_ = false; // inside the editor
    View                      view_;             // embedded: the section of the window
    bool                      quit_ = false;     // embedded: "Quit" / leaving the session ends the game
    bool                      pauseMenu_ = false; // embedded: the pause menu is open (a free mouse alone does not open it)
    int  viewWidth() const { return embedded_ ? view_.w : window_.clientWidth(); }
    int  viewHeight() const { return embedded_ ? view_.h : window_.clientHeight(); }
    void quitGame(); // the program closes its window, the editor ends the game
    // State of the main loop between two frames
    Clock  loopClock_;
    int    frames_ = 0;
    double measuredTime_ = 0;   // test mode: time of the second half of the frames (after settling)
    int    measuredFrames_ = 0;
    std::vector<float> frameTimes_; // of the same frames (s)
    double longestFrame_ = 0;   // longest frame in it (stutters, e.g. while streaming)
    double measuredGpu_ = 0;    // GPU time in it (ms, timestamps), if measurable
    int    gpuFrames_ = 0;
    // The body of a frame: fills out (draw = there is a picture); false = stop (test run done)
    bool   frameUpdate(FrameData& out, bool& draw);

    enum class Screen { MainMenu, Worlds, NewWorld, Connecting, Playing, Viewer };
    // What the world selection is currently shown for: single player (local with save state) or hosting. Both use the
    // same worlds (hostedWorldsDir in Game.cpp) – so a single-player world can also be hosted.
    enum class WorldsPurpose { Singleplayer, Host };
    enum class Mode { Local, Online };
    // Page to the right of the bar in the main menu
    enum class MenuPage { None, Multiplayer, Character, Options };
    // What was triggered in the bar of the main menu
    enum class MenuCommand { None, Singleplayer, Multiplayer, Character, Options, Models, Quit };
    struct MenuArea {
        float x, y, w, h; // area for the page (pixels)
    };

    // Local game: the game generates the snapshots of its own figure like a server, so the display takes the same
    // path as online
    static constexpr uint8_t kLocalSelfId = 0;

    struct Notice {
        std::string text;
        float       until; // time_
        uint32_t    color;
    };

    // Sessions
    void loadWorld(uint32_t seed, const WorldSettings& settings = {}); // (with the species of plants_)
    // Scene from the editor (--scene): terrain (custom map or a landscape from a seed), trees, objects in it
    // match: settings of the match if the scene is the map of a world on the server (otherwise played alone)
    void loadScene(Scene scene, const WorldSettings& match = {}, const struct ContentPack* pack = nullptr);
    void uploadBuildingMesh(); // static things of the scene and the structures that are building pieces as one fixed mesh
    // The static things of the scene anew: one fixed mesh (uploadBuildingMesh), and the shapes covered with a
    // material as surfaces of their own (Renderer::uploadSurfaces)
    void buildSceneStatic();
    // The materials of the project into the renderer: its templates of the base type "material", their images by
    // name (from the content of the server, or the folder of the project). Before the map is built
    void loadMaterials(std::span<const AssetTemplate> templates, std::span<const std::string> named, const ImageSource& image);
    // The ground of the landscape of that name (models/Materials.h loadGround), before its world is loaded; without
    // arguments the standard one
    void loadGround(std::span<const AssetTemplate> templates = {}, std::string_view landscape = {}, const ImageSource& image = {});
    void loadSceneMaterials(); // a scene played alone: those of the project it belongs to (after loadScene)
    // Load the custom models of the templates from the server's content (.glb) and assign them to the enemy kinds
    // (MonsterStyle::modelIndex)
    // Model files of a match: those the templates name, then those the objects of the map name (map: may be null)
    void loadProjectModels(const struct ContentPack& pack, const Scene* map);
    // A project every player has: its map and files from the own copy (into pack.files and map), each compared with
    // what the server has. Returns what is wrong, for the player (translated); empty = all there and the same
    static std::string takeInstalledContent(struct ContentPack& pack, std::optional<Scene>& map,
                                           std::shared_ptr<const struct Project>& own); // (own: that copy)
    void loadSceneModels();        // scene alone (--scene with --project): its model files from the project's folder
    PlayerRigs playerRigs_;
    std::map<std::string, int> modelNumbers_; // the loaded model files of the match and their ModelId
    void giveModelNumbers();
    // The templates of the running match as they are now: they came with its content, values may change (onTemplates)
    std::vector<AssetTemplate>           matchTemplates_;
    std::shared_ptr<const TemplateTable> matchTable_, titleTable_; // ... as the runes read them; of the title: null until one changes
    uint32_t                             templatesKnown_ = 0;       // TemplatesMsg::revision
    void takeCatalogs(const Scene* map);
    void onTemplates(const TemplatesMsg& msg);
    size_t projectModelCount_ = 0; // this many project models are currently uploaded
    std::vector<ModelSpec> projectModelFiles_; // ... their files, in the order of their numbers (ModelId)
    void finishWorldLoad(Clock& loadClock, const char* label); // shared rest: upload, grass, effects
    // Play locally: with worldDir in this saved world (creates it with seedIfNew/settings if new; loads and saves
    // felled plants, clock and the own figure), without it in a world without save state (test runs: the landscape or map of
    // the project of --project from the seed, or --scene)
    void startLocal(const std::filesystem::path* worldDir = nullptr, uint32_t seedIfNew = 0,
                    const WorldSettings& settings = {});
    void saveLocal(); // write the save state of the local world (nothing without save state)
    void applyClockOptions(WorldClock& clock) const; // --time, --moon, --clouds, --cirrus, --wind
    void startOnline(const std::string& address);
    void connectNow(const std::string& address); // (startOnline, or once its loading picture was shown)
    // The engine's menu has nothing a world is drawn with (launcherShown): it is made while the loading picture stands
    // and before the connection, which would time out meanwhile (several seconds after a new graphics driver)
    std::optional<std::string> connectPending_;
    bool                       connectShown_ = false;
    void openWorlds(WorldsPurpose purpose); // show the world selection (reads the saved worlds)
    void openNewWorld();                    // page "Neue Welt" with default values
    void playWorld(const WorldInfo& world); // play or host the chosen world (depending on worldsPurpose_)
    void createWorld();                     // create a world from the inputs of "Neue Welt" and play/host it
    // Start a server inside the game with this world (creates it with seedIfNew and settings if new) and join it
    // yourself
    // solo: single player in a match (the mode only runs on the server; without hints about hosting)
    void startHosting(const std::filesystem::path& worldDir, uint32_t seedIfNew, const WorldSettings& settings = {},
                      bool solo = false);
    void startWithoutTitle();        // a finished game (logic/FinishedGame.h) without a title of its own
    void drawFinishedGameNotice(bool waiting); // ... joins a friend, or its match could not begin or broke off: what happened
    void leaveSession(std::string message, bool isError);
    void updateNetwork(double now);
    bool pauseMenuVisible() const;
public:
    // The mouse is over something to click, of the interface or of a screen rune: the pointer becomes a hand
    bool pointsAtControl() const {
        return ui_.pointsAtControl() || (screen_ == Screen::Playing && pointerMode() && screenGraph_.pointsAtButton());
    }
private:
    bool singlePlayerPaused() const;
    void updatePlaying(float dt, double now);
    void notify(std::string text, uint32_t color = UiColor::kText);
    void openCharacter();
    void closeCharacter();
    void updateBotInventory();
    // Left click (held: again and again) swings the weapon: against an opponent within reach, otherwise against a tree
    // (only with a tool that has work points)
    void updateChopping(float dt);
    void updateSideAttack(float dt); // side view: a blow ahead with the key "attack" (SideRules::attackDamage)
    // A blow of a figure (feet, facing, crouched) of this character into the ground of pixels: what it meets shows
    // and sounds (before the server's answer: the ground as the client has it); nothing when it meets only air
    void strikeGround(const Vec3& feet, float facing, bool crouched, const CharacterStyle& character, bool own);
    void startSwing();
    void onChopImpact();
    int  findEnemy() const; // player ID of the opponent in front of you within reach, -1 if none
    int  findMonster() const; // a match: ID of the enemy in front of you within reach, -1 if none
    void updateMatch(float dt); // a match: voting (V), enemies, effects
    // What splinters off an enemy that is hit: blood from a figure, wood from a brute or a custom model
    CombatEffects::Material hitMaterialOf(uint16_t enemy) const;
    void drawMatchHud(float s, const Camera& camera);
    int  restStructure() const; // a structure within reach one could lie down in (StructureDef::rest): its id, -1 = none
    void drawMinimap(float s);
    // Chat (GameChat.cpp)
    struct ChatEntry {
        ChatLine::Kind kind;
        std::string    from, text;
        float          at; // time_ on arrival (fading out)
    };
    void openChat();
    void closeChat();
    void resetChat();
    bool updateChat(); // true: Esc went to the chat
    void onChat(const ChatMsg& msg);
    void addChatLocal(ChatLine::Kind kind, std::string from, std::string text);
    void drawChat(float s, float bottom, bool inputOnly = false); // inputOnly: only the line where one types (part 12)
    bool                                        chatOpen_ = false;
    bool                                        hudEnterHeld_ = false, escapeHeld_ = false;
    std::string                                 chatInput_;
    std::vector<ChatEntry>                      chatLines_;
    std::vector<std::pair<uint32_t, std::string>> chatPending_; // unacknowledged (number, text)
    uint32_t                                    chatSeq_ = 0, lastChatId_ = 0;
    float                                       chatSentAt_ = -100;
    bool                                        aiThinking_ = false;
    float drawMaterials(float s);                   // resource pouch at the bottom right; returns its left edge
    // Where the pouch stands and what it shows (pixels): drawn by the game or by a screen rune ("Pouch of resources")
    struct PouchLayout {
        std::vector<int> shown;     // its rows: indices into the resources of the match
        float x = 0, y = 0, w = 0, h = 0, icon = 0, rowH = 0, pixel = 1;
    };
    PouchLayout pouchLayout(float s) const;
    void drawActionBar(float s, float rightEdge);   // a match: actions with icon and key
    void drawCrafting(float s); // a match: recipes left of the character view
    void fillCraftFrame(ScreenGraph::Frame& frame); // the same for a screen rune (event "Draw the character view")
    void onStructures(const StructuresMsg& msg); // a new state of the structures: their collision, the fixed mesh
    void updateBuilding();       // build mode: choose a template, rotate, place, tear down
    std::vector<int> buildKinds() const;       // the templates players place (their numbers), in their order
    StructureView buildCandidate() const;      // the chosen one at the spot you look at
    std::string buildProblem(const StructureView& spot) const; // empty = may be placed (as the server checks)
    void drawBuildHud(float s);
    std::string tearDownBack() const;
    // Quick bar: key 1..6 equips the item from the top bag row (or swaps it)
    void useHotbar(int index);
    // Health, death and revival from the snapshot (own figure and messages about defeated players)
    void onCombatSnapshot(const SnapshotMsg& snapshot);
    uint8_t ownId() const { return mode_ == Mode::Online ? net_.playerId() : kLocalSelfId; }
    // Local game (a landscape alone, without a server): clock and snapshots of the own figure at a fixed rate (kTickRate)
    void startLocalTicks();
    void updateLocalWorld(float dt);
    void tickLocalWorld();
    void sendLocalPlayerList(); // player list (only me) to RemotePlayers, as the server sends it online
    // Debug switch: stop or resume NPCs (online for everyone, via the server)
    void toggleNpcs();
    void toggleCameraInfo(); // F3: show the camera as a --cam command, copy it, print it
    // Debug: set the time of day (s in the cycle) or the moon phase – locally right away, online at the server (applies
    // to everyone)
    void setClockTime(float time);
    void setMoonPhase(float phase);
    void setClouds(float clouds); // 0..1 fixed, < 0 = weather changes (online: at the server)
    void setCirrus(float cirrus); // cirrus 0..1 fixed, < 0 = change by themselves (online: at the server)
    void setWind(float wind);     // wind strength 0..1 fixed, < 0 = changes with the weather (online: at the server)
    void setRain(float rain);     // rain 0..1 fixed, < 0 = with the weather (online: at the server)
    void setMist(float mist);     // mist 0..1 fixed, < 0 = none
    void toggleClockStopped();
    void sendClockDebug(); // collected changes of the sliders to the server (at most 10/s)
    // F3: camera as a test command (--cam X Y Z YAW PITCH), so a spot can be reproduced exactly
    std::string cameraCommand() const;
    std::string worldCommand() const;
    // F4: fly (debug, noclip). The figure itself flies (simulatePlayer with kButtonFly) – online everyone sees it, and
    // when switching off you stand where you flew to (falls to the ground).
    void   toggleFlying();
    bool   flying() const { return player_.flying(); }
    Camera viewCamera() const { return player_.camera(); }
    bool    ownDead() const { return ownHealth_ <= 0; }
    // Game view without a menu in front (headless the mouse cannot be captured: test runs without --menu count as this)
    bool    inGameView() const {
        return !character_.isOpen() &&
               (window_.input().isMouseCaptured() || (options_.maxFrames > 0 && !options_.showMenu));
    }
    int     ownMaxHealth() const;
    float ownStaminaShare() const; // 1 = full
    Faction ownFaction() const { return mode_ == Mode::Online ? onlineFaction_ : Faction::First; }
    std::string playerName(uint8_t id) const;
    int         humanCount() const; // players without NPCs
    void buildCamps(); // camp banners of the factions (once per world)
    void onFelling(const FellingMsg& msg);
    void onLogs(const LogsMsg& msg); // poses of the trunks from the server (physics)
    void updateBillets();
    void yieldNotice(const PlantDef& plant, int added, int yield); // what felling it gave
    uint8_t  ownColorIndex() const; // index into kPlayerColors

    // UI (GameUi.cpp)
    float  uiScale() const;
    float  hudScale() const; // smaller than uiScale: HUD while playing
    Camera menuCamera() const;
    void   pickMenuSpot();   // random place in the world behind the title of a project
    void   updateMenuSpot(); // changes the place from time to time, with a fade
    // Main menu as usual in games: bar on the left (title, main items), the chosen page on the right
    MenuArea drawMenuFrame(MenuCommand& command);
    void     handleMenuCommand(MenuCommand command);
    void     drawMainMenu();
    void     drawMultiplayerPage(const MenuArea& area);
    void     drawCharacterPage(const MenuArea& area);
    void     drawOptionsPage(const MenuArea& area);
    void     drawPadBattery(float right, float middle);
    bool     screenFitsWindow() const;
    bool     mouseTurnsView() const;
    void     openViewer();
    void     drawViewer(); // control panel of the model viewer (right)
    MenuArea viewerPanel() const;     // right: model and its settings
    MenuArea viewerViewPanel() const; // bottom left: time of day, camera, grass, back
    void     drawWorldsMenu();   // world selection (single player or "Spiel hosten" under "Mehrspieler")
    void     drawNewWorldMenu(); // new world: project, name, seed and the settings of the project
    static std::string worldSummary(const WorldInfo& world);
    void     drawMenuMessage(const MenuArea& area);
    void     tellTitleAbort();
    void   drawConnecting();
    void   drawLoadingScreen(); // that of the title of a project (event "Draw the loading screen")
    bool   awaitsMatch() const; // joined from such a title, but values or ground not here yet: the loading screen goes on
    void   drawPauseMenu();
    void   drawPerformance(); // the lines at the top left
    // The menu of a match (GameUi.cpp) is a screen rune: the project's, or one of the built-in package "Standard"
    // (logic/Project.h) - "FreePlay" in a world without a project, "Menu" for a project that draws none
    void        drawProjectMenu();
    ScreenGraph& menuGraph();
    bool         preparedWorld_ = false; // a world has been made: the next one needs no loading picture of its own
    // The screen rune of a project, or - it has none, or one with errors - the rune "Hud" of the package "Standard"
    void         loadScreen(const ScreenStyle& style, const ScreenSprites* sprites);
    Overlay      unseenScreen_;       // what the screen rune draws while it is not seen (behind the bag): thrown away
    std::string leaveMessage() const;
    ScreenGraph::Frame screenFrame(std::vector<std::string>& actionKeys);
    void fillRaceSideFrame(ScreenGraph::Frame& frame);
    void applyRaceSideWishes(ScreenGraph& graph);
    std::string sideAndRace(Faction side, Race race) const;
    void        runScreenCommands(ScreenGraph& graph);
    // The settings of the program for the menu of a project (ScreenSettings; node "Draw a setting"): one place says
    // per key what a setting shows and what a step does (GameUi.cpp)
    bool settingShown(std::string_view key, ScreenSettings::Shown& shown) override { return setting(key, &shown, 0); }
    void changeSetting(std::string_view key, int step) override { setting(key, nullptr, step); }
    void typeSetting(std::string_view key, std::string_view text) override {
        const std::string typed(text);
        setting(key, nullptr, 0, &typed);
    }
    bool setting(std::string_view key, ScreenSettings::Shown* shown, int step, const std::string* typed = nullptr);
    // A part of the built-in HUD for a screen rune that places it itself (ScreenParts)
    void drawHudPart(int part, Overlay& into, float scale) override;
    void   drawDebugPanel(); // narrow debug panel at the right edge (F2), the game stays visible
    void   toggleDebugPanel();
    void   drawCharacterScreen();
    void   appendOwnModel(const Camera& firstPerson);
    void   addTestTorches(); // --lights: torches on poles in a grid around the start point
    void   applyEquipOption(); // --equip
    void   drawHud(const Camera& camera);
    void   connectSwing(float stopSeconds, float kick);
    Vec3   axeImpactPoint(float depth) const;
    void   chooseSwingTarget();
    struct AimTarget { // what the cross aims at (aimTarget; node "Target ahead")
        enum Kind { Nothing = 0, Thing = 1, Enemy = 2, Tree = 3 };
        int         kind = Nothing;
        std::string name, hint; // its name and what the player can do with it (empty: no hint)
        bool        problem = false; // the hint says what is missing (a tool)
        float       share = 0;       // a plant: how far it is felled (0..1)
        bool        treeInReach = false; // a plant the tool in the hand can fell from here (the cross is bright; the
                                         // words may be of a piece or a gathering spot in front of it)
        // What its key does there, for a rune that words the hint itself: 0 nothing, 1 pick up (key use), 2 chop a
        // trunk into pieces, 3 mine, 4 attack, 5 fell (key attack); count / of: blows done of all (mine), blows
        // (a trunk), blows left (a plant), how much one picks up; 6 use an object of the map (key use)
        enum Doing { None = 0, PickUp = 1, ChopTrunk = 2, Mine = 3, Attack = 4, Fell = 5, Use = 6 };
        int         doing = None, count = 0, of = 0;
    };
    AimTarget aimTarget() const;
    void      drawChopTarget(float s, const AimTarget& aim);
    // Health, stamina and quick bar at the bottom center; returns the top edge (for messages above it)
    float  drawVitalsAndHotbar(float s);
    // Where health, stamina and the quick bar stand (pixels; the slot edge holds an icon of whole pixels): the same
    // for the game's part 1 and a screen rune that draws them ("Health and quick bar"). top: where the messages end
    struct VitalsLayout {
        float x0 = 0, totalW = 0, slot = 0, gap = 0, handGap = 0, slotY = 0, pixel = 1;
        float healthY = 0, healthH = 0, staminaY = 0, staminaH = 0, top = 0;
    };
    VitalsLayout vitalsLayout(float s) const;
    void         fillVitalsFrame(ScreenGraph::Frame& frame, float s); // ... and the pouch
    void   drawDeathScreen(float s);
    void   drawHurtFlash(const Camera& camera);
    void   drawDamageNumbers(const Camera& camera);
    // Screen shake: shifts the first-person camera by a few millimeters or tenths of a degree (strength shake_)
    void   applyShake(Camera& camera) const;
    void   drawNameTags(const Camera& camera);
    float  nameTagsAt_ = 0;                  // time_ of the last drawNameTags (its fading)
    std::array<float, 256> tagFade_{};       // per player id: how far its name is faded in (CameraStyle::names)
    void   drawPlayerList();
    void   drawNotices(float bottom); // messages on the left, the lowest ends above bottom

    // Level of an option for the dots below the choice row (Ui::choice): index of count, ascending
public:
    struct Steps {
        int index = -1, count = 0;
    };
private:
    enum class Option { Msaa, Shadows, Reflections, Clouds, Shafts, RenderScale, Shading, Display, BackgroundFps, UiScale,
                        Volume, MusicVolume, Vibration, PadPictures };
    Steps optionSteps(Option option) const;
    std::vector<int>        msaaSteps() const;   // 1, 2, 4 (as far as the GPU can)
    // Levels of the shadows (ShadowLevel in Game.cpp): off, shadow maps low, shadow maps, ray tracing (if the GPU can
    // do it); shadowLevel = the one currently in effect
    std::vector<int> shadowSteps() const;
    int              shadowLevel() const;
    void cycleMsaa(int step = 1); // antialiasing: off -> 2x -> 4x (as far as the GPU can)
    std::string msaaValue() const;
    void cycleShadows(int step = 1); // shadows: off -> shadow maps -> ray tracing (if the GPU can do it)
    std::string shadowsValue() const;
    void cycleReflections(int step = 1); // water reflection: off -> simple -> high
    std::string reflectionsValue() const;
    void cycleCloudQuality(int step = 1); // clouds: low -> medium -> high
    std::string cloudQualityValue() const;
    void cycleLightShafts(int step = 1); // light shafts: off -> simple -> high
    void cycleRenderScale(int step = 1); // render resolution in fixed steps (kRenderScaleSteps)
    void cycleShading(int step = 1);     // shader detail: simple -> full
    // One choice that sets the others: 0 low, 1 medium, 2 high, 3 very high; -1 = the player mixed their own
    int  graphicsLevel() const;
    void setGraphicsLevel(int level);
    // A game drawn by a screen rune has no scene in 3D: its picture (a ground in depth, sea, sky) has levels of its own,
    // which the same options show and change while such a game is on the screen
    bool pictureShown() const;
    void setPicture(const PictureQuality& picture); // applies and saves them
    void applyPictureOptions();                     // (command line)
    bool pictureSetting(std::string_view key, ScreenSettings::Shown* shown, int step); // as setting(), for these levels
    int  pictureParts() const;                      // what of it the game on the screen draws: the options show no others
    // First start on an integrated GPU (no graphics settings saved): choose economical levels
    void chooseIntegratedGpuPreset();
    // Phone GPU, once (even if levels are already saved: marker "mobilepreset" in the settings): the lean path –
    // without ambient occlusion and light shafts (one more screen-filling pass each), otherwise like the economical
    // levels of integrated GPUs, but at full resolution
    void chooseMobileGpuPreset();
    // Display: window -> borderless -> fullscreen; VSync; frame rate limits (in the foreground and without focus)
    void        cycleDisplayMode(int step = 1);
    std::string displayModeValue() const;
    void        toggleVsync();
    // Toggle bloom, ambient occlusion or color grading (setting = bloom_ etc.), pass it to the renderer, save
    void        togglePostEffect(bool& setting);
    void        setMaxFps(int fps); // 0 = unlimited
    void        cycleUiScale(int step); // UI size in steps of 10 %
    void        cycleBackgroundFps(int step = 1);
    // Waits at the end of a frame until the frame rate limit is reached (frameStart = start of the frame)
    void        limitFrameRate(std::chrono::steady_clock::time_point frameStart);
    // --ui: operate the menu by script. Steps separated by ";", one every few frames:
    //   click LABEL | next LABEL | prev LABEL (arrows ">"/"<" of a choice row) |
    //   type TEXT | clear (empty a text field) | key left/right/up/down/enter/esc/tab | wait FRAMES
    // Label as displayed (otherwise the first entry starting like that). At the end all values are in the log.
    void        runUiScript(int frame);
    void        logUiWidgets() const;
    std::string lightShaftsValue() const;
    void toggleScreenShake();
    void cycleVibration(int step = 1); // strength of the gamepad vibration in steps of ten 0..100 %
    void cycleVolume(int step = 1); // volume in steps of ten 0..100 %
    void cycleMusicVolume(int step);

    void loadSettings();
    void saveSettings() const;

    NetSystem              netSystem_; // Winsock, before all sockets
    // Friends over a service like Steam (platform/Online.h). Before the server and the client: their sockets end first
    Online                 online_;
    std::vector<ScreenGraph::Frame::Friend> screenFriends_;
    std::vector<uint64_t>  screenFriendIds_; // of these, in the same order
    float                  friendsAskedAt_ = -100; // s (uiTime_): the friends are only looked up while a screen shows them
    void                   updateOnline();
    void                   joinLobby(uint64_t lobby);
    void                   fillFriendsFrame(ScreenGraph::Frame& frame);
    void                   takeFriendRequests(ScreenGraph& graph); // what its nodes asked for in the picture just drawn
    HostedServer           host_;      // only runs while this player hosts
    bool                   hostSolo_ = false; // host_ is the single-player game of a world with a match
    MatchView            match_;   // a match: match and enemies from the server
    // Enemy kinds from the templates of the project (logic/Project.h; index = MonsterKind). For now the client reads
    // the project itself from disk – when hosting and in single player the same as the server
    std::vector<MonsterDef> monsterDefs_{MonsterDef{}};
    const MonsterDef& monsterDefOf(MonsterKind kind) const {
        return monsterDefs_[std::min((size_t)kind, monsterDefs_.size() - 1)];
    }
    std::vector<ResourceNode> resources_; // gathering spots of the match (from the world and the templates, as at the server)
    ResourceField          resourceField_; // ... and which are currently taken (from the server)
    int                    swingResource_ = -1; // gathering spot the current blow goes against
    // Structures of the match (rules/Structure.h; their state: match_): the collision of those in the grid with
    // the blocks of the scene, of those that stand free, what the fixed mesh shows of them, and the build mode (G)
    std::vector<BoxCollider> gridBoxes_;
    std::vector<TurnedBox>   furniture_;
    std::vector<uint64_t>    staticLooks_;        // per structure in the fixed mesh: id, spot and visible wear
    bool                     buildMode_ = false;
    int                      buildKind_ = 0;      // index among buildKinds()
    int                      buildRotation_ = 0;
    bool                   matchOptionsSent_ = false; // --ready / --debug-match already sent
    float                  lastAutoGather_ = -100;      // --gather: at most every 0.3 s
    LocalAddresses         hostAddresses_; // addresses friends connect with (when hosting)
    std::unique_ptr<World> world_;
    uint32_t               worldSeed_ = 0;
    WorldSettings          worldSettings_;
    WindModel              wind_;      // wind from server time and seed (Wind.h)
    std::string               shownProject_;  // the project of the world shown (empty = none) and what was chosen for its
    std::vector<MatchSetting> shownSettings_; // settings (only what is not the standard): worldCommand names them
    // Play style of the world's project (comes with the content from the server): side view = jump-and-run with its own
    // movement (rules/SideScroller.h), camera from the side, own figure in the picture, different HUD
    // Characters and cameras of the match (rules/PlayStyle.h, from the content of the server); the own state names
    // which ones the player has (the logic switches them)
    PlayStyles             playStyles_;
    PlayStyles             titleStyles_; // those of the project whose title is shown
    // What the templates of the project of the match say besides enemies and structures (from the content of the
    // server): its items – the catalog the game computes with while it plays there (rules/Equipment.h useItems;
    // a landscape alone and the menus: none) –, its recipes and its kinds of gathering spots
    std::shared_ptr<const ItemCatalog> items_;
    std::shared_ptr<const PlantCatalog> plants_; // the species of plants of the project (world/Plants.h): worlds are made with it
    // What lies on the ground of its landscape and lives in its air (world/Details.h), taken from the templates before the
    // world is made (useLandscape); shownLand_ = what the world shown was made with
    struct Land {
        std::vector<DetailDef> details;
        LandscapeLife          life;
        bool operator==(const Land&) const = default;
    };
    Land                                land_, shownLand_;
    std::string                         landProject_; // whose folder has the model files of the details; empty = they
                                                      // came with the content of the server
    void useLandscape(std::span<const AssetTemplate> templates, std::string_view landscape, std::string project);
    struct DetailSet landDetails() const; // with their model files, for buildProps
    std::shared_ptr<const RaceCatalog> races_; // the races of the project (rules/Race.h useRaces), like items_
    std::shared_ptr<const FigureCatalog> figures_; // its figures to choose (rules/SideScroller.h useFigures), like items_
    std::shared_ptr<const FactionCatalog> factions_; // its factions (rules/Faction.h useFactions), like items_
    std::vector<Recipe>    recipes_;
    std::vector<GatherDef> gatherDefs_;
    // Templates of the structures of the match (rules/Structure.h; index = number of the template, from the content of
    // the server)
    std::vector<StructureDef> structureDefs_;
    const CharacterStyle&  ownCharacter() const { return playStyles_.character(player_.state().character); }
    const CameraStyle&     ownCamera() const { return playStyles_.camera(player_.state().camera); }
    bool                   sideView() const { return ownCharacter().movement == Movement::Side; } // jump and run
    // A map in 2D (Scene::flat): no world in 3D, game/FlatView draws the level into the overlay (drawFlatMap)
    bool                   flatMap() const { return scene_ && scene_->flat; }
    void                   drawFlatMap(float dt);
    void                   drawFlatCollision(const class FlatView& view) const; // debug "Show collision" in 2D
    FlatCamera             flatCamera_;             // follows the own figure (flatFollow_)
    FlatFollow             flatFollow_;
    // What the figures and enemies of a map in 2D do as their pictures show it (FlatView::figure, enemy): the own
    // figure, the other players by id, the enemies by id
    FlatMotion                     flatOwnMotion_;
    std::map<uint8_t, FlatMotion>  flatPlayerMotions_;
    std::map<uint16_t, FlatMotion> flatEnemyMotions_;
    // Only the screen rune is the picture: the camera of the player shows no world (CameraView::Screen, a game in
    // 2D) or there is none (a project without map and landscape, WorldSettings::empty)
    bool                   screenView() const {
        return screen_ == Screen::Playing && (worldSettings_.empty || ownCamera().view == CameraView::Screen);
    }
    // The mouse is a pointer for the buttons of the screen rune while playing (ScreenStyle::pointer), and while the
    // choice of a figure is open (its cards are buttons)
    bool                   pointerMode() const {
        return screen_ == Screen::Playing && (playStyles_.screen.pointer || choosing_ || screenGraph_.asksPointer()) &&
               screenGraph_.active() &&
               !character_.isOpen();
    }
    // Another window is in front of a screen that wants no menu for it (node "Go on in the background"): the game goes on
    // and takes the mouse again as soon as it is back
    bool                   goesOnBehind() const {
        return !embedded_ && screen_ == Screen::Playing && window_.captureWaits() && screenGraph_.goesOn();
    }
    void                   updatePointer(); // whether the cursor of the system is seen
    void appendPlayingScene(const Camera& camera, const Camera& firstPerson, float eyeHeight, double serverTime,
                            const Wind& wind);
    // The own figure is in the picture: not in first person – unless the graph of the camera moved it away from the eyes
    bool                   ownBodyShown() const {
        return sideView() || ownCamera().view != CameraView::FirstPerson || cameraAway_;
    }
    bool                   cameraAway_ = false;
    Camera                 sideCamera(const Camera& firstPerson, const CameraStyle& style, float dt);
    Camera                 thirdPersonCamera(const Camera& firstPerson, const CameraStyle& style) const;
    float                  lampReach(const Vec3& from, const Vec3& beam) const; // m to where a lamp's beam lands
    // Graphs of the camera runes (game/CameraGraph.h): the one of the own camera runs before every picture and may
    // set the camera itself; signals of the rules arrive via SignalMsg (each number once)
    CameraGraphs           cameraGraphs_;
    uint16_t               lastSignal_ = 0;
    bool                   anySignal_ = false;
    void                   onSignals(const SignalMsg& msg);
    // Graphs of the character runes (rules/CharacterGraph.h): the one of the own character runs in every predicted
    // step, exactly as on the server; and the graph of the screen rune of the project (game/ScreenGraph.h), per frame
    CharacterGraphs        characterGraphs_;
    ScreenGraph               screenGraph_;
    ScreenGraph               standardMenu_; // the menu "Menu" of the package "Standard" (menuGraph)
    // The title screen of the project the game was started with alone (--project NAME and nothing to play; event
    // "Draw the title screen" of its screen rune): the main menu shows it instead of the pages of the engine, and
    // leaving a match leads back to it. Without a world of the project (bareTitle) nothing of a world is shown
    // behind it
    ScreenGraph               titleGraph_;
    ScreenSprites             titleSprites_; // its images, read from the folder of the project (loadTitle)
    uint64_t                  spritesInRenderer_ = 0; // ScreenSprites::key of the atlas the renderer holds, 0 = not known
    void uploadSprites(const ScreenSprites& sprites); // ... into the renderer, unless it holds these already
    static constexpr float    kKeepSpritesSeconds = 4;
    float                     releaseSpritesAt_ = 0; // time_ at which the processor's atlases go (0 = not waiting)
    std::string               titleProject_;
    std::shared_ptr<const RaceCatalog> titleRaces_; // its races: the title may offer them before a world (wish race_)
    bool                      title_ = false, titleWorld_ = true;
    bool                      titleShowsLand_ = true; // its project has a landscape or a map in 3D (Project::showsLand)
    // The settings of the project for a new world and what the title screen chose for each (index of the option;
    // node "Draw a setting" with the key "world:NAME" shows one, "Start a world" plays what was chosen)
    std::vector<ProjectSetting> titleSettings_;
    std::vector<int>            titleOptions_;
    // Its saved worlds on this computer, last played first (nodes "Saved worlds", "Continue a world"): read when the
    // title is shown again, not every picture (a folder per world)
    std::vector<ScreenGraph::Frame::Save> titleSaves_;
    bool                                  titleSavesRead_ = false;
    // A world the title asked for: starting its server takes a moment (up to a second), so the loading screen is on the
    // screen first (pictures drawn since then)
    std::optional<ScreenGraph::Start> titleStart_;
    int                               titleStartPictures_ = 0;
    void readTitleSaves();
    void deleteTitleSave(const std::string& name); // a saved world of the title's project, for good
    // The map of the project in 3D: what stands behind its title (at its first start point) instead of its landscape.
    // A map in 2D is no world behind it (bareTitle): it is drawn as its level of pictures without a figure (titleFlat_
    // with its world for the heights, and where its view stands: the first start point, or "Camera of the title")
    std::optional<Scene> titleMap_, titleFlat_;
    std::unique_ptr<World> titleFlatWorld_;
    // ... with its pickups and its enemies standing at their places (their looks from the templates, as in a match)
    struct TitleEnemy {
        Vec3       feet;
        MonsterDef def;
        float      facing = 1;
        FlatMotion motion;
    };
    std::vector<ScenePickup> titlePickups_;
    std::vector<TitleEnemy>  titleEnemies_;
    FlatCamera             titleFlatCamera_;
    float                  titleFlatPixels_ = 4; // (the pixel look of its camera)
    FlatGroundLook         titleGroundLook_;
    void drawTitleFlatMap();
    // ... played from the side (its character jumps and runs): seen as its camera would, onto the play plane
    struct TitleSide {
        float laneZ = 0, distance = 26, height = 1, fov = 30;
    };
    std::optional<TitleSide> titleSide_;
    // The world behind the title of a project: its map, otherwise the landscape of the seed
    void loadTitleWorld();
    WorldSettings titleWorldSettings_; // what its landscape makes (Project::worldSettings), also weather and length of day of the map
    // The engine's own menu shows no world (game/Launcher.cpp): a backdrop and the pictures of the projects instead
    bool launcherShown() const; // ... and it is on the screen
    void loadBareWorld();       // in place of a world that is not shown any more
    void drawBackdrop(std::string_view project);
    bool launcherCard(const std::string& label, const std::string& detail, std::string_view project, float x, float y,
                      float w, float h);
    // What was clicked on the start page: a world of LauncherArt::recent or a project (empty = none)
    struct StartChoice {
        int         world = -1;
        std::string project;
    };
    StartChoice drawStartPage(const MenuArea& area);
    void        takeStartChoice(const StartChoice& choice);
    LauncherArt art_;
    std::string menuProject_; // the project the pages are about: its picture lies behind them
    int         projectsPage_ = 0;
    bool bareTitle() const { return title_ && !titleWorld_; }
    void loadTitle(const std::string& project);
    void drawTitleScreen();
    void startTitleWorld(const ScreenGraph::Start& start);
    double titleSaveValue(int place, std::string_view name, int entry);
    struct SavedValues {
        std::filesystem::file_time_type         savedAt;
        std::unordered_map<std::string, double> values;
    };
    std::map<std::string, SavedValues> titleSaveValues_; // by the name of the world
    double keptValue(const std::string& project, std::string_view name, int entry);
    std::optional<std::unordered_map<std::string, double>> keptValues_; // what this computer keeps, read when first asked for
    ScreenMemory                                           screenMemory_;
    ScreenFilm                                             screenFilm_;
    ScreenGraph::Frame::FilmPicture                        filmPicture_; // the one the renderer has
    void fillFilesFrame(ScreenGraph::Frame& frame, const std::string& project); // both, for the screen of a project
    GameFinder                                             gameFinder_;      // games in the network, while the title asks
    std::vector<ScreenGraph::Frame::FoundGame>             titleGames_;
    bool                      standardLoaded_ = false;
    float                     partNoticesBottom_ = 0; // where the notices end above the quick bar a screen rune drew
    ScreenSprites             screenSprites_; // the images the screen rune draws, as the renderer has them
    bool                      screenSpritesWait_ = false; // not yet: it still has those of the title (awaitsMatch)
    float                  frameSeconds_ = 0; // of the frame being drawn (the HUD graph asks for it)
    // Live objects of the map (scene/LiveObjects.h): the server sends where each is (ObjectsMsg), the picture glides
    // there; their colliders take part in the prediction like the fixed ones
    LiveObjects            live_;
    std::vector<ObjectsMsg::Object> liveTargets_; // per object: where the server has it (moved on with its velocity)
    std::vector<ShapeCollider> allShapes_;        // sceneShapes_ + those of the live objects
    void                   onObjects(const ObjectsMsg& msg);
    void                   onProps(const PropsMsg& msg);
    // F8: a report of what is on the screen right now, for whoever looks for the mistake (GameReport.cpp)
    void                   updateReport();
    void                   startReport();
    // The picture of the project where projects are listed, taken while it is played (GameReport.cpp)
    void                   updateProjectPicture();
    std::string            pictureOf_;            // the project this run has dealt with
    float                  pictureSeconds_ = 0;   // s it has been on the screen
    std::filesystem::path  pictureFile_;          // asked for with the frame before: where it goes
    std::filesystem::path  reportFolder_;         // the picture of this one is still missing
    std::string            playedProject_;        // its name, if the players have it themselves (ContentPack::installed)
    bool                   reportWritten_ = false; // its texts are complete
    std::string            reportNote_;           // shown at the top for a while
    double                 reportNoteUntil_ = 0;  // uiTime_
    std::vector<Ui::WidgetInfo> drawnLabels_, lastDrawnLabels_; // test runs: texts and buttons of the screen runes
    void                   onGround(const GroundMsg& msg);
    bool anyoneDigs() const;
    void                   useGround(const GroundMsg& msg); // once its loose pieces are here
    void                   onGroundPieces(const GroundPiecesMsg& msg);
    void                   syncGroundPieces(); // what waited for them, what is missing of them; every frame
    GroundPieceReceiver    groundPieces_;
    void                   awaitGround();       // while the loading screen stays: ask for the ground as the server has it
    bool                   groundReady() const; // it is here, all of it
    std::vector<std::optional<uint32_t>> groundGoal_; // per chunk: revision told by the server, since the values came
    // The node "Ground is loading": what is missing of the ground, and how far the picture of it is built
    void                   followGround();
    std::vector<uint32_t>  groundTold_;           // per chunk: the last revision the server told of (0: none yet)
    std::optional<uint16_t> groundState_;         // GroundMsg::state of what ground_ holds (none: the map alone)
    size_t                 groundMissing_ = 0;    // the most chunks that were missing since it began (0: it is all here)
    bool                   groundLoading_ = false;
    float                  groundShare_ = 1;
    float                  groundAskAt_ = 0;
    void                   updateProps(float dt);
    void                   updateLiveObjects(float dt);
    int                    usableObject() const;  // live object within reach that can be used (E), -1 = none
    // Projectiles of the logic (ProjectilesMsg): fly on with their velocity between two messages
    std::vector<ProjectilesMsg::Projectile> projectiles_;
    // Bullets as they are seen: out of the muzzle of the shooter's gun (its real way starts at the eyes), the two ways
    // meet where it ends; drawn instead of the Bullet entries of projectiles_
    struct Tracer {
        uint16_t id = 0;
        Vec3     origin, direction; // its real way (m, unit)
        Vec3     from;              // where it is seen to start: the muzzle
        float    speed = 0;         // m/s
        float    length = 300;      // m to its end (the most a projectile flies, until its end is known)
        float    traveled = 0;      // m
        float    wait = 0;          // seconds waiting for the end note at maximum range
        bool     ended = false, hit = false;
        Vec3     surface;           // resolved normal for a mark, zero for an ordinary hit or a miss
    };
    BulletHoles             bulletHoles_;
    std::vector<Tracer>     tracers_;
    std::deque<uint16_t>    seenShots_;  // ids of the shots already shown (every one comes kNoteSends times)
    std::map<uint8_t, Vec3> muzzles_;    // where the gun of each player ends (own included), from the last picture
    void onProjectiles(const ProjectilesMsg& msg);
    void updateTracers(float dt);
    // Where the last hit came from (an attacker; the red edges of the screen show its side)
    Vec3 hurtFrom_;
    bool hurtFromKnown_ = false;
    // Figure choice of the side view: on entering (and with C) the five figures stand next to each other at the start,
    // A/D or arrows or 1-5 choose, Space (or W, arrow up) confirms. Meanwhile the own figure stands still
    bool                   choosing_ = false;
    int                    choice_ = 0;           // index in choiceFigures() of the figure currently shown
    float                  choiceSince_ = 0;      // time_ at the last change (small hop of the chosen one)
    bool                   choicePending_ = false; // chosen, the action is still waiting for the server state
    bool                   ownChosen_ = false;    // the server said the own figure is chosen (PlayerInfo::chosen)
    void                   updateCharacterChoice();
    // What the own character offers at the start (rules/PlayStyle.h figureChoices): the five figures of the jump and
    // run, or the car and the five karts; the index of a figure in it (0 if it is not there)
    std::span<const uint8_t> choiceFigures() const;
    int                    choiceIndexOf(uint8_t figure) const;
    bool                   choosingVehicle() const; // the choice is one of vehicles (a driving character)
    Vec3                   choiceStage() const; // where the vehicles of the choice stand (the middle of their row)
    bool                   choiceOpen_ = false; // the choice was open in the last frame (choiceAt_ is set)
    Vec3                   choiceAt_;           // own place and heading when the choice opened
    float                  choiceYaw_ = 0;
    static constexpr float kChoiceStage = 13.0f; // m around it without other players while choosing a vehicle
    Vec3                   choiceSpot(int index) const; // foot point of figure index in the row
    Camera                 choiceCamera() const;
    void                   appendChoiceModels();
    void                   fillChoiceFrame(ScreenGraph::Frame& frame, const Camera& camera);
    void                   fillMarksFrame(ScreenGraph::Frame& frame, const Camera& camera);
    int                    actionLook(int which) const; // a button of the action bar for a screen rune (GameUi.cpp)
    void                   applyChoiceWishes(ScreenGraph& graph);
    float                  sideLead_ = 0, sideCamY_ = 0; // lookahead (m, smooth) and height the camera follows
    bool                   sideCamValid_ = false;
    bool                   wasSideView_ = false; // the own character played jump and run in the last frame
    std::vector<BoxCollider> sceneBlocks_;  // blocks of the scene (collision; are part of gridBoxes_)
    // The ground of pixels of a map in 2D as the server has it (what was carved comes with GroundMsg)
    PixelGround              ground_;
    PieceMotion              pieceMotion_;  // where its loose pieces are shown (game/ReliefPieces.h)
    GroundRelief             groundRelief_; // its body in depth, when the screen of the project shows it so
    ModelData groundModel(const std::string& file) const; // a model of the project that stands in for a printed picture
    FlatGroundLook           groundLook_; // its colours (game/FlatView.h)
    std::vector<ShapeCollider> sceneShapes_; // shapes of the scene with collision (as on the server)
    std::vector<RoadSegment>   sceneRoads_;  // roads of the scene (driving off them is slower; as on the server)
    // Loose objects of the map (world/PropPhysics.h): the same physics as on the server with the own figure where the
    // prediction has it – a shove shows at once; the server's poses are taken over (onProps), the jump of that glides
    // away in propShift_/propTurn_ (added to the pose when drawing)
    PropPhysics                props_;
    std::vector<PropMover>     propMovers_;
    std::vector<Vec3>          propShift_;
    std::vector<Quat>          propTurn_;
    std::vector<std::string>   propPictures_; // per object: its picture on a map in 2D (SceneEntity::picture)
    float                      propTime_ = 0; // s not yet simulated
    std::vector<ScenePickup> scenePickups_; // pickups of the scene (number = bit in MatchState::pickupsTaken)
    std::optional<Scene>   scene_; // played scene (--scene) or map of the world from the server, otherwise empty
    bool                   sceneMatch_ = false; // the scene is the map of a match on the server: structures,
                                                // gathering spots and the structures come from there
    MeshData               sceneStatic_;        // static things of the scene (stay when the structures change)
    // The materials of the project the shapes of the map are covered with (models/Materials.h; in the renderer under
    // the same numbers), and the surfaces of this frame: the shapes of live objects with a material
    MaterialSet            materials_;
    GroundSet              landLook_;  // of the landscape shown (loadGround)
    SurfaceMesh            liveSurfaces_;
    Player                 player_;
    PlayerActions          actions_;   // what the player does, sent to the server until acknowledged
    PlayerInventory        inventory_{actions_};
    CharacterScreen        character_;
    TouchControls          touch_; // phone: stick left, camera right, buttons (hold commands of bindings_)
    // Which key means what (options "Controls", saved with the settings): the game asks it for commands, never
    // Input for a fixed key
    Bindings               bindings_{window_.input()};
    ActionBits ownActionsHeld() const; // actions of the own character held right now (bit = index)
    void padMenuKeys();           // gamepad in menus: directional pad and stick as arrow keys, A = Enter, B = Esc
    struct PadStep {              // the direction that is held in a menu: it goes on by itself, like a held arrow key
        InputCode button = 0;     // 0 = none
        int       key = 0;
        float     wait = 0;       // seconds to its next step
        int       steps = 0;      // made so far without a press
    };
    PadStep                padStep_;
    // Options "Controls": the section shown, the place waiting for a key (row of bindings_ and slot; -1 = none) and
    // the frame it began in (the click that began it does not count as the key)
    int                    bindSection_ = 0;
    int                    bindRow_ = -1, bindSlot_ = 0;
    bool                   bindShown_ = false; // the page was drawn in the frame before
    void drawControlsOptions(float x, float& cy, float w, float bottom);
    // The sections of keys the project uses (BindSection; never empty) and the clash mask of them (bit per section)
    std::vector<int> keySections();
    void             describeCommands(); // which commands the list shows and what they are called
    // The page of the keys a rune draws (nodes "Key bindings" ...): what it reads, and what it asked for after it ran
    std::vector<int>    screenKeySections_;
    std::vector<size_t> screenKeyRows_;
    void fillKeysFrame(ScreenGraph::Frame& frame);
    void applyKeyRequest(ScreenGraph& graph);
    void updateBindCapture();     // first in the frame: the waiting place takes the key
    ModelViewer            viewer_;
    RemotePlayers          remotes_;
    NetClient              net_;
    FpsCounter             fps_;
    int                    loadingPictures_ = 0; // so many more do not count for the "1 % low": loading screens, and the first after one
    Overlay                overlay_;
    Ui                     ui_;
    GameAudio              audio_;
    MeshData               dynamicObjects_;
    MeshData               toonObjects_; // figures in anime style (toon.frag)
    std::vector<ModelInstance> modelInstances_; // models from files in this frame (models of the project), anew every frame
    GameOptions            options_;

    Screen              screen_ = Screen::MainMenu;
    Screen              uiScreen_ = Screen::Playing; // for which screen the UI focus applies
    Mode                mode_ = Mode::Local;
    MenuPage            menuPage_ = MenuPage::None;
    double              now_ = 0;  // unshortened network time, suspended with the private server
    float               time_ = 0; // simulation and animation time
    float               uiTime_ = 0; // menu animations continue during a local pause
    uint32_t pictures_ = 0; // pictures so far (ScreenGraph::Frame::picture)
    float               playingSince_ = 0;
    // Behind a title with a world: still camera at a random place; except in test runs different ones at every start
    Camera              menuSpot_;
    float               menuSpotSince_ = 0;          // time_ of the last change of place
    const World*        menuSpotWorld_ = nullptr;    // for which world the place was chosen
    Random              menuRandom_{1};
    bool                pauseShown_ = false;
    float               runsUntil_ = 0; // uiTime_ until which a match alone runs on under its menu (singlePlayerPaused)
    bool                pauseOptions_ = false; // the page "Optionen" is open in the pause menu
    bool                optionsOnlyControls_ = false; // ... and shows only the key bindings (a project draws the rest)
    // What a text of the screen rune can name of the session ("{world}", "{port}", "{address}", "{internet}",
    // "{network}"; screenFrame)
    std::string         screenWorld_, screenPort_, screenAddress_, screenInternet_, screenNetwork_, screenCode_;
    // The lists a screen rune can draw itself (ScreenGraph::Frame players, messages, chat), filled per picture
    std::vector<ScreenGraph::Frame::Line> screenPlayers_, screenMessages_, screenChat_;
    float                                 screenMessagesBottom_ = 70; // where the messages end (units from the bottom)
    void fillScreenChat(); // screenChat_: the chat lines, newest first, as drawChat shows them (GameChat.cpp)
    std::vector<ScreenGraph::Frame::Figure> screenFigures_; // the figure choice (pictures: screenFigurePictures_)
    std::vector<ScreenGraph::Frame::Mark> screenMarks_;     // health bars of a match (fillMarksFrame)
    std::vector<ScreenGraph::Frame::Choice> screenRaces_, screenSides_; // races and sides to choose (screenFrame)
    std::vector<ScreenGraph::Frame::Recipe> screenRecipes_; // the recipes in the character view (fillCraftFrame)
    std::string            screenBuildName_, screenBuildCost_, screenBuildProblem_, screenBuildBack_; // the build mode (screenFrame)
    float                  pouchLeft_ = 0;                  // units: left edge of the resource pouch (0 = none)
    std::vector<ScreenGraph::Frame::Slot> screenSlots_, screenPouch_; // (fillVitalsFrame)
    std::vector<float>                    screenPouchTextY_;
    std::string                           screenAimName_, screenAimHint_; // (drawHud: the target ahead)
    std::vector<std::string>              screenFigurePictures_;
    bool                debugPanel_ = false;   // debug panel open (mouse free, no pause menu)
    // Day and night: clock_ is the displayed clock (runs on every frame, set by the snapshot online), localClock_ runs
    // the time in the local game (like the server online)
    WorldClock          clock_;
    WorldClock          localClock_;
    double              clockHoldUntil_ = 0; // do not let snapshots set the clock until then (sliders)
    float               pendingTime_ = -1, pendingMoon_ = -1; // debug values not sent yet
    float               pendingClouds_ = -2;                  // < -1: nothing to send
    float               pendingCirrus_ = -2;                  // likewise
    float               pendingWind_ = -2;                    // likewise
    float               pendingRain_ = -2, pendingMist_ = -2; // likewise
    int                 pendingStop_ = -1;                     // ... stop time (1) / let it run (0)
    double              lastClockSend_ = 0;
    bool                clockPending_ = false; // --time/--moon still to be sent to the server online
    bool                openPauseOptions_ = false; // --page pause-optionen: open it right away at the first pause menu
    bool                openDebugPanel_ = false;   // --page debug
    PlayerAnimation     ownAnimation_; // own figure (only visible in the character view)
    CarLook             ownCar_;       // own vehicle: how it leans, steers and rolls (models/PlayerModel.h)
    // How far the interpolated picture of the others lies behind what the server computes when the own commands
    // arrive (s): the interpolation delay and the way there and back. Vehicles are shown and collided with moved on
    // by this (RemotePlayers::update), figures on foot shove loose objects from there
    float remoteLead() const;
    VehicleEffects      vehicleFx_;    // dust and smoke of all vehicles (effects/VehicleEffects.h)
    std::vector<GameAudio::Vehicle> vehicleSounds_; // buffer: the vehicles to hear in this frame
    void updateVehicles(float dt);     // sound and dust of the own vehicle and the others
    // Height of what carries a figure at this spot (terrain, raised roads, shapes) – for the picture of vehicles
    float standingAt(const Vec3& at) const;
    size_t              shadowIndices_ = SIZE_MAX; // this many indices of dynamicObjects_ cast shadows
    // Felling trees
    Felling              felling_;      // the authority locally, a copy from the server online
    LogPhysics          logPhysics_;  // local only: physics of felled trunks (online the server computes)
    float               logPhysicsTime_ = 0; // s, time not yet computed (fixed steps kTickDt)
    TreeEffects         treeFx_;
    GrassField          grassField_;             // grass around the camera (streamed)
    Ambience            ambience_;               // fog, leaves, birds, insects (visuals only, Ambience.h)
    std::vector<ParticleInstance> particles_;    // particles of this frame
    std::vector<FogVolumeInstance> fogVolumes_;  // boxes of mist of the map in this frame
    bool                          equipApplied_ = false; // --equip already applied (online after the first bag)
    GrassTrail                    grassTrail_;   // grass gives way to figures (visuals only)
    std::vector<GrassTrail::Walker> walkers_;    // figures of this frame for grassTrail_
    std::vector<TorchFlame>       torchFlames_;  // torches of this frame (own, other players, test torches)
    std::vector<PointLight>       lights_;       // point lights of this frame (from the torches)
    bool                showAmbience_ = true;     // debug panel: show ambience
    bool                showCollision_ = false;   // debug panel: show collision shapes (game/CollisionDebug)
    int                 waterView_ = 0;           // debug panel "Wasser": view (Renderer::setWaterView)
    int                 postView_ = 0;            // debug panel "Bild": normal / occlusion / bloom (setPostView)
    uint32_t            fellingShown_ = 0; // felling_.revision() treeFx_ was last synchronized with
    float               swing_ = -1;  // s since the start of the own axe blow, < 0: none
    float               sideSwing_ = 1000; // s since the own last blow ahead in the side view began
    float               sideHitStop_ = 0;  // s the own blow still stands still: it hit (FlatView::kHitStop)
    static constexpr float kSideSwingShown = 0.45f; // s the 3D figure swings its torch or axe for a blow ahead
    // Blows into a ground of pixels of the own figure and the others: chips, sparks of stone (FlatView::debris)
    struct GroundStrike {
        Vec3     at;          // the face it struck (m)
        float    towards = 0; // where the chips fly (-1, 1; 0 = up to both sides)
        uint32_t color = 0;   // of the ground there
        bool     stone = false;
        float    age = 0;     // s
    };
    std::vector<GroundStrike> groundStrikes_;
    // Pixels the server's chunks just dug or cracked (for 0.5 s): another player's blow may arrive after them, when
    // the client's ground has only air where it struck - then what it struck is found here
    struct RecentDig {
        int      col = 0, row = 0;
        uint32_t color = 0; // of the ground there before
        bool     stone = false;
        float    age = 0;   // s
    };
    std::vector<RecentDig> recentDug_;
    int                 swingTarget_ = -1;
    int                 swingLog_ = -1;
    bool                billetTaken_ = false; // picked up a billet in this frame (E not also for gathering)      // lying trunk the blow hits (index of the tree)
    bool                chopHeld_ = false; // left click in the game pressed and still held
    int                 lastChopTree_ = -1; // online: last damaged tree (for the "felled" message)
    double              lastChopAt_ = -100;
    int                 treesFelled_ = 0;
    float               nextBotMove_ = 0;
    std::string         addressInput_ = "127.0.0.1";
    std::string         nameInput_;
    std::string         playerKey_; // recognizes this player again on servers (save state)
    int                 msaa_ = 4;  // requested antialiasing (samples per pixel: 1, 2, 4)
    PictureQuality      picture_;                   // the levels of a picture drawn by a screen rune (Renderer::setPicture)
    bool                pictureSaved_ = false;      // ... chosen by the player (otherwise by GPU)
    ShadowMode          shadows_ = ShadowMode::Ray; // requested; without a ray-tracing GPU it becomes shadow maps
    bool                shadowsLow_ = false;        // shadow maps on "low" (smaller cascades)
    Reflections         reflections_ = Reflections::High; // requested level of the water reflection
    CloudQuality        cloudQuality_ = CloudQuality::Medium; // detail level of the clouds
    LightShafts         shafts_ = LightShafts::Simple;        // light shafts through trees and clouds
    int                 renderScale_ = 100;   // render resolution: scene in percent of the window size
    bool                simpleShading_ = false; // shader detail "simple" (Renderer::setSimpleShading)
    bool                mobilePresetSaved_ = false; // settings file: phone preset already applied
    bool                shadingSaved_ = false;  // settings file already contained the shader detail
    bool                graphicsSaved_ = false; // settings file already contained graphics levels (not the first start)
    bool                bloom_ = true;            // post-processing: bright things glow over
    bool                ambientOcclusion_ = true; // ambient occlusion (SSAO)
    bool                colorGrading_ = true;     // color grading (LUT)
    DisplayMode         displayMode_ = DisplayMode::Windowed;
    std::string         monitor_;                 // monitor the game last ran on (Window::monitorName)
    bool                vsync_ = true;
    int                 maxFps_ = 0;          // 0 = unlimited
    int                 optionsTab_ = 0;      // options: 0 graphics, 1 display, 2 sound, 3 controls
    bool                optionsTabsByKeys_ = true; // the tabs had places among the widgets in the last picture
    static constexpr int kMinUiScale = 50, kMaxUiScale = 130; // %; more does not fit (uiScale)
    int                 uiScalePercent_ = 100; // UI size (setting), times the size from the window height
    std::string         language_;             // language of the interface as saved (code; empty = the system's)
    void                cycleLanguage(int step);
    std::string         maxFpsInput_;          // input field "Max. FPS" (typed freely)
    std::vector<std::string> uiSteps_;         // --ui, steps still to be executed
    int                 uiNextStepFrame_ = 10; // only once world and menu stand
    bool                uiReleaseCtrl_ = false;
    bool                uiTypeAtCaret_ = false; // --ui: a caret key came before "type" (otherwise it appends at the end)
    int                 backgroundFps_ = 30;  // without focus (in the background); 0 = as in the foreground
    float               limiterWait_ = 0;     // s, waited by limitFrameRate in the last frame (not CPU work)
    // Race wished for (the name of a race of a project): for a world in which the player is new and whose project has it
    // (otherwise its first, or the one from the save state, see player_.race())
    std::string         race_;
    Faction             faction_ = kNoFactionWish; // the side wished for (--faction); the server decides it
    Faction             onlineFaction_ = Faction::First;
    // Combat
    int                 ownHealth_ = 100; // (the server says it with the first snapshot)
    uint8_t             ownLives_ = 0;
    bool                hasCombatState_ = false; // a snapshot with the own figure has arrived already
    float               deadSince_ = 0;          // time_ at death
    float               backSince_ = -1e6f;      // time_ it last came back after a defeat
    float               backIn_ = 0, backInAt_ = 0; // s until it comes back (the server says it), time_ it said so
    bool                ownBurst_ = false;       // defeated by falling apart (kSideBurst: a map in 2D draws pieces)
    float ownReviveSeconds() const { return ownDead() ? std::max(0.0f, backIn_ - (time_ - backInAt_)) : 0.0f; }
    std::string         killedBy_;
    float               hurtAt_ = -100;          // time_ of the last hit (red border)
    float               hitAt_ = -100;           // time_ of the last own hit (hit marker)
    std::map<uint8_t, int> lastHealth_;          // health of all players in the last snapshot (for "defeated")
    float               swingDuration_ = kChopInterval; // s, duration of the current blow
    int                 swingVictim_ = -1;       // player ID the current blow should hit
    // Hit feel (first person): at the impact the axe stops briefly (hitstop), the camera jolts in the hit direction;
    // flash, sound and blood come at the same moment (predicted, the server only confirms)
    bool                swingConnected_ = false; // the current blow has hit (the axe bounces off)
    float               hitStop_ = 0;            // s, the blow still stands still this long
    float               viewKick_ = 0;           // 0..1, camera jolt after a hit (decays quickly)
    int                 predictedVictim_ = -1;   // like swingVictim_: last predicted hit
    float               predictedAt_ = -100;     // time_ of it
    MeshData            camps_;                  // camp banners, copied into dynamicObjects_ every frame
    bool                npcsPaused_ = true;      // debug switch, initially on (online: state from the server)
    bool                showCamera_ = true;      // F3: show the camera coordinates at the top left (always on for now,
                                                 // so screenshots deliver the spot right away)
    CombatEffects       combatFx_;               // blood and damage numbers
    float               shake_ = 0;              // shake 0..1, decays
    bool                screenShake_ = true;     // setting (some people cannot stand it)
    int                 vibration_ = 100;        // setting: how strongly the gamepad vibrates (node "Vibrate"), percent, 0 = not at all
    // Settings: how fast the mouse turns the view - a sensitivity as in shooters (1 = the standard speed, the same on
    // both axes) and a factor on it for the vertical axis; the input fields of the options type them exactly
    float               mouseSensitivity_ = 1.0f, mouseVertical_ = 1.0f;
    std::string         mouseSensitivityInput_, mouseVerticalInput_;
    static constexpr float kMinMouseSensitivity = 0.1f, kMaxMouseSensitivity = 10.0f;
    static constexpr float kMinMouseVertical = 0.5f, kMaxMouseVertical = 2.0f, kMouseStep = 0.05f; // (arrows, sliders)
    // A number as typed ("1.25", also "1,25"); nullopt if it is none
    static std::optional<float> parseMouseValue(std::string_view text);
    bool                minimapTurns_ = false;   // setting: the minimap rotates along (otherwise north up)
    bool                aiChat_ = true;          // setting: when hosting, "/ki" in the chat starts Claude Code (AiRunner)
    int                 volume_ = 70;            // master volume in percent
    AudioDevice::Output soundOutput_;            // chosen in the options, no id = the default one of the system
    int                 musicVolume_ = 80;       // screen music, relative to the master
    int                 npcsPending_ = -1; // --stop-npcs/--run-npcs: set the switch like this as soon as possible
    Vitality            localLife_;             // only in the local game: health of the own figure
    float               localAccumulator_ = 0;   // time not yet simulated (s)
    uint32_t            localTick_ = 0;
    // World selection (single player and hosting) and new world
    WorldsPurpose       worldsPurpose_ = WorldsPurpose::Singleplayer;
    std::vector<WorldInfo> worlds_; // last played first
    std::vector<std::string> worldLines_; // per world what it is, in one line (worldSummary)
    int                 worldsPage_ = 0;
    std::string         newWorldName_;
    std::string         newWorldSeed_; // empty = random
    WorldSettings       newWorldSettings_;
    // Project for new worlds (logic/Project.h; --project or the choice under "Neue Welt"), empty = the example
    std::string              newWorldProject_;
    std::vector<std::string> projectChoices_;
    // The 2D scenes the templates name, for a screen rune that shows them (they came with the content of the match)
    std::unordered_map<std::string, std::shared_ptr<const Scene>> contentScenes_;
    std::vector<std::string> contentModelNames_;  // model files that came with the content of the match
    // Models a screen rune may place, read on other threads while the loading screen is up: the first picture of the match
    // would stand still for them (groundModel takes them)
    struct ModelsAhead {
        std::map<std::string, std::future<ModelData>> files;
        std::shared_ptr<std::atomic<bool>>            stop;
        std::vector<std::future<void>>                readers; // (their end waits for the file at hand)
        ~ModelsAhead() { if (stop) *stop = true; }
    };
    mutable std::unique_ptr<ModelsAhead> modelsAhead_;
    void                                 readModelsAhead();
    bool                                 shownByEngine(const std::string& modelFile) const; // in depth, by the engine
    // What the content of a server unpacks to. It is made on another thread, so the loading screen keeps moving;
    // the welcome and what the server sends meanwhile wait until then (Game.cpp)
    struct MatchContent;
    struct Joining;
    static std::unique_ptr<MatchContent> unpackMatch(std::shared_ptr<const std::vector<uint8_t>> content, int imageLimit,
                                                     uint32_t number, ScreenSprites known);
    void                                 abandonJoining();
    std::shared_ptr<Joining>             joining_;
    std::vector<std::shared_ptr<Joining>> abandoned_; // left while unpacking: their threads still run
    bool                                 screenRan_ = false;  // the screen rune ran once behind the loading screen
    bool                                 hudUnseen_ = false;  // ... as it does in this picture
    bool                                 groundBodyShown_ = false; // since the ground came: the first time it is shown whole
    std::vector<std::string> templateModelFiles_; // model files the templates of the match name (Project::modelFilesOf)
    struct ProjectGround {
        std::string map;             // its map (scene), empty = none
        bool        fromSeed = false;   // the seed of the world makes its landscape (the page asks for one then)
        bool        screenOnly = false; // a game on the screen, no world (Project::hasWorld)
    };
    std::vector<ProjectGround> projectGrounds_; // per project
    // ... and the settings of its worlds (logic/Project.h ProjectSetting); for the project chosen on the page the
    // option chosen per setting (another project: its standards)
    std::vector<std::vector<ProjectSetting>> projectSettings_;
    std::vector<int>         newWorldOptions_;
    std::string              newWorldOptionsOf_;
    // Save state of the local world (only single player in a saved world; locks it for servers)
    std::unique_ptr<WorldStore> localStore_;
    double              localEarlierPlay_ = 0;  // s of play time from earlier sessions
    std::string         localFirstSeen_;
    float               localSavedAt_ = 0;      // time_ of the last save (every kAutosaveSeconds)
    std::string         menuMessage_;
    bool                menuMessageIsError_ = false;
    std::string         serverName_;
    std::vector<Notice> notices_;
};
