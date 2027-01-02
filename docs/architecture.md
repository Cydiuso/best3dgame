# Architecture of best3dgame

What every folder holds and how the parts work together, in detail. The short overview and the project rules are in
[CLAUDE.md](../CLAUDE.md); every source file also says at its top what it holds.

```text
src/core/      Log (logInfo/fatal with std::format), CommandLine (UTF-8 arguments), System (time, paths, user,
               language of the system), Text (languages: tr/trf/trn look up the English text in the table of the
               chosen language – assets/lang/CODE.txt, German embedded, further files in lang/ next to the program;
               trKey marks texts in tables; packText/trText/plainText for texts that cross the server or shared
               code; chooseStartLanguage: --lang, test runs English, saved, system. Only the client calls tr(); a
               project says texts in its own words - ProjectText, project.txt "text "ENGLISH" "OWN"", "" = nothing:
               they come with the play styles (rules/PlayStyle.h), tr() and the texts of screen runes ask for them
               first (projectWords), only while its match is played: setProjectTexts, showProjectTexts for the editor)),
               InputCode (everything a command can be bound to as one number: keys = Windows virtual key codes
               1..255 including the mouse buttons, the gamepad from 0x100 – buttons, directional pad, triggers and
               the four directions of each stick; table inputCodes() with the key for files ("w", "space",
               "mouse-right", "pad-a") and the displayed name. Projects can bind F5 during play. Esc, Enter,
               Backspace, the other function keys and the gamepad's Start remain reserved)
src/math/      Math.h (Vec3, Mat4, ...), Noise.h, Random.h – deterministic, the same on client and server
src/platform/  Window.h: one interface; Window.cpp = Win32 + raw input, WindowSdl.cpp = SDL3 (Linux)
               Further windows of the same program (createExtra, editor: a tab in its own window): with the frame of
               the system, pumped by the main window's processMessages, closeRequested() when the user closes one
               Own title bar (create ownTitleBar, editor): window without the system's frame, the program draws the
               bar and reports its strip (setTitleBarArea); Win32: WM_NCCALCSIZE/WM_NCHITTEST (the system keeps
               moving, snapping, double click), SDL: borderless + SDL_SetWindowHitTest (X11/Wayland; the double click
               is recognized by the window itself, noteTitleBarPress)
               Input.h: key state with Windows VK codes; Keys.h provides VK_* under Linux too. The middle and
               the side buttons of the mouse arrive as keys (VK_MBUTTON, VK_XBUTTON1/2). For everything that can be
               bound Input answers by InputCode (isCodeDown, wasCodePressed, pressedCode = the first one pressed in
               this frame, for "press a key").
               Gamepad: Gamepads.h, on all systems with SDL3 (SDL_INIT_GAMEPAD; under Windows SDL is linked in for this alone,
               without window and sound, and Gamepads::update fetches its events; elsewhere they come with those of the window).
               SDL knows the devices of the Xbox, PlayStation and Switch and a long list of generic ones; for a device it does
               not know guessedPadLayout assumes the commonest arrangement, and a gamecontrollerdb.txt beside the program or
               in the folder of the settings describes more. Buttons count by their place (kPadA = the lower one). One gamepad
               counts at a time: another one takes over when it is used after the first was left alone for 0.3 s (a tool that
               doubles a gamepad must not double its presses).
               Each has a number from 1 to 8 (Input::padSlot) that it keeps when it goes and comes back (by its serial
               number, else the lowest free one). A screen rune may say in every picture which one counts or which are left out,
               and color their lamps (Input::wishPads, nodes screen.gamepad_number, use_gamepad, ignore_gamepad, gamepad_light);
               under a menu of the game all count. padBrand() says what is printed on the buttons (Xbox, PlayStation,
               Nintendo, Generic = nobody knows, named and drawn by their place; inputCodeLabel - the words for logs and the
               editor), the setting "button_pictures" (Input::choosePadPictures) overrules it. Test runs with --hidden listen to
               no gamepad. tools/test_gamepads.cpp pretends the devices (virtual joysticks of SDL).
               Its battery: Input::padBattery (percent, -1 = not known) and padCharging, asked every 5 s (PlayStation in steps of
               ten, others in few levels); shown in the heading of the options (lightning = charging, input::kBoltSign) and told to screen runes (screen.gamepad_battery).
               In a text of the interface a key is a picture: keyPicture(code, brand) is one character of the private
               area of Unicode (U+E000 + code, + 0x200 times PadBrand), which FontAtlas draws as a glyph of the size of
               the text around it (renderer/overlay/KeyPictures: symbols of all makes, shoulder buttons, sticks and
               directional pad with their direction, caps with the letters of the key, a mouse). So it is measured, wrapped,
               coloured and faded with the text; keyWords turns it back into words where a text leaves the screen. All call Input::onPadButton / onPadAxis; a
               stick pushed more than halfway counts as a held button of its own (kPadLeftStickUp ...), the sticks are also there as numbers (padAxis, with dead
               zone). padActive(): the gamepad was used last (hints name its buttons),
               until a key is pressed or the mouse clearly moves. Any of its buttons, a stick or a trigger moved by a quarter
               of its way takes over again at once.
               The cursor of the system: mouseResting() is true from the first use of a gamepad until the mouse itself is
               moved (more than 6 pixels), clicked or its wheel turned - meanwhile no cursor is seen anywhere in the game and
               nothing lights up under it (Game::updatePointer, Ui::hovered, ScreenGraph). Window::setPointerHidden says every
               frame whether the picture wants none; refreshCursor compares that with what the system really shows and puts it
               right, whatever another window, a menu or the edge of the window did to it meanwhile (WM_SETCURSOR comes only
               when the mouse moves). captureWaits(): the mouse was the game's when another window took the focus.
               Vibration: Input::vibrate(strong, weak, seconds) adds an effect, Input::nextVibration mixes the running
               ones (the strongest counts) once per frame and Gamepads::update hands it to the gamepad in use.
               Only while the gamepad is in use, never without the focus
               AudioDevice.h: sound output 48 kHz stereo; AudioDevice.cpp = WASAPI, AudioDeviceSdl.cpp = SDL3;
               both follow the system when another device becomes the default one or the device disappears; choose() names a
               certain one (setting "sound_output"), replaced by the default one while it is not there
src/audio/     Mixer (voices, spatial: distance/direction/muffling; audio thread; a running voice can change its
               volume and pitch: setGain, setPitch), SoundBank (each sound is made when first asked for, on another thread: want/get/ready - a game pays only for the sounds it plays) + SoundSynth
               (all sounds procedural, sounds/*.wav next to the program replaces them), WavFile. A SoundBuffer holds
               16-bit numbers and a step size, turned into float while mixing (a 16-bit file at 48 kHz comes through
               exactly; minutes of speech and music are half the memory of float). A project's own
               sounds live in its "sounds" folder. Server::buildContent sends WAVs up to 2 MB each and 8 MB total,
               or checks the local copies without those limits for "content installed". GameAudio::useProjectSounds
               decodes them. "Play sound" and the API command "sound" find them first by name. A screen rune can
               select one local loop per frame with screen.music. The title reads its WAVs from the project before
               joining a server. The same selection keeps its cursor across frames and changes of loudness. The
               music_volume setting scales just that voice below the master volume. The mixer retains project
               samples through queued commands and fading voices so the game can release them after a session.
src/net/       Socket (UDP, non-blocking; setNetTrouble holds back and drops what is sent, for tests), Protocol (messages + serialization), NetClient, Content (content that
               does not come from the seed: templates of the project, their model files and the map as one block –
               ContentPack; the Welcome names size and checksum, the NetClient loads it in pieces of 1200 B before it
               passes the Welcome on: ContentRequest/Content, window of 32 pieces, missing ones again after 0.4 s;
               largest map ±1200 m = 3.6 MB, locally ~1.6 s). A project every player has (Project::sendContent false,
               project.txt "content installed", editor: "Every player has the project") sends none of the map and
               its files: the block names the project and its map and only checks (ContentPack::checks: name, size,
               contentHash of Scene::text, the heights and every file the server would send - Project.h projectFile);
               Game::takeInstalledContent takes them from the own copy (Project::forName, loadSceneNamed) and leaves
               the session with a message if the project is missing or a file differs. No download limit applies
               to such a project (kMaxModelFileBytes, kMaxImageFileBytes, kMaxSoundFileBytes, kMaxContentBytes are
               only for what is sent); the server API `logic` names "content": send|installed.
               Discovery: a title screen that asks for "Games in the network" looks for them (GameFinder: every 1.5 s
               a question to the ports 8172..8191 of this computer and by IPv4 broadcast; the answer names host or
               server, project, players, four numbers of the rules, version and content, never longer than the question, only for
               addresses of the own network, 40/s); joinCode / parseJoinCode: IPv4 address and port as 8 letters
               ("K7QM-2XRD", text {code}), accepted by "Join a server". It only leads into the own network - over the
               internet friends need the address ({internet}) or a service like Steam (platform/Online, docs/online.md):
               a plugin beside the program knows friends, their matches and carries packets. Its players have the
               address "relay:NUMBER" (PacketRelay in net/Socket.h: a socket sends to them through the plugin and
               reads from it beside UDP), so client, server and protocol know nothing of it
--- shared (b3d_common, also in the server) ---
src/world/     World/Terrain/Trees/Grass (generated from the seed), OcclusionMap,
               Plants (the species of a project; the engine knows none: PlantCatalog, made by
               Project::plantCatalogOf from its templates "plant" – the same on server and client –, at most
               kMaxPlantKinds with up to kMaxPlantShapes models each. A PlantDef says how it grows (PlantGrowth:
               Forking = the trunk forks into branches, side branches, twigs; Tiers = a straight trunk with tiers of
               branches; the rest is numbers), leaf shape (Fronds = a rosette of long feather leaves, None = bare), bark
               pattern (Ribs = a fleshy stem), how many stems come out of the ground (stems: collision, felling and
               physics know only the one in the middle), whether one bumps into it (blocks, Tree::blocks), colors, size,
               shade and what felling takes and gives. World holds the catalog; a Tree has species, variant (0..1: which model) and model.
               What grows by itself: WorldSettings::plants, a text read by PlantMix ("Oak 7, Birch 3 | Spruce 65,
               Pine 35": groves, shares in them), from the field `plants` of the landscape; empty = nothing grows. Scene objects "plant" name theirs),
               Felling (felling plants in work points,
               chopping up a lying trunk with kLogChops blows -> pieces, "billets" in the code (up to 10 per plant: 0..7 from
               chopping up, 8..9 from the crown; bit mask 16 bits in FellingMsg::billets; start point
               Felling::billetStart the same everywhere, then physics; picked up with E, action PickBillet; plant
               template: what item it gives, how much for felling and per piece),
               falling physics fallTilt up to the first impact (Felling::impactSeconds); there the crown breaks
               apart (TreeEffects breakCrown: leaves and bark fly up; 1-2 billets, spawnCrownBillets) and
               world/LogPhysics takes over: the trunk alone as a Jolt body, a chain of tapered capsules along its
               crooked center line (World::trunkPath from the tree skeleton, logLocalPath) – bounces, rolls, bumps
               into trees (just as crooked), stumps, rocks, building pieces; billets are boxes. Trees fell trees:
               when felling, the authority plans (Felling::planFallHits) the hits of the falling curve on neighbor
               trunks (up to kTrunkColliderHeight), work points from ½Iω² (kJoulesPerWorkPoint); if it is enough, the
               neighbor tips over too (domino, hitTree), otherwise the trunk gets stuck there (landing angle =
               Fall::hang in the network, the physics takes over); rolling trunks knock things over via a Jolt
               ContactListener from kMinHitSpeed (½mv²). Surroundings per tree: height field 64 m from
               Terrain::heightAt + trees/stumps/rocks/building pieces in it, anew when rolling out. Only the authority
               computes (server tick, locally Game in 60 Hz steps), poses in Felling (LogPose: center of the cut face or
               of the billet + rotation); clients get them via LogsMsg (moving ones 20/s, all 2/s; 17 B per trunk, 18 B
               per billet) and glide there; lying trunks -> MoveObstacles (logs(): the same capsule pieces) for
               simulatePlayer),
               Heightmap (a valley of ±1 km with mountains up to 8 km: formula from ridge and eroded noise, computed into an
               8 m grid when loading - or read from the user's data, cache/heightmap-*.bin, where the last start
               left it: a file counts only if points computed anew are bit for bit what it holds; the core up to
               250 m is the old terrain with the pond, unchanged),
               Water (WaterSystem: lakes and rivers from seed + settings, dig themselves into the terrain – carve in
               Terrain::heightAt, queries via a 32 m grid; Terrain::waterLevelAt/shoreDistance also apply to the pond;
               rivers with a falling surface, bed and bank; the course follows a rough route (planRoute: Dijkstra on a
               16 m grid, meters more expensive the higher above the target – around mountains and heightmap massifs
               instead of through them as a gorge; targets at the valley edge in the deepest notch); on the slope the
               course follows the fall line (only where it goes downhill to the target, at most ~63° beside it), the
               surface lies just below the terrain at the node, in pools and steps (step-pool after Peytavie 2019:
               pools 2-4 nodes, cut into the slope at most kMaxPoolCut, cascades with white water in between); sources
               (RiverSource, chosen from the terrain: foot of the slope = first node flatter than 18 %): spring pot
               (small Lake with source = true, no target of other rivers, water mesh only 1 m above the shore), rock
               spring (pot in the slope, rock gate with a dark opening), mountain lake (flat spot ≥ 15 m above the
               foot; the stream flows out of a source lake in the valley), waterfall (Waterfall: wall on the slope, pot
               in front of it; carveFall keeps the slope behind the wall and digs a niche in front of it – after all
               other waters; curtain Terrain::buildWaterfallMesh + waterfall.vert/.frag, pattern in time-of-flight
               coordinates; white water in the pot radially via extra4); rocks for it in PropModels addSourceRocks (made of the
               details of the landscape that say "at the sources of rivers"; without one the source has none),
               large boulders addBoulder (finely subdivided, jagged); river mesh never via WaterSystem::levelAt (bends
               at steps); generated from the largest to the smallest; a course that comes close to a lake
               (kLakeReach) flows into it; a course that reaches an existing river flows into it at an acute angle
               (angle by size ratio) – rivers never cross, the main river gets wider afterwards (w² = w1² + w2²), the
               mouth target draws the water (outranks); every river bed within reach lowers the terrain (minimum), only
               the nearest sets the dam; river bed at least kMinBedHalf wide (2.6 m > terrain grid 2.5 m, otherwise
               brooks disappear patchily under the drawn terrain); tributaries lie, where the water bands overlap,
               exactly on the surface of the main river (25 m transition before) and stay below the bank within its
               bank range (otherwise the edge of their water band floats); water mesh of all waters + WaterSurface
               per water in Terrain::buildWaterMesh, flow in the vertex normal -> water.frag flow map; at mouths into
               lakes (like UE water transition materials) the surface already sinks to lake level over 25 m in the
               river data (kMouthCalm), the flow runs out, equal wave phases (River::originX/Z), planar reflection
               blended softly; where the lake surface lies, water.frag discards the river band (normal.y = 0 – water
               writes no depth, two surfaces on top of each other would give edges); flow map along the river: a
               second vertex stream only for the water (MeshData::extra4, waterVertexInput, location 3: distance
               along, across, speed – center fast, banks slow –, white water); water.frag lays out patterns stretched
               lengthwise with two phases in it (riverGradient), reflection only from the coarse layer;
               normal.y 1..2 = unrest (bends, slope); rapids by slope as white water),
               PropPhysics (loose objects of a map – scene assets "loose.cone", "loose.crate", AssetKind::Loose,
               Scene::looseProps – as Jolt bodies: figures are kinematic cylinders, vehicles the box of their body (PropMover) that shove
               them and never get pushed back, so the movement stays the deterministic simulatePlayer - except on a map in 2D,
               where the tops of crates at rest carry figures (standTops -> MoveObstacles::platforms, each side from
               its own physics; a figure's body begins kStandGap above its feet there); a fast hit
               knocks the object up and aside at most as fast as the mover and lets it fly over that mover for 1 s.
               Three kinds by the inspector's "Collision": loose (physics), fixed (SceneEntity::fixed, file line
               "fixed ID": no body, a box like a block - Scene::solidBoxes - drawn as a static mesh) and decoration
               ("ghost ID": no contact at all). Enemies shove with their own body (MonsterDef radius/height); on a map
               in 2D a patrol turns at a crate at rest (ServerMatch updateSideMonster) instead of shoving it.
               Fixed surroundings: height field around the objects, raised roads, shapes, blocks. The server computes
               them (Server::props_, updateProps; back at their place after kReturnSeconds at rest elsewhere) and
               sends PropsMsg – moving ones 20/s, all every second; the client runs the same physics with its own
               figure where the prediction has it (Game::updateProps) and takes the server's poses over (onProps,
               moved on by half the ping; the jump glides away in propShift_/propTurn_) except for objects its own
               figure touched within 0.25 s + ping – there it is ahead. Server API `props`),
               WorldSettings (what the world is made of beside its seed: mountains around, mountains in the middle
               (heightmap massifs), lakes, rivers, density of plants, weather kind per level 0..3, pond, grass,
               day/night length in minutes 5..720. The project says all of it: Project::worldSettings fills it from
               the landscape of the project (a template of the base type "landscape", src/logic) after the settings
               of the world were put into the templates - server, local game and editor all ask there. It travels in
               the Welcome to the clients; world.txt only has seed, project and what was chosen for the settings; the
               clock carries weather kind and lengths
               in the snapshot. Also: which project the world plays (1 = the one the world names - every new world; 0 = none:
               a flat bare ground, Project::none - a server or a test run without a project;
               logic/Project.h projectOfWorld - the server treats both alike: it loads the project, runs its rules,
               saves match.txt, takes every action and API command; Project::factions - the players have a
               faction (the server puts a new one on the smallest side; ChooseSide or the API "faction" move it), start
               and come back at its camp - and Project::opponents - the computer opponent of
               rules/NpcAi - are properties any project may name; WorldSettings::factions carries the first to the
               clients for the camps and the messages), the size of the area of
               a match, and WorldSettings::match – what was chosen for the settings the project of the
               world defines (MatchSetting: name and number; only the server needs them, they are not in the
               Welcome), and WorldSettings::empty – no landscape: World then is a flat, bare ground with no
               trees, water or details and nothing is generated from the seed (a few hundred ms instead of well
               over a second to load; the server sets it for a project without a world, Project::hasWorld – no
               map and project.txt "landscape none": an empty project, a game on the screen –, the Welcome carries it; the game then draws only the screen rune (Game::screenView),
               grows no tree models),
               Everything a world in 3D is drawn with (Renderer::createScene: passes, leaves, grass, cloud noise) and
               the standard pictures of the ground are made only for a project that shows land (Project::showsLand,
               standardGround: which places of its landscape have no picture of their own); a game in 2D has none of it.
               WorldSettings::bare – the same flat ground, but drawn: no project, or a landscape the project does not
               have (generated() = neither of both). A map with its own height
               grid computes no heightmap any more (Heightmap flat: that was most of its loading time)),
               Details.h (what a landscape has besides ground and plants, visuals only: DetailDef - a template of the
               base type "detail": built-in shape stone, boulder, fern, branch, reed or a model of the project, three
               colors, size from/to, bends in the wind, pieces per 100 m2 scattered / under plants / on slopes, per
               10 m of the pond's shore, in groups, at the sources of rivers - and LandscapeLife: fog banks, birds,
               butterflies, beetles, midges, fireflies, frogs with their colors, values of the landscape template. The
               landscape names its details in the text "details" ("Stone, Fern 0.5"); Project::detailsOf and lifeOf
               read both from the templates, on the clients those of the content. Nothing named = nothing there),
               DayCycle (WorldClock: time of day, moon phase, fixed cloud cover/wind strength/rain/mist; sunrise and
               sunset by the clock are those of the landscape (WorldSettings::sunrise, sunset, in the welcome): hours()
               is what the clock shows, sunHours() the same on a day from 6 to 20 - all that follows the sun, light,
               fog, animals and sounds, reads that one; the server
               keeps it, sky.txt; weather from the server time: stormy weather rains under dense clouds, weatherRain;
               rain and mist darken and grey the light, SkyLight applyRainAndMist, the mist thickens fogAmount), Wind (strength, direction, gust pattern from server time + seed; the
               server keeps the cloud shift in the clock; windGust the same in common.glsl – tree.vert/grass.vert,
               water.vert/water.frag (waterwaves.glsl), Ambience, GameAudio and clouds use the same wind)
               Players stay within ±1200 m (World::kPlayerLimit); slopes above ~42° cannot be walked (PlayerMovement);
               from chest depth one swims (isSwimming, from position + world – no network field; onGround stays true)
               PixelGround stores materials for 2D maps. The scene uses `ground L B W H [DETAIL [DENSITY]]`,
               `material FILE`, `materialtop FILE`, `materialhard`, `materialhits 2` and `groundrow COUNT MAT ...`.
               DENSITY sets the collision grid to 8 (default) or 16 pixels per metre. Doubling both dimensions
               and density preserves the footprint. WorldStore expands existing damage and cracks when loading
               an 8 px/m save at twice the resolution. Hard material stays intact. A two-hit material is cracked by the first
               blow and dug by the next. What is dug away and what is cracked are two bits per pixel in chunks of 64
               x 64 pixels with a revision each (PixelGround::dig: along a line with a radius - a passage, a shaft, a
               round hole; carve is the round one; uncarveAll brings the map's ground back). The rules of the side view collide with it pixel for pixel
               (MoveObstacles::ground: a step up to kLedgeLift 0.35 m, snapped down on the ground while not jumping,
               the head bumps). `match.ground_probe` queries that same live surface in metres (square overlap and
               highest surface below the centre across the same width). The frame output identifies a
               picture at that surface, or zero for bare ground. The screen probe has the same outputs.
               `match.ground_contact` (PixelGround::contact, API `ground_contact`) says where a circle lies in the
               ground: the direction from its middle to the ground inside it (the deeper a pixel the heavier, so it
               turns smoothly) and how deep its rim is there - a round body pressed against a wall.
               `match.step_ground_body` advances an upright box against the live mask on the server. GroundPhysics
               combines nearby runs of solid pixels into static boxes and lets Jolt integrate the moving body
               in the XY plane with continuous collision detection. Each call covers up to 0.1 s in substeps of
               at most 1/120 s. Supply the foot centre, velocity (up to 48 m/s per axis), half width (0.05–2 m),
               height (0.1–4 m), downward gravity (0–64 m/s²), restitution and friction. The rune keeps the returned
               position and velocity between calls and can save them. Bodies interact only with the ground.
               `match.step_ground_ball` (GroundPhysics::roll) does the same for a ball: its middle, radius (0.05-2 m),
               restitution and rolling resistance as a share of its weight. It rolls down slopes and off edges, up ramps,
               and lies still where the slope is gentler than about 1.4 times that share. It follows the smooth direction of
               PixelGround::contact, not boxes, so the stairs of the pixels do not stop it. It returns how hard it struck the
               ground and how far it turned.
               On a 2D map a Screen camera delegates
               composition to the screen rune. Its `screen.ground` draws the whole live ground at the chosen rectangle
               between other layers, with the wall of caves hidden (FlatLayer::HideWall). The optional `dug_tint`
               (RRGGBB) reveals and tints the wall where solid pixels were excavated. FlatGroundLook tags these
               separately so the original openings still show the background. The optional `material` selects
               one scene material's fill and top for all cells. Zero keeps each cell's original look. Hardness
               and hit counts always use the underlying materials. Side cameras keep FlatView.
               With a selected material and positive `fill_scale`, the screen samples its repeating RGB fill
               directly from the sprite atlas at DENSITY × DETAIL × fill_scale texels per metre. The first
               frame's alpha is height. `relief` scales its gradient. With `blend_tiles` the fill holds two
               equal-height variants one above the other. The shader mixes them in world space according
               to their heights. The top strip and printed pictures use the composed density. Printed
               pictures retain the server's cell coverage. With `cover_bases` a tall surface strip can
               grow across the supported foot of a picture and breaks at air or damage.
               Its first 12 collision rows grow above a ledge, up to 36 more blend into the surface below.
               The lip follows the local mean height across 13 columns and fades on steep walls.
               FlatGroundLook keeps coverage, stamped pictures and cracked cells in the dirty-row image.
               Where a ground in depth is what a picture shows, the image is let go (release(); FlatRenderer frees its
               texture and staging buffer with it): 192 MB on a 144 m map. It is composed anew - about 40 ms - the
               first time a picture has to show the painted ground after all (a rune that draws no body then), and
               from then on it stays. colorAt composes the 64 x 64 pixels around the asked one meanwhile; what was just
               dug is only noted in a match with a character that strikes the ground (attackDig).
               Its alpha values 160..255 blend from painted colour to atlas fill. The default scale of zero
               keeps the original pixel rendering. In mapped mode a screen can add a local light each frame.
               Set `light_x`, `light_y` and `light_radius` in world metres, `light_strength` from 0 to 8 and
               `light_color` as RRGGBB. Moving this light leaves the cached image and simulation untouched.
               Optional `daylight` from 0 to 1 enables a moving key on mapped ground. Set `sun_angle`
               in degrees from the left horizon (0) through the zenith (90) to the right horizon (180).
               The default negative daylight retains the fixed light. Supply the same daylight and the
               disc position to `screen.clouds` and `screen.water`. These nodes take seconds and screen
               offsets from the centre, with positive y down. Both accept `haze_tint` (RRGGBB, default
               white) for daylight. Cloud drift moves the banks, their finer
               octaves drift apart in time. Clouds and sea take their smooth noise from random numbers in a texture
               (`lattice` in flat.frag: a fourth layer behind the tiles of the waves, four values per read, FlatRenderer
               `seaNoise`), far cheaper than hashing and without seams.
               `swirl` of the clouds (0..1, for the night) turns banks into long bands that roll up around a few places
               (`rolledUp`), `stars` lets stars of two sizes twinkle behind them, `light_size` keeps the disc free of them.
               Colours of the hour are texts of one RRGGBB or of three, "NIGHT DUSK DAY", blended by the daylight
               (ScreenGraph.cpp `hourTone`): `lit_color` and `shade_color` of the clouds, `air_color` (what the sea
               fades into) and `sky_color` (what it mirrors from overhead) of the water. Empty ones are built in.
               Draw the clouds over a clear sky, then distant scenery and water. Draw water again with
               `front` after the playfield, before the HUD. Both passes share the horizon, waterline,
               camera x in metres, pixels per metre, time and lighting. Optional `wave_drift` is
               accumulated horizontal travel in metres (positive right). Supply it alongside `wind`
               (−1 to 1) on both passes. The water follows the drift slowly (0.3 of it) and
               wind magnitude raises its waves, to about three times their height in a calm. The sign says where they
               run: two trains, one to each side, as strong as each other in a calm, nearly only the one with the wind in a
               strong one (`SeaWaves::blow`). Gusts and toppling crests show the way too. Both default to zero. For a sea that is
               slower in a light wind let `time` pass more slowly (add it up yourself: never multiply a clock).
               `mist` (0 to 2) on the far pass hides the horizon: the water fades into the haze and the haze rises
               over what stands behind, at 1 up to 0.95 of the height from horizon to waterline. Above 1 the bank only
               grows, up over the hills and down over the water.
               The sea is one plane of water in true perspective (flat.frag `ocean`; the eye stands horizon-to-waterline / pixels per metre above it,
               `kSeaFocal` says how wide it looks; `seaPlace`: waves at the shore stay with the rock, far ones stand still like the horizon, so a zoom does not drag them along) with the waves of a real one: renderer/passes/SeaWaves adds up
               thousands of sine waves of a measured spectrum by an inverse Fourier transform on the CPU (about 0.7 ms per
               picture while water shows, once about 3 ms when the first 2D layer is drawn; it follows from time and wind alone, so every player sees the same). Three
               repeating tiles of 89, 23 and 5.3 m hold height, slopes and squeeze (FlatRenderer binding 4, RGBA16F
               with mipmaps, uploaded per frame). The shader looks for the wave a pixel meets (11 steps, 5 in the simple shader detail), mirrors the
               sky by the angle, lets light through thin crests and turns waves of less than about 2.6 pixels
               (`kSeaSoft`) into roughness (`seaLost`): drawn, they would weave a flickering pattern of tiny boxes. Sun and
               moon lay a broad path of lying strokes from the horizon to the viewer (`lightPath`), as wide as `light_size` and
               wider towards the viewer. Its pattern is that of the long waves drawn smaller, so it moves as slowly as the swell and does not blink; far away, where single waves are too small, it closes to an even shine. The waves
               are drawn out along the shore (`kSeaWide`), so no furrows run slanting through the picture.
               How rough, long, pointed and fast the waves are: the constants at the top of SeaWaves.cpp. What
               stands in the water comes from a small image of the ground (a quarter of the screen with mipmaps, binding 6,
               FlatRenderer `shrinkIsland`, flatisland.frag: from the picture of a ground in depth, or the painted one
               drawn small), read blurred as needed (`islandAt`): the mirror image of the island, its foot seen through
               the water, and where the shore is. `surf` (0 to 2) puts foam there: a rim that laps up the rock, heaps of
               foam at some stretches and at corners, lace and threads that drift off, now and then a low wave that
               breaks, a wet band above and from a wind of about 0.15 on spray. `cave_glow` (0 to 2) with `cave_color` lights
               the water where rock hangs over it.
               `veil` with `veil_color` is weather over the air and the sky it mirrors, the same in both passes: a veil
               drawn over the far water alone ends in a line at the waterline.
               The physics surface stays under game control. Each
               screen supports one pass of water of each kind. `shimmer` (0 to 2) on the front pass is the light
               the water throws upwards: soft moving patches on the ground up to 5 m above it
               (additive, `glow` in flat.frag).
               `screen.light` adds a light to the ground of this picture, in world metres (at most 64, more
               make two neighbours one). `along_x`, `along_y` make it a tube of light: one lamp as bright all along a line
               (FlatLight halfX/halfY; where walls hem it, lampReach holds 32 places along it to both sides). Under a roof of masonry it ends at the walls of its room, lights the models in that
               room alone and has no image on the water. A pixel asks only the lamps that reach it (lampGrid and lampCells
               in relief.glsl), so many small ones cost little, and many that overlap cost the most. The front water copies these lights and glitters with each,
               so call it between the ground and that pass.
               Pixels that a ground in depth will cover anyway are skipped in clouds and far water (`hidden`, binding 5:
               its picture is finished before this pass). The shader detail of the game (specialization constant 1,
               `kSimple`) sets the steps to the waves, how sharp far waves stay and the octaves of the clouds.
               `screen.scorch` marks a burnt place, before `screen.ground` and in every picture (at most 64; with a ground in
               depth a pixel asks only those of its cell, ReliefRenderer::sortScorched).
               FlatGroundLook chars its image there once, when a mark is new or gone, and composes only
               those areas anew; the ground itself and what is solid never change.
               `screen.fire` draws a fire (kind Fire): with an `image` the film of one, a sheet whose
               channels are brightness, heat and smoke (`filmedFlames`: two neighbouring pictures blended, each fire
               with another start, speed and side by its seed), else computed (`flames`: noise that rises,
               black body colours). Sparks and embers go on top of both. ScreenGraph cuts it
               into 8 upright strips with the height of the ground at their edges, so it follows a slope,
               thins out at a cliff and burns in front of a wall. Fires in a row are one draw call; there
               are at most two fire layers per picture, and each has one film. Light and fire are separate: a fire lights nothing
               by itself.
               `match.reset_ground` restores the base terrain during a match. Rules can follow it with cuts
               to generate another layout without resetting timers, player values or the rest of the scene.
               With a height (`match.reset_ground(144)`, API `reset_ground 144`) the ground reaches so many metres up from
               its lower edge from then on, at most 2304 pixels; without one it is as high as the map again. A match that
               needs a high ground pays for it, no other: the pixels of the map stay shared with the scene
               (PixelGround::setHeight, `cell` looks them up below the added rows of air), what grows are the bits of the
               chunks - 1 KB each -, the picture of the ground and the time to draw it once. The rows count from the top,
               so another height is another ground: all chunks begin with revision 0, and every GroundMsg carries the
               height and a number that counts these beginnings (`state`); a client that sees a new one starts from the
               map as well, one with an older number is late and ignored. Moments, kept grounds and ground.txt (line
               `rows`) know their height and bring it back; the number of the map (mapNumber) does not depend on it.
               `match.ground_size` and `screen.ground_size` say how large it is at the moment. A screen should ask
               when it draws the ground: values of the rules can arrive a picture earlier or later than the ground.
               `match.load_ground(SCENE)` puts the painted ground of another scene of the project there instead
               (PixelGround::take: its shape at the same places in metres - what it is made of says the map -, as a change of
               the match, so it is sent and saved like any other). See "Scenes as plans" below.
               `match.stamp_ground` fills or cuts an ellipse with optional seeded roughness. Filling normally
               restores dug material. Add `groundfill MATERIAL` after the scene's ground definition to allow
               the rules to build in empty space as well. A set bit in the chunk mask flips the original
               occupancy, so saved games and network updates carry additions and holes in the same format.
               Extending the right or top edge preserves saved positions relative to the bottom left.
               `match.outline_point` and `match.fill_outline` do the same with a closed line of up to 1024 points
               (PixelGround::outline): it swings through its points or has corners there, so cliffs overhang, horns
               end in a tip and caves have a roof - what ellipses cannot say. The points wait on the server until the
               line is filled or cut. `match.clear_crumbs` takes away what cutting left hanging in the air.
               Skins (world/GroundSkins.cpp): `match.skin_outline` gives the solid pixels in an outline another look (1 to 7, 0 is the
               rock of the map), `match.back_outline` and `match.carve_back` put a wall behind the ground and break holes into it. Both
               are one byte a pixel (PixelGround::skinByte: 3 bits skin, 4 bits wall behind, 1 bit arrangement of the stones) in
               chunks of their own that exist only where something was built, and never count for what is solid. On the wire
               they are more chunks: their indices follow those of the pixels (GroundMsg::Chunk::skins, packed by
               PixelGround::packSkins: runs, and only what differs from the row above), with revisions in the same table and the same requests - a late joiner, a lost
               packet, kept grounds and moments need nothing else. ground.txt has them as lines `skins`. Digging leaves the skin in the air: that
               is how everybody knows, also who joins later, that a wall was torn open there and shows its rubble. Cutting by an
               outline (`fill_outline(false)`) takes it away: a doorway with clean edges. A piece takes its look from the place it came
               from. API: `ground_at X Y`, `carve_back X Y [RADIUS]`.
               `match.loosen_ground` (PixelGround::loosen, world/GroundPieces.h) takes what hangs on nothing out of the ground as
               loose pieces (GroundPiece): a bit mask of its pixels, and how far it has moved in 256ths of a pixel, so that
               server, save and players have exactly the same place. It looks at all of the ground, 64 pixels at a time
               (PixelGround::Rows). A piece consists of layers (GroundLayer): pixels of the map and how far they have
               moved since. Boulders and pictures of materials follow the place in the map, so rock looks the same wherever it
               falls; when it is ground again its layers stay in the ground (`layers()`, at most 64) and only say how it looks
               there. A piece takes the printed pictures in it along. Put back unmoved the ground is as before, bit for bit.
               To the players a piece goes as GroundPiecesMsg (net/GroundSync.h): packed blocks in parts - a table of all
               pieces and layers per state, and a mask per number, runs that differ from the row above, about 3 bytes a row -
               and the places 30 times a second while something moves (they are not in the table: a state has one table, whenever its parts are sent). Every GroundMsg says which state of the pieces it belongs
               to: a player that does not have it yet keeps the message until then (at most 1 s), and once the pieces are there
               takes their pixels out of its ground (or puts them back) without waiting for the chunks. So the hole and the
               piece are always seen together, on a line that loses packets as well; what is missing is asked for after 60 ms
               (GroundRequestMsg::parts; at most 32 messages per player and tick answer it). In a chunk rows like the one above do not travel, and a quarter of a second after a
               change the revisions go out once more.
               `groundbrush COLUMNS ROWS CELL_WIDTH CELL_HEIGHT FILE` defines a sheet of up to 255 frames and 4096 pixels a side.
               Follow it with one `brushrow HEX` per image row from the top. Each lowercase hex digit
               describes four consecutive pixels, most significant bit first, padded with zeros on the right.
               Generate these bits from the sheet alpha so headless servers can stamp the same silhouette.
               `match.stamp_picture` fills this mask at a bottom centre and size in metres with an optional
               horizontal flip. Choose a frame counting from one in reading order. Place up to 80 pictures
               inside a ground with a fill material. Resetting the ground removes them. Saves and the first
               page of chunk revisions include the print positions. The ordinary collision bits control which
               pixels display the image, so holes appear immediately and stay open on rejoin.
               `match.remove_picture` takes a picture out again (PixelGround::removePrint). For that every picture remembers
               which pixels it brought and still owns (inks_, a bit each, only on the server; in the file lines `ink`
               with run lengths): one dug out or filled over since is no longer its own, one a later picture covers goes
               over to that. On the wire it is only another list of pictures and changed chunks.
               Grounds beyond a match (`match.keep_ground` ..., Server::keepGround; API `kept_ground`): places 0 to -15 are copies in
               memory, 1-64 are files of the project beside its kept values (kept/PROJECT/groundN.txt,
               WorldStore::saveKeptGround: the lines of ground.txt, before them the number of the map they fit -
               PixelGround::mapNumber, a hash of its pixels, place and fill -, after them a checksum). A file that is damaged,
               of another map or of something else is refused with a line in the log and nothing changes. Showing one
               is PixelGround::bringBack as for a moment.
               Moments of a match (Server::Moment, nodes "Keep this moment", "Show a kept moment", "Back to the present",
               "Forget a kept moment"; `match.keep_moment(1)` ... in scripts; API command `moment`): the server copies the
               ground, the variables saved with the match (LogicVm::storedValues) and its random numbers under a place
               1-4. Showing one puts them back - the rules can then play a scene again, step by step with the same
               result - while the present waits (with the variables kept for new worlds) until it is left; every save
               in between writes the present (forEachStored). On the wire a moment is nothing new: PixelGround::bringBack
               gives only the chunks that differ a new revision, they go out as after a crater. Moments are saved with the
               match (moment1.txt, moment1-ground.txt), a new match has none.
               DETAIL defaults to 1. Set it to 2 for two material texels per
               collision pixel on each axis. This changes fill and surface texture sampling only. Collision, digging,
               saved chunks and network revisions follow DENSITY. The renderer uploads only dirty rows if it has
               the preceding version of the texture. The server advertises chunk revisions
               on first input and every two seconds so a joining client can fetch changes made before it joined.
               Only the server digs: a blow of a figure with the rule `attack_dig` (SideRules::
               digStroke: standing a passage from the front of the body attack_dig m ahead, its bottom on the feet and
               a pixel higher than the body, so the figure walks through at once; crouching a shaft below the feet;
               SideRules::canStrike, Server::handleSideSwing), the node
               "Dig into the ground" (LogicFn::CarveGround), the API command `carve X Y [RADIUS]`. Sync by state,
               not by events: the chunks dug in a tick go to all at once, every 2 s the table of revisions (GroundMsg,
               300 a message; a chunk carries the rows of both bits that are not 0, at most 1100 B); a client asks for
               every chunk whose revision differs from its own (GroundRequestMsg, 32
               a message), so a late joiner and a lost packet heal the same way (about 0.3 KB/s per player for the
               table). The world folder keeps what was dug and cracked (ground.txt: lines `chunk` and `cracks`,
               WorldStore::saveGround/loadGround); a new
               match brings the ground back. The client composes the look (game/FlatView FlatGroundLook): the fill
               picture of a material repeated, its top picture on surfaces, an edge shaded by how open it is, cracks
               on a cracked pixel (a Voronoi pattern of the place: dark lines with a lit edge), a dark
               back wall behind caves and behind every dug pixel (texel alpha: 255 ground, 160 what grows over it, 96
               wall, 0 air); one ground texture of the size of the ground (FlatRenderer binding 3; 1664 x 384 RGBA =
               2.5 MB for the level "Pixelsprung Höhlen"), recomposed per chunk that changed (changedSince).
src/core/      Files: reading and listing the files of projects, packages and ground textures. Always use it for them (not
               std::ifstream or std::filesystem): a finished game has them in one file, game.pak, which mountPack lays over
               its folder; mountedContent() = the identity of what is in it. PackWriter writes it (editor/GameExport).
src/logic/     FinishedGame: a game.txt beside the program makes it the game of one project (docs/export.md) - read before
               anything else in main.cpp of the game and the server; it sets the name of the program and with it the
               folders of its saves and settings (core/System setProgramName, programDataDir, programConfigDir - never
               put "best3dgame" behind userDataDir() by hand). finishedGame() asks for it.
src/logic/     Visual logic and projects – what is developed in the editor without C++ (shared, b3d_common). Project:
               templates (AssetTemplate: assets with properties; base type "enemy" with health, damage, speed, ... in
               baseTypes(), plus custom properties only the logic reads; look as properties with PropertyDef::look:
               look (figure or brute), size (also body radius and height), width, antlers (brute), stoop (figure), colors (PropertyKind::Color, file "#RRGGBB") and
               model (PropertyKind::Model: text, .glb in the folder models of the project) -> MonsterStyle in
               MonsterDef, rules/Match.h; properties of the base type are stored by their key, PropertyDef::key,
               and displayed with their translated name), a game mode (GameMode: name and phases with kind =
               PhaseKind), runes (graphs with variables and rules, see below) and the map (Project::map = name of a scene, scene/Scene.h; empty = its
               landscape from the seed of the world). The landscape (Project::landscape, project.txt `landscape "NAME"`
               or none) is a template of the base type "landscape": the shape of the land (WorldSettings LandForm: rolling
               hills, dunes or a plain, their height and distance, steps with steep walls = table mountains, from
               where and how high the mountains around rise, 0 % = none; its standards are the green valley; Terrain
               computes it, Heightmap the mountains), mountains in the middle, lakes, rivers,
               pond, grass, density of plants and which grow, details on the ground, weather, minutes of day and night,
               fog banks and animals (world/Details.h), and what its ground looks like (GroundDef, see TerrainTextures
               under src/renderer). A scene made from a
               seed names one too (Scene::landscape, `terrain seed SEED NAME`); weather and day come from that of the
               project. A setting of the project (ProjectSetting) may set a value of any template: `setting NAME
               STANDARD "TEXT = NUMBER, ..." sets "TEMPLATE.field"` - Project::ofWorld puts the numbers chosen for a
               world into the templates (applySettings) before anything reads them; the clients get those templates
               with the content (net/Content), so both sides compute with the same. A chosen name that is no setting but
               "TEMPLATE.field" sets that value directly (tests: --setting "Tal.lakes=3"). LogicNodes: catalog of the nodes (events, flow, variables,
               match, players, enemies, structures, math, comparison, places) – large finished building blocks as in
               Overwatch Workshop/Halo Forge, not "code as boxes"; nodes and pins have a key for the file (NodeDef::key,
               PinDef::key, nodeExecOutputKeys) and a displayed name. LogicGraph: nodes, links, variables and the file
               format (pins by key). LogicProgram: compiler and execution – the graph is compiled into flat register
               bytecode when loading (like Blueprints: graph -> instructions -> bytecode; constants folded, math nodes
               before the action when needed, branches as jumps, loops and sequences as calls), LogicVm runs it per
               event (at most kLogicBudget instructions, at most kLogicDepth flows waiting for each other; the last
               flow of a "Sequence" does not wait, so long rows of steps cost no depth). An event that goes beyond is
               aborted, and the author reads which rune and which custom events were running
               (LogicVm::abortText): a screen rune as a notice; of rules in the server's log, the chat only says that
               it happened (a line there is short). Both once.
               Lists: a variable with more than one entry (LogicVariable::size, file "variable NAME number 0 list=9",
               at most kMaxListEntries; editor: "Entries"; a table starts with a value of its own per entry:
               LogicVariable::values, file "values=1,2,3", editor "Entries' values", the rest have the start value)
               occupies that many registers in a row; the nodes "Entry of a
               list" / "Set entry of a list" (NodeKind::GetEntry/SetEntry -> LogicOp::Entry/SetEntry with the first
               register and the count as operands, index from 1, outside the list 0 / nothing) read and write one,
               "Set variable" fills all. Outside the rules every entry is a value of its own named NAME[INDEX]
               (entryName, LogicVm::forEachValue, LogicProgram::value): saving, the values for a HUD (ScreenMsg), the
               API `logic`/`variable`, watching from the editor. A character rune has no lists (PlayerState::memory).
               Kinds of a variable: number, bool, text, player, place, vector (file word after the name). A place takes
               2 registers side by side (x, z), a vector 3 (pinSlots; LogicProgram::Variable::registers): "Set
               variable" and the pins of "Run a rune" move all of them (movePin); outside the rules they are the values
               NAME.x / NAME.z (entryName). A player, a place and a vector start empty (0), are no list, not saved and
               not shown; a player starts as -1 (nobody: player numbers count from 0), an enemy as 0 (enemies count
               from 1). A character rune has no places and vectors (PlayerState::memory carries one number per
               variable). An input of "Run a rune" of these kinds that is left open is empty in the rune. A list
               marked as a pin is a text input of "Run a rune" (partPins: inputs first, then the lists it gives back)
               naming a list of the caller: the compiler copies the entries in before the call and back after it
               (Project::graphOf renames the name when the caller's list is itself a pin, "RUNE:NAME").
               Performance: the rules of a match only run on an event and only on the server (ServerLogic.cpp) – never
               per frame; what runs per tick over many things (AI, pathfinding, combat) stays C++ and is triggered by
               the graph (node = LogicFn). New nodes: entry in LogicNodes.cpp, if needed LogicFn/LogicEvent +
               implementation in ServerLogic.cpp; offer nothing there that would have to run per frame.
               Four sides (NodeDomain, assignDomains in LogicNodes.cpp): Match = rules on the server, Camera = the
               graph of a camera rune (client, per frame), Character = the graph of a character rune (per simulation
               step of a player, server and prediction), Hud = the graph of a screen rune (client, per frame), Any = flow,
               variables, math, comparison, vectors, places; compileLogic(..., side) refuses nodes of another side
               (nodeDomainError), the editor only offers the fitting ones. Camera, character and HUD are the exceptions
               that run more often than on an event: each one small program (~10-20 instructions, a few microseconds;
               game/CameraGraph.h, rules/CharacterGraph.h, game/ScreenGraph.h) – new nodes for them must stay that cheap. PinType::Vector (x, y, z – three registers, pinSlots); math for it:
               sine/cosine, remainder, blend, noise (smooth random curve), approach (frame-rate independent following),
               vectors (make/split, add, scale, blend, "Move along the axes" of a view direction, direction from
               angles, angles to a point); evalLogicOp with up to kLogicOpInputs/kLogicOpOutputs values.
               The node "Formula" (math.formula, NodeKind::Formula, logic/LogicFormula.h): a line of arithmetic and
               comparisons in LogicNode::param ("a*a + b*b", "a > 0 and not b", min/max/clamp/if ...) in place of a
               tree of math nodes; its pins are the letters a..z it uses (a truth where it is used as one), the
               compiler emits the same LogicOps the math nodes would (emitFormula, its own registers between the
               steps; fixed parts folded while parsing). LogicGraph::setPinText keeps links and values at their letter.
               A custom event can take values and give some back: LogicNode::param of "Custom event" holds them as
               "x, y, who: player -> hits" (parseEventValues; editor: "Values"). The nodes that trigger it and
               "Give back" (NodeKind::GiveBack) carry the same text and get their pins from it;
               Project::refreshEvents keeps it the same, also in the runes that use this one, that it uses, or
               that are parts of the same rune. The values are
               registers of the event, not of a call: an event with values cannot trigger itself, also not by way
               of others (LogicProgram's checkEvents reports it), and what it gave back is copied into the
               outputs of the trigger right after the call.
               Runes (Rune in Project.h): all visual logic lives in runes – graphs with nodes, links and their own
               variables, in folders (projects/NAME/runes/FOLDER/NAME.rune, folders as directories, also empty ones;
               Project::runes/runeFolders, sortRunes; saving removes files and folders that no longer exist). The
               project names the runes every match runs (Project::projectRunes, project.txt "rune PATH" in order; the
               examples: "GameMode" = the rules of their game mode), a scene one more as its own (Scene::rune, line
               "rune PATH", like the level blueprint of Unreal) for when it is the map (Project::matchRunes).
               A rune is built from other runes of its kind in two ways. It uses them (Rune::uses, file line
               "use PATH", editor: inspector of the rune "Uses the runes"): their events run with it, "Trigger
               custom event" reaches their custom events, variables of the same name are shared - e.g. the rune
               "Menu" of an example, which its screen rune uses. Or it runs them as building blocks with values
               (node "Run a rune", NodeKind::RunRune, LogicNode::param = the path): the pins of that node are the
               variables the rune marks as input or output (LogicVariable::pin, file "in"/"out"; a variable can be
               a text now - a text, a color, the name of an image: the number of its text in the program, as a
               text pin has it), the flows "This rune is run" (NodeKind::RunEntry) of that rune run. A building
               block also hands flows back: each name of its nodes "Run an exit" (NodeKind::RunExit) is a flow
               output of the node that runs it (LogicGraph::execOutputs, file key "exit:NAME") - what a button
               does is the flow at the pin "Clicked" of "Entry". The compiler keeps a register per exit with the
               address of what is connected (LogicOp::Address before the entries are called, the value before
               is put back afterwards, so the flow at an exit may run the same rune again) and the exit calls
               it (LogicOp::CallAt; nothing connected = address 0, which returns). If the node has outputs,
               the address is that of a few instructions out of the way that first copy the outputs of the block
               into its pins and then jump on: the flow at an exit reads what the block says at that moment (the
               row that was clicked), not what it said the last time it ended. Both become
               one program: Project::graphOf merges the graphs (LogicGraph::merge: node numbers of the parts
               behind its own), names the entries after their rune and makes the pins of a rune its own
               variables "RUNE:NAME" (LogicVariable::owner - two building blocks may both have an input "x");
               the compiler turns "Run a rune" into moves into those variables, calls of the entries and moves
               out (LogicProgram.cpp) - no cost beyond that, the same on server, client and in the editor
               (compileRune, playStyles and screenStyle take the merged graph; the content carries it). While a
               graph is edited it knows the other runes as LogicGraph::parts (Project::refreshParts after loading
               and after every change; LogicGraph::setParts keeps links and fixed values at the pins of the same
               name when a rune gets or loses a pin or an exit); lines of a rune file that name pins of a rune read later wait in
               LogicGraph::pending. Packages: collections of building blocks a project uses (Project::packages,
               project.txt "use NAME"; Project::loadPackages loads them with the project, nothing of them is saved
               with it). Their runes are packageRunes, path "@NAME/PATH". Their templates (packages/NAME/templates.txt,
               types of their own too) stand in Project::templates behind those of the project, named
               "@NAME/TEMPLATE" - so catalogs, nodes, scripts, maps, settings ("@NAME/TEMPLATE.KEY") and the content for the
               clients (Project::matchTemplatesText) treat them like any other. Files (images/, models/, sounds/ of
               the package) are "@NAME/FILE" (projectFilePath, projectFile); the client keeps those it loads in a folder of
               that name in its cache. Inside a package its own things are named without the mark; loadPackages gives them
               the full names: properties of the kind Template, texts that name templates (PropertyDef::options of a
               Text says of which types: "Holz 4, Stein 3", "Eiche 7 | Fichte"), runes, files, pins of nodes, names in
               scripts. A new property whose text names templates needs these options, or renaming and packages do not
               know it. Stand-in: a template of the project with the line `replaces "@NAME/TEMPLATE"`
               (AssetTemplate::replaces, theirs) has every value it does not say itself from the one of the package; its
               file holds only what differs. That one leaves the list, and whoever names it - the project, its maps
               (Project::takeStandIns), the package itself - means the stand-in. Names of a package that are not there
               (Project::missingTemplates) are told at the start of a match and in the editor. What players see
               is without the mark (shownName, core/Text.h). Editor (project page, Editor::drawPackages): every
               package there is (Project::installedPackages) with a checkbox, the runes and templates of those in use with
               "Open" (a tab like any rune: changes to a package with a folder are written by
               Project::savePackages when the project is saved - packageRuneTexts remembers the files as
               loaded -, the built-in one cannot be changed; a template of a package is only shown) and "Make it my
               own" (Editor::takePackageRune: a copy in the project that its runes use from then on;
               Editor::takePackageTemplate: a stand-in), and "New package" from the runes and templates of a
               folder of the project with the files they name (Project::writePackage: what they use among themselves becomes
               neighbours). A new empty project uses "Standard" and has a screen rune that uses its menu. A package is no project and a project
               never uses another project: a package has its own place (packagesDir(): the folder "packages"
               beside the projects, NAME/runes, templates.txt, images, models, sounds, lang) or is built in - "Natur"
               (assets/packages/natur, tools/plant_templates.py, Project::builtinNature: four trees and a bush that cannot be felled
               - that and what it gives is a rule of a project, see the stand-ins of Verteidigung - and the
               landscapes "Tal" and "Hügelland"; the examples share them) and "Standard"
               (assets/packages/standard, Project::builtinStandard): the plain menu and
               the building blocks all menus are made of ("Entry" = a button with the exit "Clicked", "DisplayOptions",
               "GraphicsOptions", "Connection").
               Language files of a project (folder "lang", CODE.txt with lines "English" = "Translation";
               Project::languages, those of the packages behind its own) say what the texts of its screen rune
               are called – Project::screenStyle puts those the graph draws into ScreenStyle::translations
               (content lines "say CODE ENGLISH TEXT"). This includes the label and options of a project
               setting referenced by the title screen as `world:NAME`. The client translates these texts when
               drawing. Use `screen.language` with a language code for pictures or animations that depend on
               the player's language. Switching languages does not require reloading a graph.

               The server compiles them one after the other, each with the texts of those before (compileLogic texts: the
               same numbers for timer and volume names in all programs, Server::logicTexts_), and runs one LogicVm per
               rune (Server::logics_, logicRunes_): every event goes to all, variables of all are saved and in the API
               `logic` ("runes", "map_rune")/`variable`; log "Rune ... [of the map]". A rune with errors or one that is
               named and missing does not run, the rest of the project does – no example ever takes the place of a
               project: one that is missing or unreadable runs as an empty one (Project::empty, Project::problem), and
               every player who joins is told in the chat (Server::projectProblems_). Runes stay
               on the server. Older projects had the graph in mode.txt: Project::load makes it the rune "GameMode" of
               the project, saving removes mode.txt (phases and game mode name are in project.txt now).
               Own types of templates (Project::types, TemplateType: a weapon, a vehicle): which fields its templates
               have, saved in front of them in templates.txt. Runes of every side read templates with the nodes of the
               category "Templates" (NodeKind::Table): the compiler puts the values into registers (LogicGraph::templates),
               so a client needs nothing but the templates.txt it gets anyway. Editor: EditorTypes.cpp (table, fields,
               the list of the templates grouped by type with its menus). A number field may name the list its value is
               a weight in (PropertyDef::share, `share "Crates"`): the fields of all types with that list count together,
               and the editor lists them on one page with the share of each (drawShares). Another number field is shown there
               too, in a column of its own, when it is `listed` (PropertyDef::listed): how many of it. Right behind a field
               that names a template it counts for that one and gets a row below the entry. An option of a choice may have
               a color (PropertyOption::color), shown in the table and there, where it can be changed too.
               The tab of a script: EditorScript.cpp (compiles, mistakes, list of events and functions, find and
               replace, the strip that names an error of a running match) around editor/ui/CodeEdit (lines, colors,
               keys, bracket pairs, undo of its own; Ui::editArea gives it the keyboard). EditorScriptNames.cpp:
               suggestions while typing, where a name was made, lists of functions and scripts. At the left of the text
               stand all runes and scripts in their folders (Editor::drawScriptList; red: with mistakes, runeErrors_
               from compileProject and what a running match reported). What it knows of
               names comes from logic/ScriptIndex (no window, tools/test_script.cpp): the outline of every script, read
               with the parser of Luau that goes on behind mistakes, follows `use` and other names for a thing across
               files. A key press reads only the script that is open (1 ms for 1000 lines); compiling waits half a
               second after the last key.
               Searching the project (EditorSearch.cpp, Ctrl+Shift+F, in every tab): a panel along the lower edge -
               contentBottom ends above it, so no workspace has to know of it - lists every place of a text in scripts
               (ScriptIndex::search), values and names of templates, fields of types and nodes and variables of runes,
               looked up anew when the project has changed (projectRevision_). goToHit leads there, F4 and Shift+F4 go
               on in any tab. It replaces in scripts and texts of templates only, as one step of undo; names have their
               own renaming, which follows their uses. Its fields are TextEdits of its own: Ui counts the fields of a
               frame, they would change with the tab. While it has the keyboard the workspace gets an input without
               keys (hideInputOfSearch).
               Files: userDataDir()/best3dgame/projects/NAME/{project.txt, templates.txt, runes/}; the example
               "Verteidigung" (assets/projects/verteidigung = the former C++ flow as a graph) lies as every example in the folder
               `examples` beside the programs (cmake/ProgramFiles.cmake copies assets/projects there; exampleProjects()
               lists what is there, the code names none) and applies as long as no project of the same name lies in the user's folder;
               likewise the second example "Sprunglauf" (assets/projects/sprunglauf: jump and run in side view –
               its runes "Character" and "SideCamera", rules/PlayStyle.h; they go to the clients as ContentPack::rules) and
               "Pixelsprung" (assets/projects/pixelsprung: a jump and run in 2D - its map is a map in 2D, Scene::flat;
               its folder "images" holds the PNGs tools/pixel_art.py paints: tiles in variants, decorations, three
               backdrops). An example nobody has saved yet reads its images, models and sounds from its own folder
               (Project::exampleDir, projectFilePath); projectImage/projectImageNames know both places - the server's
               content, the title screen and the editor use them, and Project::save copies the files into a project
               made from the example (a file already there stays).
               Saving (Project::save, also the runes of packages) changes only the lines of what was changed, so a diff
               shows at once what that was (SavedText.h, keepWritten): comments, blank lines, order, spelling, values left
               to the standard and the line ends of a file stay, a file without a change is not written. What the files on
               the disk say is read and written in the form of the program and compared with the project line by line, a
               line being known by its key (a property: its template and its name); the differences go into the lines of
               the file. The result is read again and must say what the project says, otherwise that file is written in the
               form of the program (the log says so: "is written anew"). A new keyword of a format that may stand more than
               once needs an entry in the tables of SavedText.cpp (what its key is), a new kind of file a Format. A new
               template writes only what differs from the standards of its type.
               Scripts (Script.h, for users docs/scripts.md): a logic rune may be a text in Luau instead of a graph -
               Rune::script, file NAME.luau beside the .rune files, one name space (both of one name: Project::load
               fails). Project::compileRune makes a LogicProgram of either, so server, saving, API and tests know no
               difference: compileScript parses it, checks names, functions and fixed names of the project in the
               syntax tree, gives its texts their numbers and runs its top once without a game to learn its
               variables, rules and functions. The variables become registers through compileLogic like those of a
               graph (globals of the script by __index/__newindex, lists as an object), every rule an entry with
               Entry::script. LogicVm holds the state (ScriptState, one Luau VM per program; load, resetVariables and
               a copy begin a new one, so locals never outlive a match). The functions are made from nodeCatalog
               (ScriptApi::callNode: pins to values, LogicHost::logicCall) - a new node is a function at once.
               Runes call scripts by NodeKind::CallScript (LogicOp::CallScript -> LogicHost::beginScript finds the running
               LogicVm -> callFunction; its pins are a RunePart "SCRIPT#FUNCTION" from Project::refreshParts), scripts
               call runes by call(): their graphs are compiled into the program of the script (Project::graphOf,
               LogicProgram::parts). LogicSteps counts the steps of one event across all of them. Sandbox: no
               system libraries, everything read-only, steps counted by the interrupt of Luau (after the end every
               call and every write fails, so pcall gains nothing), own allocator with a limit. Several scripts and runes are one program where they use each other (Rune::uses, use "PATH";
               Project::graphOf collects the graphs and the scripts, compileScript takes a ScriptSet): one Luau state
               with a chunk per script, one set of variables, trigger() and "Trigger custom event" across the border
               (LogicProgram::events for the scripts, LogicScripts for the compiler of the graph).
               Screens (first line "--!screen", scriptHead, Rune::readHead: kind Screen): ScreenStyle::scripts goes to the
               clients as text lines of play.txt, ScreenGraph::load compiles them there. A button of a script is told by
               the hash of the lines that lead to it (LogicVm::callPlace -> ScriptState::callPlace) where a graph has the
               place of its node; button names, images and texts to translate are all texts of the source (scriptTexts).
               Runes that belong to something (server/ServerRunes.cpp, Server::LogicScope): the rune of one object
               of the map (SceneEntity::rune, scene line "logic ID PATH": one program per object with its own
               variables and timers; it only hears the object events of its own object, an empty pin "Object" means it;
               "New match begins" runs for it at every start of the map because objects are not saved) and the
               behavior rune of templates (property "behavior", PropertyKind::Rune: it only hears the enemy events of
               their enemies). Enemy events: appears, notices a player, loses the players, is hit, thinks (twice per s
               per enemy, only fired if a rule asks: wantsThink_), arrives; orders (Monster::Order: go to, pursue,
               flee, attack a structure, stay, as usual = guard the spot it appeared at – the movement stays C++ in
               updateMonsters), "Enemy shoots",
               remember/remembered (four numbers per enemy). Abilities: event "Player triggers an action" (a key of
               the character), values per player by name (Client::values -> ScreenMsg), push, teleport, item count/take,
               projectiles (Server::Projectile: straight, hurt the first enemy or player, event "Projectile lands";
               one a player shot also ends at the first other player if a rule asks for "Projectile hits a player" –
               wantsProjectileHit_, it does not hurt by itself; from a vehicle it starts at the front and follows the
               ground and the roads, Projectile::grounded; ProjectilesMsg, the client draws them as flames or bullets;
               it also carries the shots fired and the projectiles ended (shotNotes_/endNotes_, each sent kNoteSends
               times): the client flashes at the muzzle of the shooter's gun (models/PlayerModel muzzle,
               Game::muzzles_) and draws a bullet from there onto its real way from the eyes (Game::Tracer), sparks
               where it hit). The existing end byte distinguishes range, ordinary hits, fixed map collisions and
               terrain. For bullets only, effects/BulletHoles resolves the last part of the ray against the
               visible mesh. Fixed placements share positions and indexed triangles per model. The particle
               pipeline draws the last 192 surface marks per client against the opaque depth before water,
               glass and fog. The marks have no collision and are cleared on loading the next map.
               Other actions include hurting enemies around a place and hurting a player (Server::hurtPlayer:
               Vitality::lastAttacker - the client reddens the edge of the screen on the side of the attacker, and
               "Player was defeated" names who did it, firePlayerDefeated).
               Computer players (Server::setBots/updateBots, Client::bot; node "Set computer players" with count,
               character and strength, server API `bots`): they take player slots – Server::clients_ has
               kMaxBots slots beyond the humans allowed, so a game alone has them too –, have no connection and no
               save state (Client::connected() = a human), but are players for the rules: "Player joined", values,
               volumes, pickups, powers, the actions of their character (pressed now and then, sooner with a vehicle
               right in front). They drive (rules/DriveAi.h) or, on foot, go for the players they may hurt (on another side) and else stand; they leave
               with the last human. More nodes for such matches: "Rank of the player" (by a value among all players),
               "Way along the road" (share of the road of the map: a lap), "Speed of the player", "Player has the
               power" / "Take power", "Player is a computer player", "Message about a player" ({name}), the figure
               choice: event "Player chose a figure" (Client::chosen, set by the action ChooseFigure – also the same
               figure again), "Player has chosen a figure" and "All players have chosen a figure" (+ how many still
               choose; computer players and characters without a choice count as chosen: Server::hasChosen); for HUD and
               camera runes "Own movement" (a speedometer) and "Own power" / "Figure has the power". World: time of day,
               clock, clouds, wind, events day/night begins, "Play sound" (SignalMsg::Kind::Sound, GameAudio::named:
               project and built-in sounds by file name). For a named project sound, clients prefer
               `sounds/NAME.CODE.wav` for their current language and fall back to `sounds/NAME.wav`.
               Include the base file with every localized cue. The server sends the same cue name to all
               players. Screen music runs locally without server events and uses the exact name in the graph.
               Characters and cameras: runes of the kinds Character/Camera (RuneKind; file "rune 1 character" with
               lines "movement side", "figure choice", "speed", "jump", "rule KEY VALUE" / "rune 1 camera" with "view
               third", "distance", "height", "lead", "fov", "pixels"). Project::characterRune/cameraRune = the default (project.txt
               "character PATH", "camera PATH"), Scene::character/camera that of a map; Project::playStyles builds the
               table of the match (PlayStyles: [0] = the default, then every rune of the kind). Older projects with
               "play side" become the runes "Character" and "SideCamera" when loading (migratePlayStyle).
               Items, recipes, gathering spots: templates too (base types "item", "recipe", "gather"; there is no list
               of systems a project switches on – what a match has follows from its templates). Items (rules/
               Equipment.h): Project::itemCatalogOf builds the ItemCatalog of a match – ItemId = place among the
               item templates + 1; an ItemDef has the look (ItemLook: one of the built-in models and icons, which
               also decides where it is worn), colors, values, what it can do in the hand (work, mine, light; the
               looks crowbar, pistol, rifle and flashlight are held forward - models/PlayerModel heldForward, a gun
               aims level and kicks on a blow -, and one of them with light shines where its holder looks instead of
               burning: shinesAhead, a point light along the view that Game::lampReach stops at the first wall or
               the ground, effects/TorchFire addLampLight; the beam reaches the others through the view of a remote
               player),
               whether it is a resource (it lies in the pouch: the first kPouchSlots such items). Every thread names the catalog it computes with (useItems; findItem, addItem ... read it):
               the server the one of its project (Server::items_, set in loadProject and at the start of run – the
               server inside the game runs in its own thread), the game the one from the content of its server
               (Game::items_), and without one – a landscape alone, the menus – none (the engine has no table of
               items). An item also says what a new player has of it (ItemDef::start: worn, quick bar, bag -
               starterInventory reads the catalog, so one project starts empty and another equipped without a
               special case), its place in the pouch (pouchPlace) and whether its name and description are
               English texts to translate (translated: a language file of the game knows them). Save states name
               items by their names (WorldStore players: "items=", "pouch="); older ones named the items of the
               former free play by number - those start with an empty bag. Recipes (rules/Crafting.h, Project::recipesOf: result, count, up to six
               ingredients, station = StructureDef::station of a structure nearby, empty = by hand; action Craft =
               place among the recipe templates). Gathering spots (rules/Resources.h, Project::gatherDefsOf ->
               GatherDef, index = number of the template): look, item, amount per pick or blow, mined with a tool or
               picked up by hand, blows it holds, regrowth, and where a landscape from the seed has them (GatherSpread
               – scattered, under plants, rocky patches, veins, at the shore; generateResources; a map places them as the asset "gather" with a template). An older project that
               named the features gathering or crafting gets these templates when loaded (Project.cpp addOldItems,
               addOldGathering, addOldRecipes), and project.txt keeps an empty line "features" that tells a project
               of today from one of then. A match always is in one of its phases: a new match enters the first before
               "New match begins" runs.
               Structures (rules/Structure.h, server/ServerStructures.cpp): what stands in a match. A template of the
               base type "structure" says everything about one (Project::structureDefs -> StructureDef, index = number
               of the template like MonsterDef; properties of the kinds Choice, Flag and Text besides numbers:
               PropertyKind): health – 0 = cannot be hurt –, foot radius, height, look (StructureLook: a built-in
               model – crystal on a stone base, wooden floor, walls, door, palisade, workbench, bed – or a .glb, size,
               glow color); where it stands (StructureGrid: free with any direction, or in the 2 m grid on a cell or
               an edge, quarter turns); its collision box (in the grid a BoxCollider for everyone – a door lets
               players through – that the paths of the enemies know, free a TurnedBox only for players:
               appendStructureColliders, the same on server and client); whether players place it (placeable, cost,
               limit per match and per player, refund = the share of the cost tearing it down gives back), whether its owner starts at it (spawn) and can lie in it (rest), and
               what it serves as (station: the recipes of the engine ask for "workbench"). Project::structurePreset
               gives the values that fit a built-in look (the editor: "Use the values that fit this look").
               An instance gets into the match by a rule ("Place structure": template, place, name – one that has
               the name moves and keeps its health), by the map (scene asset "structure", AssetKind::Structure,
               SceneEntity::templateName, Scene::structures; Server::placeMapStructures at every new match – what
               players built stays, Structure::built) or by a player: the build mode of the game (Game::
               updateBuilding – the templates with "placeable" in their order, a preview, structureInFront; actions
               PlaceStructure / RemoveStructure) or the node "Let the player place a structure"
               (Server::buildStructure: near the player, the spot – structureSpotProblem, the same on client and
               server: ground, area, tree, nothing else there, nobody in the way, limits –, the cost from the bag;
               one more than "per_player" replaces the oldest of the player, replacedStructure; events "Player places
               a structure" / "Player tears down a structure"). One limited per player belongs to who placed it
               (Structure::ownerKey, for the clients StructureView::owner). The rules know one by its name (text
               pins, like volumes; those players build have none). Enemies do nothing to them by themselves: an
               enemy without an order guards the spot it appeared at (Monster::home); with the order "attack a
               structure" (Monster::Order::Attack, orderStructure) it marches there along a flow field of its own
               (Server::flowTo: one FlowField per structure under attack, built when first asked, anew when
               structures change) and strikes with the "structure_damage" of its template; a structure in the grid
               that blocks its way it strikes with one and a half times its damage (strikeBlocker). Events "Structure
               is hit" (name, health, enemy) and "Structure is destroyed" (name, place) – after the rules ran, what
               has no health left is removed (Server::sweepStructures in runLogic). At most kMaxStructures (640); all
               go to the clients as StructuresMsg on a change and every 2 s, in parts with a revision (one in the
               grid 10 B: its cell, one that stands free 19 B), saved in match.txt (structureN=..., with owner and
               "built"). The clients draw them from the templates of the content (game/SceneObjects appendStructure):
               the building pieces in the fixed mesh of the game (structureIsStatic, Game::uploadBuildingMesh –
               uploaded anew only when one is added, removed or visibly worn), the others per frame (MatchView),
               with a health bar while damaged and a mark on the minimap for those that stand free. Lying in one:
               action LieDown (the key "Use" next to it), PlayerState::lying – simulatePlayer keeps still,
               walking/jumping = standUpFromBed, a hit wakes up (server wakeUp), healing by StructureDef::rest right
               away (Client::restRegen). The start place (Server::start_, nodes "Start place" / "Set start place",
               defaultStart in rules/Match): where players start who have no spawn point of the map and no
               structure of their own to start at (Server::ownSpawn).
               The nexus of "Verteidigung" is the structure "Nexus" of its template "Nexus": its rules place it at
               the start place ("Nexus aufstellen", unless the map brought one of that name), give every enemy that
               appears and is no guard the order to attack it, copy its health into the variable "Nexus" for the HUD
               rune, warn once at 30, end the match when it is destroyed, and move it once in the phase Aufbau on the
               action "Nexus versetzen" (N) of the character, 3 m in front of the player (then that is the start
               place). Its walls, floor, door, palisade and workbench are templates players place, its bed too
               (one per player, the owner starts at it, lying in it heals); the action "Bett" (B) of the character
               lets the player place it ("Let the player place a structure"), and the rules keep the value "Bett" of
               every player (how many they own) for the hint of the screen rune.
               Settings of a world (Project::settings, ProjectSetting: a name, options = a text for the player and
               the number the rules get, the standard): what a project lets the creator of a world choose. The
               server resolves them when the project loads (Server::resolveSettings -> settingValues_: the number
               saved with the world, else the standard), the node "Setting of the world" (pin of the kind
               PinType::Setting – a name, compiled to its index) reads them, the server API `setting` lists and
               changes them (WorldStore::saveMatchSettings). A copy a player saved by hand (match.save_copy, server API
               save_copy, Server::saveCopy) is a world with "copy=1" in world.txt: playing it makes a new one from it. The example "Verteidigung" has "Runden",
               "Schwierigkeit" and "Vorbereitung"; its rules scale the waves with them. Nothing in the engine reads
               a setting by its name.
               Rounds and the vote are no engine code: the example "Verteidigung" counts its rounds in variables of
               its rune GameMode shown "for a screen rune" (Runde, Runden, Phase, Bereite, Spieler), the vote is the
               action "Bereit" (V) of its character "Verteidiger" – the rules flip the value "Bereit" of the player
               and trigger the custom event "Alle bereit" when all have it (checked on the key, once per second while
               the vote runs, when a player joins) –, the messages of the phases are "Message to everyone", and its
               screen rune "Hud" draws the box at the top (round, phase, clock, vote, bar of the nexus), victory and
               defeat. tools/defense_rules.py writes the rune Hud and the lower part of GameMode (nodes from 83, also
               the rules of the nexus; the
               upper part is written by hand – the test recipes name its nodes 18, 26, 36). The server API `phase`
               acts as if the time of the phase were up (Aufbau has a rule for it). The debug page of its menu
               (Menu.rune page 4, tools/menu_rules.py: rows "press") draws buttons "debug" 1..4; GameMode hears them
               ("Player pressed a button"): 1 "End the phase now" (match.end_phase: the event "Time of the phase is
               up", queued), 2 "Remove all enemies", 3 "Start a new match" (match.restart: Server::resetMatch after
               the pass of the rules, restartRequested_ – it runs the rules itself), 4 50 of each of its resources.
               The debug panel of the engine (F2) has nothing of a match: only what the world has (Game::drawDebugPanel
               – sky, weather, water, picture, flying in a world in 3D; NPCs, coordinates, collision in any world).
               World -> project: world.txt "project" (WorldStore::project, --project, "New world": project, name, the seed if it makes
               the landscape of the project, and all settings of the project). Clients do not need the
               files (unless the project says "content installed"): everyone loads templates and map from the server
               when connecting (net/Content, with the name of the landscape shown: Project::groundLandscape,
               Game::monsterDefs_); the rules stay on the server. Model files of a project also serve gathering
               spots (GatherDef::model) and items held in the hand (ItemDef::model: models/PlayerModel addTool puts
               an instance at the hand, ModelInstance::turn); icons of items and what figures wear are the built-in
               looks. Open: skeleton animation
               for custom models (rigid so far), behavior in the side view (enemies patrol there, and strike when their template says so),
               switching the HUD per player. Items are named in the logic by the name of their template.
src/rules/     Vitals: health, healing, stamina, the bare hand, knockback, the time until one comes back and what a point
               of an item's attribute is worth are numbers of the character (Combat.h VitalRules, lines "vital KEY
               VALUE" of its rune, only those that differ from the standard) - of the character and not of the project,
               because a tank and a scout differ in one match; a project with one character sets them once. Server
               and prediction read them from the content (MoveObstacles::vitals); stamina in tenths, rates that are
               not whole per step are spread by the number of the step (PlayerCommand::sequence). How long a pickup it
               took stays away is one of them too (spring_back, box_back). How it walks in 3D beyond speed, jump and
               stamina says PlayerMovement.h WalkRules (lines "rule KEY VALUE" of a character with free movement, only
               what differs: sprint, swim, wading, acceleration, gravity, step_height; MoveObstacles::walk).
               PlayStyle (how a player plays: CharacterStyle = movement free, jump and run or drive (a vehicle:
               DriveRules, driveStep in PlayerMovement.cpp – gas, brake, steering by speed, grip and drift, bouncing
               off walls; MoveObstacles::drive. A vehicle collides with the outline of its body, not a circle
               (PlayerMovement.h VehicleOutline: a box along its heading with rounded corners, from the rules
               body_radius = half its width and body_length): against other vehicles exactly (outlinesOverlap – out
               the shortest way, sideways or back), against everything fixed at circles of its half width along the
               body (resolveVehicle: front, middle, rear; on a ramp each at the height of the deck there), pickups
               and projectiles by outlineDistance. Other vehicles are MoveObstacles::vehicles –
               VehicleBody with heading, size, mass and motion: bumpVehicles exchanges motion along the way out
               (rules "mass", "bump"), the own share at once, the other's share as a VehicleHit the server applies to
               the shoved one (Server::applyVehicleHits; its client glides there with the correction); the client
               collides with the others where they are on the server now – and shows them there: RemotePlayers
               moves a vehicle on from its interpolated state by its motion and turning over 100 ms + ping
               (Game::remoteLead), so the model is what one collides with (at 108 km/h the past is 3 m behind)),
               figure (also kFigureCar and the karts kFigureKart + driver: vehicleRules), factors on
               speed and jump, SideRules, up to 32 character actions (kMaxCharacterActions) and a graph. Each CharacterAction has a name
               and default keys ("action NAME KEY [KEY2 [PAD]]", after them optionally when computer players press it: "near M",
               "hurt SHARE", "sometimes S" - CharacterAction::bot, Server::pressBotActions). PlayerCommand::actions and PlayerState::actionsHeld
               carry one bit per action (ActionBits; a snapshot sends the held ones in as many bytes as they need). The rules use action names and players choose their keys in the controls
               menu (game/Bindings). CameraStyle = first person, third person, from the side with
               distance, height, lead, view angle and a graph, or "Only the screen (2D)" (CameraView::Screen: no picture
               of the world at all – Game::screenView skips building it, appendPlayingScene, and the renderer only
               clears the image and draws the overlay, FrameData::screenOnly; the figure stays unseen in the world);
               ScreenStyle = the screen rune of the project (graph, "fits": it scales itself to the window, "pointer": the mouse is an absolute
               pointer while playing instead of turning the view – Window::setMousePointer, Input::isPointer, its clicks
               then belong to the buttons of the HUD, not to blows or building); PlayStyles = the table of a match,
               text for the content.
               CharacterGraph (CharacterGraphs, a MoveScript: simulatePlayer calls MoveObstacles::script at the start
               of every step – events "Every step" and "Action pressed", nodes read keys, movement, stamina and tune
               the step (StepTuning: speed, jump, gravity, jump now) or push. Server and prediction run the same
               program on the same state: the variables of the rune are PlayerState::memory (at most
               kCharacterMemory numbers, in the snapshot only those not 0), "pressed" compares with
               PlayerState::actionsHeld, a random number follows from the number of the command. One instance per
               thread: Server::characterGraphs_, Game::characterGraphs_.) PlayerState::character
               and ::camera are the numbers in it – they go with the snapshot, the server keeps them per client
               (Server::Client::character, applyStyle copies them into the state every tick and before the snapshot,
               since a spawn replaces the state); obstaclesFor gives simulatePlayer the player's own side rules,
               speedFactor and jumpFactor. The match itself (spawn without a player, patrolling enemies) follows the
               default character: Server::sideRules(); per player sideOf, startSpawn(&client). Logic: "Set character",
               "Set camera" (Server::setCharacter: into the play plane, a jump for the others), server API
               `character`, `camera`. Client: Game::ownCharacter/ownCamera, Player::setStyle; camera by
               CameraView: first person, Game::thirdPersonCamera (behind along the view, above the terrain, `shoulder` m to
               the side; stops 0.3 m before walls, shapes and free structures: firstObstacleAlong in PlayerMovement;
               with a shoulder the view turns in a little, so the crosshair and the eyes of the figure meet 25 m ahead -
               kAimMeets -, and what the figure shoots along its view lands under the crosshair),
               Game::sideCamera; the own figure is drawn as soon as the camera is not first person or the graph moved
               it away from the eyes (ownBodyShown). The camera is free beyond these views: CameraStyle::graph (the
               graph of the camera rune, sent with the content) runs before every picture – game/CameraGraph.h
               CameraGraphs (a LogicHost on the client): event "Every frame" (seconds, time), values "Camera of the
               view" (what the view above gives), position/view/movement/health of the figure, action "Set camera"
               (position, yaw, pitch, roll, view angle; Camera::roll, values clamped and never NaN), own variables as
               state. The rules of the match reach it with "Signal to the camera" (Server::sendSignal -> SignalMsg,
               repeated with five snapshots, numbers ascending so each counts once -> Game::onSignals -> event "Signal
               arrives"): shake after a hit, zoom, a camera on rails are graphs of the project, not engine code),
               SideScroller (jump and run as in 2D games. SideRules = rules of the movement, in a character rune ("rule
               KEY VALUE", table sideFields(), lane_z = the play plane); PlayRules only for older project.txt files;
               simulatePlayer computes with them as soon as MoveObstacles::side is set (PlayerMovement.cpp sideStep):
               only in the plane z = laneZ, keys left/right/jump/down; fixed acceleration and braking, jump from height and
               duration, variable height (releasing cuts it), half gravity at the apex, stronger when falling, coyote
               time, jump buffer, corner correction and lifting up at edges; crouching (the key down on the ground,
               kButtonDown from the binding "back"; flag kSideCrouched): the body crouch_height high, crawl_speed at
               most, up again only where the whole body has room - under a low ceiling it stays down, and it cannot
               jump there (sideBodyHeight: the server's touch of enemies and pickups too; the 3D figure bends its
               knees, PlayerAnimation::crouch); a blow ahead (key "attack", J or the left mouse button; rules attack_damage,
               attack_reach, attack_seconds, attack_push; 0 damage = none): PlayerAction::Kind::Swing, the server hits
               every enemy in front within reach (Server::handleSideSwing, not while crouching), pushes it back
               attack_push m (a speed its braking stops there; no patrol for 0.3 s, Monster::pushedUntil - also one it
               defeated slides) and counts it in the blows (chops) - every client shows it as the state "attack" (2D)
               or the swing of the 3D figure; boxes
               (BoxCollider = blocks of the map)
               carry you from above, other figures do not push. Counters and flags for it are in PlayerState
               (airTicks, jumpBuffer, sideFlags, powers – they go with the snapshot, otherwise the prediction would
               deviate). Server (ServerMatch.cpp updateSideGame/updateSideMonster): enemies patrol (turn around at
               edges and walls; a template with "Strikes in 2D" stops, turns to a player ahead within its reach and
               winds up - kMonsterStrikeAt later every player still ahead within reach is hit, sideStrikeStart/Land),
               from above you defeat them and bounce off (falling, with the feet above its lower half at the last check -
               Client::sideFeetY: a fast fall crosses the top of an enemy between two ticks; rules stomp 0 = no such
               thing, stomp_bounce = share of the take-off speed), otherwise they hit on contact (then touch_protection s
               without another hit); pickups
               (Scene::pickups, MatchState::pickupsTaken, come back after VitalRules::springSeconds / boxSeconds of the
               character that took them); the goal of a level is a
               volume of its map (the example: "Ziel", around a crystal that is only a model).
               What follows from it is up to the graph: events "Player fell off" (event.player_fell, below
               SideRules::abyss), "Player enters a volume" (event.volume_entered), "Player picks something up"
               (event.picked_up); nodes "Put player at the start" (player.to_start), "Defeat player" (player.defeat),
               "Give power"/"Take powers"
               (kPowerDoubleJump), "Hurt player" (player.hurt). Client: Game::sideView() (the own character plays
               jump and run) – keys A/D or arrows and Space/W (Player::setStyle), camera from the side with look-ahead
               and calm height (Game::sideCamera, values of the camera rune), own figure in the picture; the engine
               draws no marks of its own there (the runes "Hud" of Sprunglauf and Pixelsprung draw the badge of the
               double jump and the goal: "Own power", "State of the match" Won/Lost).
               Figures: templates "Figure" of the project (FigureDef: name, description, look, picture in 2D;
               FigureCatalog per thread, useFigures - no values of their own), looks 0..3 like the races,
               4 = sprout (models/SproutModel: cel shading in FrameData::toonObjects, built anew per frame in the pose
               from PlayerAnimation – sproutPoseFrom, joints at shoulder/elbow/hip/knee), car and karts. Chosen in
               Game::updateCharacterChoice (figure choice at the start if the character says "figure choice", C; the
               keys move the one shown, the screen rune draws the choice - Game::fillChoiceFrame, nodes "Figure
               choice", "Figure to choose", the rune "FigureChoice" of the package "Standard"), action ChooseFigure
               (the place of the template) -> PlayerState::pick and ::figure (its look; both go with the snapshot;
               Player::setFigure predicts them until confirmed; Server::setFigure, API "figure"); the race stays),
               Structure (structures: StructureDef, StructureView, the grid, their collision, structureSpotProblem,
               structureInFront, restingState – see src/logic),
               Match (building blocks of a match, rules/Match.h; the example: docs/CONCEPT.md – the flow itself (phases, rounds,
               waves, reward, victory/defeat) stands as a graph in the project, src/logic; kinds of the phases
               Setup/Prepare/Attack/Won/Lost, enemy spawn point behind the border, player area – clampToArea in
               simulatePlayer, enemies with MoveObstacles::roamFree/speedFactor, blow with wind-up: the hit only after
               kMonsterStrikeAt in the direction fixed at the wind-up (dodge); state MatchState -> MatchMsg,
               enemies MonsterView -> MonstersMsg; guards = enemies the map puts at a spot
               (Server::placeGuards from Scene::enemies, Monster::guard): they guard it (attention of the template, pursuit up to kGuardLeash around the spot, whoever hits them twice as
               far; back at the spot they rest – restGuard: nothing to simulate, recovery), do not count towards the
               wave (waveMonsters), at most kMaxGuards; defeated ones in match.txt (guardsDefeated), a new match or
               the node "Reset guards" (enemy.reset_guards) puts all back; if all rest, the MonstersMsg goes
               out only 2 times per s; groundProblem: solid, dry, not too steep ground inside the player area),
               Resources (gathering spots of the templates of the project, from seed + terrain or placed by the map:
               picked up by hand or mined with a tool; ResourceField like Felling, ResourcesMsg, resources.txt; the
               client only draws nearby spots every frame, appendResourceNode), Crafting (the recipes of the
               project, by hand or near a structure that serves as their station; craftSupply/canCraft/craft),
               Pathing (FlowField: Dijkstra from a goal – a structure under attack – on the 2 m grid, the structures
               there with a box cost by their health instead of blocking – around them or through the weakest spot;
               server: steerNpc follows the field, a structure in the next step or after 4 s without progress towards
               the goal gets attacked; attackBlocked in rules/Structure: no blow through a box; WalkGrid: the ways of
               computer players on foot over a map of shapes and blocks - cells of 0.5 m, in each the places to stand
               (tops with headroom, several floors above each other), linked to the neighbors up a step (two steps of
               stairs shallower than a cell when the middle of the edge stands on the one between), down a drop of
               at most 4.5 m and with no wall halfway; a way from or to a spot without a place (inside a block, over an
               edge) starts or ends at the nearest place within 2 m; built once with the map from its fixed shapes and blocks
               (Server::loadObjects, ~10 ms for 80 x 80 m), A* per way, places at walls and edges cost more so the way
               keeps off them; live objects that move are not in it),
               PlayerMovement (deterministic movement including stamina), Combat (health, damage, attack speed – the
               server decides), Equipment (items: ItemDef, ItemCatalog – the items of the project or the standard ones –,
               inventory, the pouch of the resources), Faction (the FactionCatalog of the project: templates
               "faction" with name, color, direction and distance of the camp, at most 4 - 2 bits in the network;
               useFactions per thread like the items; campSpot/factionCamp; the server puts a new player on the
               smallest side, setFaction / node "Put player on a side" / API faction move one),
               Race (what a figure looks like and what a race can do. FigureShape: build, face, hair, beard, horns, clothes,
               headgear and palettes of colors - building blocks with neutral names from which models/PlayerModel makes
               the mesh; without a template the neutral figure. The base types "race" and "figure" have them as
               properties (Project.cpp figureProperties/figureShapeOf, also the drivers of karts), with a preview in the
               editor (EditorLogic drawFigurePreview); on a map in 2D the built-in picture gets the colors of the
               shape (FlatView flatLooks). What a race can do – speed, jump, stamina, chopping, wood – stands beside it
               in the RaceCatalog of the project: templates of the base type "race", Project::raceCatalogOf, at most 8
               - 3 bits in the network, the index into this list; the save state has its name; used per thread like
               the items: useRaces, raceDef; none = the neutral figure and values; offeredRace: the race a new
               player wished for by name, otherwise the first),
               NpcAi (what a computer player on foot does: Server::fightAsBot - it goes for the players it may hurt, around structures by a flow field of Pathing,
               on a map of shapes along a way of the WalkGrid (planned anew every 0.8 s, one per tick); a character with
               the line "bot ACTION RANGE" (CharacterStyle::botAction) fights from afar: aimNpc turns view and pitch onto
               the chest of the target with a new small error per press, presses the action while it sees the target
               (firstObstacleAlong) at most every 0.6 s, keeps walking its way while the target is far or on another
               level and steps aside only where the WalkGrid has ground; on its level it stops at a share of its range
               (NpcBrain::keepShare, at random per life) and backs off when much closer; the rules decide what the
               action does. It goes only for those it perceives (Server::senseAsBot, a few times per second: seen up
               to NpcTraits::sight with nothing in the way, a shot or blow heard up to hearShot, steps up to hearSteps,
               the one who hurt it) or remembers (their last place, for NpcTraits::memory s), else it roams from spawn
               point to spawn point - also with nobody to hurt at all (it cannot know that); without a way to a spawn
               point it picks another, and on a map of shapes it never steps over an edge deeper than the WalkGrid
               allows (Server::keepOffEdges); the node "Behavior of a computer player" / API botbehavior set NpcTraits;
               "opponents N" of a project keeps N computer players while humans are there; the debug switch F9 /
               --stop-npcs makes them stand),
               DriveAi (a computer player at the wheel, movement Drive: which keys it presses in a step –
               driveAlongRoad follows the pieces of the roads from the one it is on (so a road that crosses itself
               stays the right pass), steers at a point ahead beside the middle by its own line (pure pursuit: the
               arc through that point gives the steering it wants, PlayerCommand::steer – an even steering through a
               bend instead of taps of the keys that turn it in jolts; that steering follows the arc smoothly and a
               vehicle to pass moves its line aside at kSideSpeed – no jerks when the point it aims at jumps), passes vehicles in front beside them, brakes before a bend its speed does not allow (steering rad/s limits speed x bend),
               backs up when stuck and reports "lost" – the server then puts it back on the road. roadUnder: the pass
               of a road a figure is on, by distance and height),
               powers (rules/SideScroller.h SidePower, PlayerState::powers – part of the state, so the prediction moves
               by them and every client sees them at every figure; numbered from 1 in the nodes): 1 double jump (side
               view), 2 boost (a vehicle: top speed x DriveRules::boostSpeed also off the road, boostPush on top of the
               gas), 3 spin (a vehicle does not obey and brakes; the model whirls – CarLook::whirl – while the heading
               stays), 4 hold (no figure moves by its keys: simulatePlayer drops the buttons), 5 shield (no effect on
               the movement: the rules ask for it, the others see a ring of light). The server gives and takes them
               (Server::givePower/takePower, each with its own time: Client::powerUntil)
--- game only ---
src/game/      FlatView: the picture of a map in 2D (Scene::flat) - a sky after the time of day with clouds and two rows
               of hills (or up to three backdrops of the scene, Scene::backdrops, far to near: depth 0.15..0.55 of the
               camera's motion, the farther ones tinted toward the colour of the sky), the blocks as tiles, the depth below y = 0 with its haze (FlatLayer::haze, flat.frag: drifting mist in picture pixels, dithered in a few steps, from 2.5 m above y = 0 (inside a pit) to thick and nearly black 7 m below - the scene may change that, its mist,
               the colour of the void and the strength of sky and sun: Scene::air, FlatAir, file line "air HAZE TOP
               BOTTOM TINT VOID SKY SUN", the inspector of the scene; the defaults are the picture above -, without any hard edge - once behind the level (it turns the backdrop seen through a pit into the colour of the void by y = 0), and once over all of the map after the figures, FlatView::depthHaze; one quad each; it sticks to the map by the origin of the layer, also when the editor moves the game's overlay: FlatLayer::move), pickups, crates (pose from PropPhysics, turned about
               z), enemies (the slime of the engine in the body color of the template or its "picture"), figures with
               names; all of it pixel pictures (renderer/image decodePixelPicture: text "pixels W H FRAMES", "color C
               #RRGGBB", "row ...", "image FILE" for the pixels of a PNG strip; the
               built-in looks assets/pixel/looks.txt as "look:NAME" in the sprite atlas, ScreenSprites::build(pack,
               true)) drawn with FlatLayer::picture (flat.frag: texelFetch - sharp squares). Animation: the lines
               "anim NAME CELLS [ms T...] [m WAY] [below SPEED] [once]", "hand [CELL] X Y [turn DEGREES] [hold STATE]"
               and "sink N" (its lowest N rows below the foot point: the built-in slime sits 2 pixels deep, so on an
               uneven ground of pixels - it stands on the highest pixel within 0.35 m of its middle - it still touches it;
               a figure standing on that ground is drawn down onto the ground under its middle instead, at most 3 pixels:
               FlatView::settled - only its picture, its rules keep the whole width; a picture with the line "drape",
               the slime, reaches down column by column to the ground below it, its top stays: drapeColumns)
               of a picture (the turn: the held torch turned about the hand, FlatMotion::handTurn; hold: the state the
               held picture plays in that cell, e.g. "swing" of "torch.held" - its trail behind the flame; FlatView::torch)
               (PictureState, PictureCells in renderer/image/ImageFile.h; kept in ScreenSprites::Sprite::cells) say
               its states; FlatView picks one - a figure stand, walk, run, rise, top, fall, land, crouch, crawl, attack, hurt,
               defeat
               (FlatView::figure, which returns the hand that holds the torch), an enemy idle, move, hurt, defeat
               (FlatView::enemy), anything else idle by the clock (FlatView::idleCell: tiles in step, other things at
               a phase from their place). What a state needs over time - the way walked, the landing, since when it is
               shown - is a FlatMotion the caller keeps per figure and enemy (Game: flatOwnMotion_, flatPlayerMotions_,
               flatEnemyMotions_), fed with what every client knows (place, speed, onGround of the snapshot, hit,
               defeat), so all players see the same; the map is drawn by the estimated server time (Game::drawFlatMap),
               so a flame or a slime at rest shows the same cell on every client. A picture without states plays as before (four cells of a
               figure, the cells of an enemy a quarter of a second each). A screen rune reads a state with the node
               "Frame of a state of an image" (LogicFn::ScreenImageFrame). The map is not part of
               the HUD: FlatView::begin opens a FlatLayer in the overlay (Overlay::beginFlat; renderer/overlay/
               FlatLayer.h: its quads, its light, its lamps and its shadow mask, the view it is cut to) and the
               FlatRenderer draws it with shaders of its own (flat.vert/.frag) between the quads of the interface
               before and after it (Renderer::recordOverlay) - HudRenderer and hud.frag only know text, rectangles
               and images. Smooth sprites and plain washes that together cover the screen 1.5 times or more (the sky of a
               screen rune) are not blended one after the other: HudRenderer::join finds such runs, sorts them into tiles of
               96 px, and hudjoined.frag mixes all that touch a tile in one go, leaving out what the ground in depth hides
               (FlatRenderer::behind). On an integrated GPU each full screen of blending costs 0.3 ms at 2256 x 1504. The
               result is that of hud.frag but for rounding, so a change to how hud.frag draws a sprite belongs in both. 8 pixels of a
               picture are 1 m, FlatCamera::pixels screen pixels one of them (flatPixels: the camera value "pixels" or
               ~22 m of height); positions rounded to whole pixels of the pictures. Light: the layer holds the light of the
               hour (FlatLighting: ambient, sun or moon from FlatView::lighting, the depth) and up to 16 point lights
               (FlatLayer::addLight); the FlatRenderer hands them and the shadow mask to the shaders in one storage
               buffer per layer (LayerData, block Layer of shaders/flat.glsl). The light is worked out in two
               steps. First a small pass (flatlight.frag, FlatRenderer::prepare, before the pass of the screen)
               fills the light image of the layer, one texel per picture pixel of the view (RGBA16F, two fields side
               by side: the summed light of the lamps after fall-off and what the ground used up, and the reach of
               the sun past what is solid; the mean direction to the lamps, and the reach of the sun with trees as
               well) - all that needs a ray through the mask, once per picture pixel, the same work at every
               resolution of the screen. Then flat.frag reads its texel (texelFetch by the cell, never stretched)
               and adds per pixel of the screen only the angle of the surface, the light of the sky and the 20
               dithered steps, in linear light (sky and backdrops are unlit quads, only tinted by
               FlatView::daylight). Where several lamps overlap, the angle of the surface is taken to their mean
               direction (exact for one lamp). A picture NAME.png may have a normal map NAME_n.png beside it (logic/Project
               normalMapOf; RGB = the normal, x right, y up, z out of the picture): ScreenSprites packs it as its own
               sprite and pairs it (Sprite::normals, normalDu/Dv), FlatLayer::picture passes its offset in fx and flat.frag
               turns it with the picture (mirrored, angle) - the sun and torches then light the relief of a texture;
               the server sends the companions of the map's pictures with the content. A figure whose character has "light" (CharacterStyle::light, m) holds a torch
               (look "torch.held", leaning forward at the hand of the cell, or the upright "torch"; FlatView::torch: an unlit flame
               and a flickering point light). A hit on an enemy (MatchView events Hurt/Died) stops its picture
               FlatView::kHitStop (0.08 s) shaking a pixel, blinks red (also when it is defeated) and shows a spark
               (look "hit.spark", FlatView::hitSpark) on the side of the figure; the own blow holds as long
               (Game::sideHitStop_) - only pictures stop, the server goes on. A player defeated with "Falls apart"
               (node "Defeat player", API `defeat ID 1`: PlayerState::sideFlags kSideBurst, sent with the state;
               sideStep keeps the remains where it burst) is drawn as five pieces of its cell that tumble a quarter
               turn at a time, a spray of blood and drops the pieces lose, stains where they land (FlatView::burst,
               from the place and the age only: the same on every client). SnapshotPlayer::back says when a defeated
               player comes back (node "Bring the player back after", API `backafter`); "Own defeat" of a
               screen rune gives the seconds since the defeat and since it came back. Objects of the map give
               light too (SceneEntity::glow and glowColor, scene line "glow ID REACH RRGGBB", inspector "Light" and
               "Light color"; a torch of the scene AssetKind::Light gives its glow too - the editor places one with
               kTorchGlow, 0 puts it out; the inspector offers the rows only for what the map draws where it stands): FlatView::level keeps them and
               FlatView::finish adds them after the torches of figures, nearest to the middle of the view first.
               Shadows: while drawing, what stands still and is solid (blocks, fixed crates; not decorations, not
               what is see-through) puts its opaque pixels into the mask of the layer (FlatLayer::mask), a bit per
               picture pixel over the view and 6 m around it (maskArea); it follows the data of the layer in its
               buffer. What moves (figures, enemies, loose crates) is not in it: in one plane a shadow
               thrown sideways jumps about with every step - they get FlatView::groundShadow, two rows of pixels on the
               ground below them, narrower and paler the higher they are. flatlight.frag reaches(): a ray per picture pixel
               towards the sun (6 m), two cells a step; it ignores thin things and the first metre of air (blades of
               grass) and lets a shadow fade 2 m into the ground. Decorations stand behind the play plane: one taller
               than 2 m (a tree, a pillar; FlatCast::Tall) goes into a second plane of the mask (FlatLayer::shade)
               that only the sun's ray reads and only for the ground, fixed crates and low decorations (the flag
               "shaded" of FlatLayer::picture; the second field of the light image) - a softer shadow under trees
               that moves with the sun; lamps, figures and the trees themselves ignore it. seeps(): the light of a torch or lantern is used up
               by what is solid on its way (gone after 2.25 m of it) - the ground glows near its surface, no hard wedges. Costs (integrated AMD 890M, the sections "Light 2D" and "Map 2D" of the GPU times): 0.4 ms of
               the GPU in a window of 720p; in fullscreen 3840 x 2160 the light image 0.1 ms and drawing the map
               3.4 ms (before the light image: 4.6 ms in all) - what is left is filling the screen layer over layer.
               The editor's view of a map is
               lit at the hour of the scene like the game. Game::drawFlatMap fills it before
               the HUD (the camera follows the own figure with lead and height of the camera rune); the renderer draws
               no world (WorldSettings::empty: the server makes the world of a map in 2D without landscape, but sends
               inputs and snapshots as usual - only a game without a map is sparse).
src/game/      Game (main loop, screens), GameUi.cpp (menus, HUD, debug panel), GameReport.cpp (F8: picture, log,
               what the rules told and a copy of the world in a folder; the server's part is Server::writeReport), Player, PlayerActions (what the player does that the
               server must carry out in order - a blow, building, a click on a button of the screen rune, moving an
               item: queued with a sequence number and sent with the input until acknowledged), PlayerInventory
               (the bag, its moves predicted),
               Bindings (keys the player can change: the game never asks Input for a fixed key but bindings_ for a
               command – held(Command::Jump), pressed(Command::Use), actionHeld(i) for the actions of the character
               played, label(command) for hints: the picture of the key, of the gamepad's button while the gamepad is in use. Every
               command and every action has three places: key, alternative key (keyboard or mouse) and gamepad; the
               standard comes from commandDefs() (rules/PlayStyle.h) or from the character rune, what the player changed is
               saved in settings.txt ("bind=KEY1 KEY2 PAD COMMAND", actions as "action NAME"). Which commands a match
               lists is one table (Bindings.cpp kRules: command -> what the world must have, filled by
               Game::describeCommands; movement named after its kind), in the main menu all of them; a project names
               them and sets standard keys in project.txt ("key COMMAND "NAME" [KEY ALT PAD]", sent with the play styles,
               translated by the project's language files) and a command it names is always listed. The actions of its
               characters get a name for the list the same way (key "action NAME" "SHOWN"). Options "Controls"
               (Game::drawControlsOptions: section by section, a click on a place waits for the next key –
               updateBindCapture takes it first in the frame; a red line = the key triggers another command of the
               same context too). New keys of the game: a Command with its standard, never Input::wasKeyPressed
               with a letter; fixed are only Esc/Start (menu), Enter (chat) and the F keys of the debug tools.
               Gamepad: left stick = the walk commands (digital, eight directions – the protocol only knows keys); actions of a
               character on the directional pad also follow the left stick when nothing used binds it (Bindings::checkStick),
               right stick looks (Player::update), in menus the directional pad and stick are the arrow keys, A =
               Enter, B = Esc (Game::padMenuKeys; a press used there is not held in the game behind the menu:
               Input::spendPadPress). A direction held goes on by itself and gets faster, like a held arrow key. Such a
               repeat (Input::wasKeyRepeated, of keyboard and gamepad) never goes round from the end of a list to its
               beginning and switches no checkbox. Nodes "Action is held" for camera and screen runes
               (camera.action_held, screen.action_held: LogicFn::OwnActionHeld) read the own actions on the client (on the title
               of a project those of its first character: Game::screenFrame). A screen rune
               reads the sticks and triggers as numbers with screen.gamepad (aiming with the right stick), lets the
               gamepad vibrate with screen.vibrate (setting "vibration", 0 to 100 %, Options > Controls) and asks with
               screen.action_key which key or button an action has right now, to draw its picture (kind 0 none, 1 key,
               2 mouse, 3 Xbox, 4 PlayStation, 5 Nintendo, 6 another one, and the number of the button).
               Player keeps a character action pressed between simulation steps for one command, even
               if its key was released in the same frame. Leaving play or changing character clears pending taps.
               Match rules use player.action_held to read a named action from the last simulated command of a player.
               "Item in the hand" (player.holds, server: LogicFn::HoldsItem - a gun of the rules shoots only while it
               is held) and "Own item in the hand" (screen.holds: the ammunition shown only with the gun)),
               TouchControls (phone: stick on the left, swiping on the right, buttons -> hold commands of the
               bindings (Bindings::force); fingers come via WindowSdl, android/README.md),
               SkyLight (clock -> Environment: sun/moon, light and sky colors, clouds, ground fog; haze and ground fog
               are computed by fogAmount in common.glsl, haze color warmer towards the sun: fogColorToward),
               GrassField (no grass under shapes and blocks lying on the ground: Scene::grassBare -> setBare;
               grass in 8 m pieces reloaded around the camera – the land is too large for everything at
               once; tuft kinds short/medium/tall bunches/flowers by noise masks in world/Grass.cpp, GrassKind; thins
               out tuft by tuft from 15 to 75 m (fixed rank, GrassData.h grassKeep), the ground becomes turf to the
               same degree (terrain.frag); density by grassMask – the terrain gets the same mask per grid point: forest
               floor/dirt exactly where grass is missing),
               RemotePlayers (interpolation; vehicles moved on to the present), MatchView (a match: its state and enemies from the server,
               interpolated, animation; drawMatchHud: what a structure to rest in offers, health bars of enemies and damaged
               structures – round, phase and the health of its nexus are drawn by the screen rune of the project), resource pouch (Inventory::materials without
               a limit, not in the bag – addItem/countItem/removeItems route the resources of the match there; bottom right
               drawMaterials), action bar (drawActionBar, icons drawActionIcon: gathering, crafting, building while the
               project has gathering spots, recipes, templates players place), minimap (GameUi
               drawMinimap: north up, option "Minimap turns with you"; players, enemies, structures, the own start, enemy spawn point,
               area border from overlay rectangles), GameAudio (events -> sounds; only from data every client knows;
               footsteps by ground: world/GroundSurface surfaceAt – grass, leaves, dirt, scree, rock, snow, mud, water,
               wood; atmosphere by time of day: birds by day, at night a cricket loop, owl, frogs at the water - only what
               lives in the landscape, useLife;
               vehicles: per car an engine loop whose pitch and volume follow its speed and a loop of sliding tires,
               the own one centered, the others from where they are up to 110 m – trackVehicles, fed by
               Game::updateVehicles together with effects/VehicleEffects),
               ModelViewer (main menu "Models", --viewer: figures, the plants of the world's catalog and the banner one
               by one with the real renderer, in a studio),
               Launcher (the engine's own menu shows no world, Game::launcherShown: FrameData::screenOnly, a backdrop
               painted once into the image atlas, the pictures of the projects (logic/Project.h projectPicture: their
               own, the editor's or the cover of an example; else a card in colors made of the name), the start page
               with the worlds played last and the projects; what a
               world is drawn with is made when the first one comes, while the loading picture stands and before the
               connection - Game::connectPending_),
               ScreenGraph (the screen rune: what a project draws on the screen of a player – the HUD of a game in
               3D, the whole picture of a game in 2D. It was called the HUD rune: files with the kind "hud", node
               keys "hud.NAME", "show=hud" and the project line "hud" are still read (currentNodeKey), the editor
               script steps "hud-rune"/"project-hud" still work. The graph runs per frame in Game::drawHud: texts, bars, boxes into the overlay,
               positions in units of the interface from an anchor 1..9 as on the number pad; a text takes up to two
               numbers ("{}", "{m:ss}" = minutes:seconds; with "Wrap" it breaks at spaces into lines of its width and gives
               out its height) and names keys ("{field NAME}" = what was typed into a text field; "{setting KEY}" =
               what is chosen for a setting of the program; {key NAME}" = the picture of what the player
               presses for the action NAME of their character, Bindings::actionLabel; "{button NAME}" that of a certain key,
               core/InputCode.h anyInputCode); values of the rules by name from ScreenMsg, an
               entry of a list by "Entry of a list of the match" (ScreenMsg carries a list as a block of up to 1024
               entries, one byte each while they are whole numbers 0..255, two up to +-32767; what changed lately goes
               out 10/s, everything every 2 s, and in between what has just changed up to 30/s (Server::sendScreenValues:
               what rules move by the keys of a player follows closely), in up to kMaxScreenParts packets the client shows together;
               the server tells the players if the rules show more); "Draw image" draws an
               image file of the project (folder "images": PNG, JPG, BMP – the server sends the files the rune
               names with the content, the editor takes a dropped file, importImageFile) - turned (OverlayQuad::angle,
               turned in hud.vert; on a map in 2D flat.vert), mirrored (u swapped), cropped, with
               rounded corners (OverlayQuad::radius, not with turn or squash; drawn smaller than it is hud.frag takes the
               mean of up to 4 x 4 taps: the atlas has no mipmaps) or one picture of a sprite sheet (columns x rows, frame; the
               math node "Frame of an animation" picks it by the time). "Draw box" accepts a corner radius
               and an independent border opacity. "Draw circle" draws a disc, a ring with a positive stroke
               width, or a clockwise portion of either from twelve o'clock using share (0 to 1). The HUD shaders
               calculate pixel coverage from signed distance. Overlay::roundedRect stores radius, stroke and
               share instead of texture coordinates with a negative first UV component. Plain rectangles keep
               the original white atlas texel. ScreenSprites packs project images into a separate atlas
               uploaded once per project to the HudRenderer
               (Renderer::uploadScreenSprites, Overlay::sprite). It grows by shelf up to 4096 × 16384 RGBA (wider in steps, at most 12288, if that is too little)
               texels (256 to 512 MiB), capped by the device limit. Images above 3840 pixels per side are halved
               until they fit (2048 on devices limited to less than 8192). If the images together need more rows, the
               largest are halved one after the other. Only small ones that still find no room are left out. Separate storage keeps the
               editor's thumbnails intact during play. The processor's copy of this atlas is only needed until the
               renderer has it: the game lets go of it a few seconds after the upload (ScreenSprites::releaseAtlas).
               What it reads meanwhile stays - a bit per pixel of what is opaque (the shadow mask), the bottom row of
               every picture, and the pictures the painted ground is composed of (keep) -, anything else is read again
               from where it came (reloadFrom: the project's files, or the content block of the server, which
               NetClient shares), and atlas() packs all of it anew when the renderer needs it once more (leaving a
               match for a title with other pictures: well under a second). The editor gives no reloadFrom and keeps it. ScreenStyle::builtin off hides the built-in HUD – vitals, action bar, minimap;
               buttons: "Draw button" draws a box with a text that lights up under the pointer, a click is a Press
               (number of its name among screenButtonNames – the same list on client and server, from the graph in the
               content – and the number of the button) that Game::drawHud sends as PlayerAction::Kind::Button;
               the server fires "Player pressed a button" (Server::handleButton, API `button`). A button also says
               "Clicked" to the graph itself (true in the frame of the click): what the screen does without the
               rules – such a button needs no name and is none of the server's (screenButtonNames skips it).
               A click belongs to what lay under the pointer in the picture before (ScreenGraph::takesClick): a
               button, field or row that only appears through the click, in the place of the old one, does not get it.
               Places: by themselves they count in units from an anchor of the whole picture. "Area", "Strip" and "Grid"
               (NodeKind::Layout, logic/ScreenLayout.h) open a smaller one: what their flow "Inside" draws, also in the
               custom events it triggers, counts from there and in its scale ("Size of the area" = its size). An area is
               a card with an optional ground (shrunk to fit if asked), a strip takes a piece off a side and leaves the
               rest to what follows, a grid runs its flow once per cell (rows, columns, cards) - each is a loop over
               LogicFn::ScreenLayoutNext. ScreenGraph::followArea gives the area to the frame the nodes read (work_), to
               the clip of the overlay and to Ui; every event begins with the whole picture (logicFlowBegins).
               A grid that "Scrolls" is a list: only the cells in sight and one row beyond run, so a long one costs no
               more than a short one. Wheel, a bar that can be dragged, and the keys: they bring their cell into sight,
               and as the numbers of the widgets shift while it scrolls, ScreenLayout::Widgets moves the focus with its
               widget. The position is kept by node and enclosing cells while it is drawn picture after picture. What
               lies outside is cut off (Overlay::setClip -> one scissor and one more draw call per list, also for the
               layers of a map in 2D) and takes no click.
               By keys: in a menu the arrows go to the widget that lies there (Ui::arrowsByPlace, widgetBeside; to the
               side first within the row, however far, then to another one), Tab
               goes on in the order of drawing; in the HUD the same while "Buttons by keys" runs (moveKeyFocus, a gamepad
               through Game::padMenuKeys). The press that brings a gamepad back after mouse or keyboard counts already
               (wakeKeys: on the button the mouse pointed at last, else the default one). "Chosen by keys" tells the graph which button it is.
               The choice stays on its button (ScreenGraph::keepChoice: place in the script and number) when another one
               before it comes or goes.
               On a 2D screen map, `screen.ground_probe` reads the local pixel mask in world coordinates.
               It has the same outputs as `match.ground_probe` and returns empty space without a map.
               `screen.ground_contact` is the circle query of the rules on that local mask. "Draw image" can squash
               its picture after turning it (pins Squash and Squash direction; OverlayQuad::squash, applied in
               hud.vert about the middle of the quad with the area kept): with both a screen rune presses a round
               figure flat where it lies in the ground and lets it spring back - only the picture, the rules keep
               their own body.
               `screen.ground_loading` (Game::followGround) says whether the ground is on its way and how far: chunks missing
               against the revisions the server told of (a fifth of the bar), the body of the ground in depth
               (GroundRelief::progress: tiles built, then handed to the GPU), what grows on it. Only a ground that is new
               for the most part counts, no crater.
               Call `screen.ground_debris` immediately after `screen.ground` once per frame. Use a new
               event ID before a cut and a negative elapsed time to record the intact terrain. During
               flight hold that snapshot with an elapsed value above the lifetime. At impact advance
               the clock from zero. The client samples points removed from the mask, uses the original
               material coordinates or brush print, and simulates up to 48 pieces at 120 Hz against
               the surviving terrain. They share the ground layer and have no gameplay collisions.
               Joining after the cut skips the local burst because the intact mask is unavailable.
               `screen.ground_relief` right after `screen.ground` shows that ground as a solid body instead of its
               painting. game/GroundRelief builds it on other threads from the mask of the rules in tiles of 8 x 8 m, with
               a model of the project in place of each printed picture, cut where the picture is carved. (Rock above a
               picture was there first and shows in its place, findRock; not over what is built during a match, Look::built.) A crater
               builds only the tiles around it, the old ones stay until then; a mostly new ground or another look builds
               all of it in the background (a new look at most twice a second) and swaps it as a whole, with what grows on
               it. Another map (more than a third of the ground came or went, or another size) is not shown half: what the rules
               moved already stands in the new map, so ReliefRenderer keeps the picture drawn last (ReliefPicture::hold)
               until the new body and its plants are there (GroundRelief::replacing) and dissolves it into the new one in
               0.25 s (fade). Behind a loading screen the screen rune runs unseen (Game::hudUnseen_) until the body is there. The rock (game/ReliefRock) is made of
               convex stones with flat faces on a jittered lattice (Stone width, long axis along Slant of the stones):
               a large layer in front, small ones between them and along upright walls, rows behind the plane, over a core that closes the gaps,
               all cut by the distance to the edge of the mask, so the outline in the plane is that of the pixels. Dual
               contouring on a lattice of 0.25 m keeps their edges sharp; a corner is stored once per face. Every tile
               computes the stones that reach into it anew from its surroundings (reachOf): what decides about a stone may
               only look as far as every tile sees, otherwise a seam opens (test_screen_ground looks for holes). The
               corners carry what the shader paints with: distance to the edge of the face and to the gap, angle and random
               number of the stone, light of the sky (40 directions, over the lattice near by and the mask further out),
               how much grows there or how freshly it is torn. reliefrock.glsl therefore needs only two or three lookups
               into a noise table; kDetail says how rich it is (0 plain, 1 usual, 2 with hair cracks, chips and lichen). What was solid when the client first saw the ground and is gone now shows
               torn rock (GroundRelief::Whole); as with the debris, who joins later sees old rock there. On open ground
               lies a carpet with blades, and strands hang from it over the edge. FlatRenderer hands the ReliefPicture of the layer (overlay/ReliefData.h) to
               passes/ReliefRenderer: a depth and color target of its own with 4x MSAA and a sun shadow map of 2048
               (blades and leaves receive shadows and cast none), then copied in place of the ground quad with its
               lamps, burnt places and the shimmer of the water. A body that stands still (no time, wind, models or change: a small
               picture of a map in a menu) is drawn once and only copied after that. The eye looks at the plane of the map at a right angle:
               what lies in the plane keeps its place on the screen, so everything drawn in 2D fits. Colors and
               shape are pins, best taken from a template of a type of the project. It is purely visual, contacts and
               shots know the mask only.
               Loose pieces of the ground (world/GroundPieces.h) are bodies of their own beside it (GroundRelief::loose, planned
               by game/ReliefPieces): the tiles of a layer are built where its pixels were in the map, because boulders, colors
               and plants follow from the place, and only drawn elsewhere (ReliefInstance::ground, material of the place it came
               from). So the rock looks the same before, on the way and as ground again; what became ground elsewhere stays such
               a layer (PixelGround::layers) and is no part of the tiles of the ground, which therefore are not built anew where it
               lands. Tiles with the same content are the same mesh (SameTiles). The ground without a piece, the piece, its
               printed models and the plants of both change in one picture: all that differs is awaited, the old picture stays
               until then. PieceMotion shows the pieces on the line between two places the rules moved them to, as far behind as
               these are apart (the rules may move them 10 or 60 times a second), holds a new one until its body is there and lets
               one that has just become ground arrive; `screen.ground_piece` answers for the shown place and
               `screen.sway_ground_piece` tilts and shakes one in the picture. In the painted ground (FlatGroundLook) the
               colors a piece had as it came loose lie over the image wherever it is, in whole pixels; with a material laid over
               the plane by the shader ("Material", Scale) they are taken at the scale 1.
               What the rules gave a skin (`screen.ground_skin`, ReliefSkin) is not made of boulders: where the pixels have one, Rock in
               ReliefRock.cpp has flat faces at the edge of the mask, sharp corners, steps where stones of the face stand out or are
               missing, and torn dishes at a wound. A vertex then has the kind Skin + number (+ Behind, + Upright for a post) and carries
               distances instead of colors; reliefskin.glsl paints blocks, boards, tiles, plaster, plates, gratings or pipes from them,
               reliefcraft.glsl what is made by hand or in a factory (cardboard, paper, bricks with studs, painted wood, game boards, felt, the
               front of a high-rise; only compiled into the third variant of relief.frag, ReliefRenderer::craftedPipeline_). stoneAt, plateAt and
               brickAt are the same arithmetic in both files: the body knows which stone, plate or brick is missing or bent, and sets the studs (addStuds). For metal c.a says
               how near a wound is, for plates and all later patterns c.b how deep under the open top a place lies (or in the wall behind). Where two kinds meet no carpet moves the corners
               (Corner::seam), or a gap opens. The wall behind is a second sheet 0.9 m thick, back_distance behind the plane, with its
               own distance field; how dark a room is (ReliefVertex::normal w) spreads from its openings through the plan
               (spreadDaylight), pieces that came to rest count as walls. The sun would shine in from the open front, so each tile
               begins with triangles only the shadow map draws (ReliefMesh::unseen): the front of the house, with the windows of the
               wall behind. `back_dim` darkens what is built with its depth behind the plane, so what one stands on is the bright part.
               Lamps end at walls: ScreenGraph::hemLamps measures 64 ways around each, only while there are skins.
               Without skins none of this runs, and the body and picture are the same to the last bit (test_ground_skins; pictures compared).
               `screen.model` places a model file of the project in that scene (game/ReliefModels, ReliefPicture::instances): one
               draw each into the same picture and the shadow map, moved by push constants, so hundreds of small ones are
               fine and thousands belong into the body. relief.frag is compiled a second time with MODELS for them (lacquer,
               metal, light of its own, a picture of the project laid over what was drawn before). A picture on a model is a
               texture of its own with smaller sizes (ScreenGraph::pictureFor, up to 64). The names of the files must stand in the
               script or node as whole texts: screenModelNames sends them to the players with those of the templates.
               `screen.ground_scatter` strews small models over the rock (ReliefStrewer): the triangles of each piece of the
               body say where plants, stones or icicles stand, and all of a piece become one more mesh, built with it - for a new piece
               (a crater) on another thread: the picture keeps the pieces it had until those taken over are all grown over, so
               a crater shows a few pictures later and is never bare (pictures of test runs wait for all of it). The
               random numbers come from the place of the triangle, so every player sees the same and a crater moves nothing else.
               They stand evenly or in clusters (its pin). At most 400 copies or 400 000 vertices grow on one piece; only a kind at the waterline follows rising water closely. With `shore` (Show the ground in depth) the strewn plants keep to one height of the water while the waterline moves: they are flooded, not strewn anew.
               Graphics levels: a picture drawn by a screen rune has its own set (PictureQuality in passes/ReliefRenderer.h, saved
               as `picture=` in settings.txt) under the same options as a world in 3D: while such a game is on the screen,
               Game::setting shows and changes this set (pictureShown, pictureSetting), and only what the game draws
               (ScreenGraph::pictureParts: ground, sea, sky). Medium is the usual picture; PictureQuality::level names all four
               levels, Renderer::pictureLevelByGpu the one a GPU gets as long as nothing was chosen (high on a discrete GPU is
               richer than the usual picture on purpose; the preview in the editor takes it too).
               Changing them in a game stops nothing: the pipelines of the new levels (every level compiles the big shaders
               anew, hundreds of ms) are built on a thread of their own (FlatRenderer::build) while the picture goes on as it
               was, and taken over between two pictures (adoptQuality); the body of the ground then follows in the
               background like any other new look. Before the first picture and in pictures of test runs at once.
               Render resolution makes ground, sea and sky smaller (FlatRenderer::drawSoft; reliefcopy.frag enlarges the ground
               with sharp edges), figures, texts and HUD stay as fine as the screen. Shader detail, shadows and occlusion are
               bits of one constant (kLevels in relief.frag; sea and sky: kLevels in flat.frag). Shadows: 1024, 2048 or 4096
               wide, on "very high" sharp at the foot of what throws them and wider the farther off it is. Occlusion: from
               the depth of a pass of its own, half as large (reliefshade.frag), read by relief.frag. Bloom and light shafts:
               a quarter as large, from the finished ground and what covers the sky, only added at the end (reliefglow.frag).
               Plants multiply the density of blades, leaves and strewn models (the pieces are built anew, like after another
               template). On the lower levels these passes and their images do not exist.
               Models have a share of their own (kMaxModels, 4096 a frame) beside the parts of the HUD (kMaxDraws). Those the
               content of a match names are read ahead on other threads behind the loading screen (Game::readModelsAhead).
               The light: sun or moon of the sky of the layer; a low sun is strong and orange and glows on after it has set,
               rock is darker towards the water, and what lies far back fades into the color of the air over the water
               (ReliefPicture::air). FlatRenderer copies only the part of the picture that shows (reliefClip).
               `screen.depth_scene` begins the same picture without a ground of the map (ReliefPicture::open): the eye stands
               before a plane and looks at a point that may lie far above the window, so everything is seen from above at a
               slant while upright things stay upright. `screen.water` with "Length of the view" is the sea it stands in: a true
               lens with the same horizon, waterline and scale (flat.glsl), foam and the fade under water come from relief.frag.
               `screen.scene_model` puts the ground of a 2D scene in it: SceneBodies (game/ReliefModels) builds a
               coarse body of its mask, scale 1 : 8, once in the background, lower and narrower to front and back, with the colors in its
               corners. The scenes come with the content of the match (net/Content.h kSceneFile, text without heights) if the
               screen reads scenes (screenShowsScenes) and a template names them.
               `screen.ground_camera` turns the eye about a point of the plane, only then what lies in the plane leaves
               its place: `screen.depth_point` says where (ReliefView, the same sums as relief.vert).
               `screen.ground_shock` (ReliefPicture::shocks, up to 16) is the pressure of an explosion: relief.vert bends whatever
               has a weight for the wind (ReliefVertex::normal w: blades, leaves, material "leaf") away from it as its front
               comes by and lets it swing to rest. It follows from place and elapsed time alone, nothing is kept or sent.
               `screen.cascade` and `screen.spray` (ReliefPicture::cascades, up to 32 together) are falling water and the foam and mist
               where it lands: after all bodies one draw each, without a mesh - reliefcascade.vert makes a sheet of rows and columns and
               a few soft clouds from the number of the vertex. Its pattern is measured in the time the water has been on its way
               (`travelled` in reliefcascade.glsl), so strands run down with it, get longer as it falls faster and never jump.
               It reads depth but writes none, takes sun, shadow and lamps like the rock, and costs by its area (a sheet 4 m wide and 14 m high with its foot
               0.2 ms at 2256 x 1504 on an integrated GPU of a desktop). Where it lands says the rune, by asking the ground.
               Everything in the scene may stand up to 4 m in front of the plane (kFront in passes/ReliefRenderer.cpp): what stands
               nearer to the eye is cut off.
               `screen.ground_debris` after `screen.ground_relief` throws solid pieces instead of flat ones: lumps that keep
               the material of the place they came from, and the triangles of models in clusters.
               An island of 640 000 triangles costs about 3.6 ms at 2256 x 1504 on an integrated GPU (Radeon 890M, 4x MSAA)
               and 0.4 s to build the first time on 24 threads, a painted ground 0.1 ms.
               Once a screen has shown the body the painted image rests (Frame::groundBefore: composing a new map takes
               50 ms), also over pictures without a body (a shop, a scene of its own); it is brought up to date at the
               end of the same picture when the ground is seen without one. The pieces lie in a few large buffers
               (vulkan/Buffer.h BufferArena): allocating or freeing device memory can take tens of milliseconds, so no crater
               does either. What no picture shows any more gives its room back there; leaving for the title frees nothing
               and waits for nothing - the memory, the pictures of the models and the images drawn into stay.
               On `screen.image`, `crop_x` and `crop_width` select a horizontal source window as fractions
               of the chosen frame before mirroring. Its start is clamped to keep the entire window in frame.
               Automatic sizing uses the cropped aspect ratio. The optional `fade_x` softens alpha along
               each side over that fraction of the displayed width (0–0.5), independent of atlas coordinates.
               A screen can read `screen.pointer_position` in the same units as `screen.size`, measured from
               the top left. Its primary and secondary outputs report the held left and right buttons.
               The pressed and released outputs are edges of the left button and may both be true on a short tap.
               `secondary_pressed` reports a right press for one frame, including a tap that has already ended.
               All five button outputs are false without a pointer. Cancel a drag when the pointer becomes unavailable.
               A HUD can trigger up to eight local sounds per frame with `screen.sound` (speed and side) without changing
               the music, and keep up to eight loops going beside it with `screen.loop` (GameAudio::loop: they swell and
               fade by one full loudness per second; the title has them too). `screen.speech` says one clip at a time in the language
               of the player (GameAudio::speech); its state comes back with the next Frame (playing, loudness now, length).
               The optional `hidden` input on `screen.pointer` hides the system cursor inside the game view for
               the current frame. Position, clicks and wheel remain available. Releasing capture restores the cursor.
               Another window in front (Alt+Tab) opens the menu of a match and so pauses a game alone. A screen that calls
               `screen.no_pause` in every picture has nothing to pause: no menu, and the mouse is taken again the moment the
               window is back (Game::goesOnBehind). The player's own Esc opens the menu as always.
               `screen.pointer_position` says as `mouse` whether the mouse is in use (false while a gamepad is), so a screen
               with a pointer of its own hides that too.
               Over a button (`screen.button`, also with `hit only`) the system cursor is a hand.
               `screen.music` has a `speed` (0.5–2, higher is also higher in pitch), which changes smoothly.
               A pointer HUD can draw editable lines with `screen.edit_text`. Name and number identify a field.
               A click selects the current line, Enter or a click elsewhere commits it, and Esc cancels it.
               Ctrl+C, X, V and A work with the clipboard of the system (what does not fit or is no letter of the font is
               left out). The field stands among the buttons the keys choose (buttons_), so a gamepad reaches it too:
               A begins to write and ends it, B cancels.
               The field shows the committed line until the rules answer (at most 1.5 s), not the old one.
               Only a changed, committed line travels as a reliable SubmitText action. The rules receive
               `event.text_submitted` and read `match.input_letter` at positions 1 through Length. Validate
               the player, field number and length before storing the codes in a saved, public list. The
               32-character limit fits the Input packet even with a full queue. The character set follows
               the HUD font (printable Latin-1). In screen text, `{letters LIST}` reads the named list from
               the first number for at most the second number of entries, stopping at zero. Inserted letters
               are literal and stay the same across languages.
               The optional `opacity` input on `screen.text` defaults to 1 and fades glyphs and shadows
               together without changing text measurement or wrapping.
               The optional `shadow` input on `screen.text` defaults to true. Disable it for dark type
               on a light panel. It applies to both fitted and wrapped text without changing text metrics.
               For changes such as a drag, screen.send_button sends the same event without a hit area.
               Both nodes share one outgoing slot per frame, with the last event taking priority.
               screen.send_text sends a text the same way without a field (event.text_submitted, one per frame).
               screen.save_value and {save_letters ...} with place 0 read what this computer keeps for new worlds of
               the project (Game::keptValue), during a match only if the player has the project themselves
               (playedProject_): with both a guest brings the looks they set up at home.
               game/ScreenFiles is the client's own side of such a project: ScreenMemory (screen.remember/remembered, text
               {remembered_letters}: kept/PROJECT/screen.txt, written in the background; two games at one computer merge
               their changes) and ScreenFilm (screen.film: films/NAME.mjpg, one picture at a time into a texture of its
               own, HudRenderer::queueFilm). Neither is known to the server.
               In gameplay a `screen.button` with `hit_only` keeps its hit area, hover, click and
               network event without drawing a box. A graph can use these for a custom control, for example
               passing a slider position as its button number. The rules still validate that number.
               With `confirm` the first such button drawn in the game HUD accepts Enter as a click while
               visible. Otherwise Enter opens chat as usual. The first visible HUD button with
               `cancel` similarly accepts Escape before the game opens the pause menu or releases
               the editor mouse. Chat, character view and text editing keep their own Escape handling.
               The HUD opts in each frame. These flags do not affect menu navigation.
               Both `screen.button` and `screen.edit_text` accept a corner `radius` in screen units.
               Native menu buttons with `primary` use the accent fill and contrasting text. Their
               focus outline follows the same rounded contour. Hit areas remain rectangular.
               Set `screen.colors.radius` in UI units for native settings rows and default menu
               buttons, including the built-in options page. A button can supply its own radius.
               Game::pauseMenuVisible gates the Esc menu and its settings pages. Single-player
               pauses the game clock, player updates and local network time while the menu
               uses uiTime_. A private match also suspends its HostedServer before processing
               inputs or ticks. Server::simulationSeconds excludes that wait from deadlines
               and saved durations. Stopping the host wakes the thread before joining it.
               Multiplayer hosts and remote clients keep running regardless of player count.
               The menu of a match (Esc) is the project's: the event "Draw the menu" (LogicEvent::ScreenMenu)
               runs per frame while it is open, after "Draw the screen" and on top of it (ScreenGraph::drawMenu
               between ui_.begin() and ui_.end(), Game::drawProjectMenu). There a button and "Draw a setting"
               are widgets of the interface (Ui::button, ::choice, ::checkbox) in the colors the rune names (node
               "Colors of the menu" -> ScreenGraph::themeFor, a UiTheme for the time of the graph): mouse, arrow
               keys, Enter and so a gamepad (Game::padMenuKeys) choose them, they sound and test scripts find them
               by label like those of the engine's menus. The graph draws its pages itself behind a comparison
               with "Page of the menu" ("Show page of the menu"; ScreenGraph::menuPage_, 0 when the menu opens,
               Esc leads back to it: menuBack in Game::updatePlaying). The other nodes of the category "Menu" say
               what an entry does: "Close the menu", "Open the menu", "Open a page of the game" (1 all options,
               3 character, 4 debug panel, 5 only the key bindings - older runes; the rune "Keys" of the package
               "Standard" draws them with the nodes "Key bindings", "Row of the key bindings", "Change a key",
               "Show a section of the keys", "Standard keys": Game::fillKeysFrame / applyKeyRequest), "Leave the
               match", "Quit the game" – they
               only ask (ScreenGraph::Command, takeCommands), the game carries it out after the graph
               (Game::runScreenCommands). "Draw a setting" shows a setting of the program by its key
               (ScreenSettings, implemented by Game::setting in GameUi.cpp: one place per key says what the row
               shows and what a step does – language, display_mode, vsync, max_fps, background_fps,
               interface_size, volume, screen_shake, minimap_turns, render_scale, shader_detail, antialiasing,
               shadows, water_reflection, clouds, light_shafts, bloom, occlusion, color_grading, plants, graphics_quality (sets all of them, Game::setGraphicsLevel),
               ai_chat for the host; what the game on the screen does not have does not exist); a change is applied after the graph (takeSettingSteps), also one of "Change a setting" - with
               "Value of a setting" (switch, on, position, count) a rune draws a control of its own: the options of a game are the
               choice of its project – a game on the screen shows no shadows. "Session" tells online/hosting/
               players/ping, a text names "{world}", "{port}", "{internet}", "{network}", "{code}" (what friends of a host
               enter) and "{address}" ("Copy a text" puts one into the clipboard); "Time and weather" hour, clouds and wind. The engine has no menu in C++:
               the menu is always a screen rune (Game::menuGraph) – the project's, otherwise one of the package
               "Standard" (logic/Project.h: "Menu" for a project
               whose screen rune has no event "Draw the menu"; nobody may be caught in a match). The first
               screen of a game started with its project alone (--project X and nothing to play) is the
               project's too: the event "Draw the title screen" (LogicEvent::ScreenTitle, ScreenGraph::drawTitle -
               the same code as the menu) with the nodes "Start a world" (with "New world": the next free name,
               freeWorldName), "Continue a world", "Saved worlds" (Game::readTitleSaves: WorldStore::list of
               the project, last played first, read when the title is shown again), "Value of a saved world" (a saved
               variable from its match.txt, Game::titleSaveValue; text {save_letters NAME COUNT}), "Join a server", "Games in
               the network", "Join a game of the network" (net/Discovery; whyNotJoin: why one
               of another version cannot be joined, text {game_problem}) and "Draw a text field"; Game::loadTitle reads the screen rune of the project, drawTitleScreen shows it instead of
               the main menu of the engine and startTitleWorld plays as --world NAME --match does, with the
               settings of the project the title chose ("Draw a setting" with the key "world:NAME":
               Game::setting, titleSettings_/titleOptions_). A title may draw its own loading screen (event "Draw the loading
               screen", LogicEvent::ScreenLoading): Game::drawLoadingScreen runs it in the graph of the title while
               connecting, before a hosted start blocks the picture (titleStart_ waits three pictures) and until the
               rules have told their first values (Game::awaitsMatch, 2 s at most), a ground of pixels in depth is built
               (8 s at most) and a ground of pixels is as the server
               has it (Game::awaitGround asks for its revisions with an empty GroundRequestMsg, 8 s at most) – until then the renderer keeps the
               images of the title (screenSpritesWait_; those of the match go to the GPU a part with every picture,
               Renderer::stageScreenSprites). So that the loading screen keeps moving, the content of a server is unpacked
               on another thread (Game::unpackMatch: files, map, templates, rules, sounds, images of the screen; what the
               server sends meanwhile waits), and what a world is drawn with is made when the title opens. "Delete a saved world" leaves a world alone that a running
               server holds (WorldStore::inUse). Behind the title stands the project's map in 3D
               (Game::titleMap_, loadTitleWorld: as --scene loads it; pickMenuSpot looks from its first start
               point, from the side for a jump and run: titleSide_; without a map its landscape, titleWorldSettings_), a map in 2D has nothing behind it. A project
               without a world (Project::hasWorld) then never loads one (Game::bareTitle). The engine only
               keeps pages a rune may open: its options page (Game::drawPauseMenu; every row comes from Game::setting, which
               says no where a setting would do nothing in this game: graphics the picture has not, the speed of the mouse
               without a view it turns, the minimap without one (ScreenGraph::mayShow), the interface size for a screen that
               scales itself (ScreenStyle::fitsWindow); L1/R1 change the tabs, the directions of a gamepad pass them over; with "only the key bindings"
               just Game::drawControlsOptions), the bag, the debug panel – the options page is drawn in the
               colors of the menu it was opened from (ScreenGraph::pageTheme and colors -> the UiTheme and
               PageLook in GameUi.cpp). Every built-in example has its menu in a rune "Menu" of its own that its
               screen rune uses (Rune::uses), with pages for options, graphics and connection
               (tools/menu_rules.py writes them and the package). The texts of a screen rune are shown in the
               language of the player where the project says them (ScreenStyle::translations from the language
               files of the project and its packages, ScreenGraph::translate – made anew when the language
               changes). What the game itself draws into the picture are parts a rune asks for per picture
               ("Show a part of the built-in HUD": ScreenGraph::Part – vitals and quick bar, map, resources and
               actions, marks of the match, and also the death screen, the list of the players, the messages,
               the chat, build mode and recipes, crosshair with names and damage
               numbers; Game::drawHud draws nothing it was not asked for - there is no switch "built-in HUD":
               the runes "Hud" and "Basics" of the package "Standard" show all parts or all but the HUD of a
               figure, a rune uses one of them or shows single parts; Game::loadScreen gives a project without
               a screen rune "Hud"; a screen rune of an older file gets the rune its switch meant,
               Project::finishRunes; the node "Own defeat" and "{killer}" are for a death screen of one's own,
               "Lines of the game", "Player in the list" and {player}/{message}/{chat} (a number = the place,
               ScreenGraph::Frame roster/messages/chat, filled by Game::screenFrame) for the list of the players,
               the messages and the chat; "Draw a line of the game" draws one of them in the look of the game
               (ScreenGraph::drawLine: colours, fading, lines broken within a width; its height to stack them) - the
               rune "Lines" of "Standard" draws all three with it, part 12 keeps only the chat's input line; the
               rune "Defeat" draws the death screen ("Own defeat": also where the figure comes back - {camp} - and
               whether someone defeated it; "Draw text" has a font: bold, regular, title), the rune "Marks" the
               health bars and the rest hint of a match in 3D ("Marks of the match", "Mark of the match": the 40
               nearest, Game::fillMarksFrame) - "Basics" uses "Defeat" instead of part 5, "Hud" "Marks" instead
               of part 4 (older runes still show the parts); the runes "Actions" and "Build" draw the action bar
               and the build mode ("Actions of the match", "Build mode", "Draw an action icon"; a rune that reads
               one of the two nodes draws it itself: ScreenGraph::drawsActions/drawsBuild, parts 3 and 9 leave it
               out); the rune "Craft" the recipes in the character view (event "Draw the character view", run by
               Game::drawCharacterScreen after the view like the menu - ScreenGraph::drawCharacter -, nodes
               "Recipes", "Recipe", "Craft", "Draw an item icon"; Game::fillCraftFrame; a rune with the event
               draws them itself, older runes keep Game::drawCrafting); the building blocks "Vitals" and "Pouch"
               (run by "Hud") health, stamina, the quick bar and the pouch of resources ("Health and quick bar",
               "Slot of the quick bar", "Pouch of resources", "Resource of the pouch": the places the game lays
               out - Game::vitalsLayout/pouchLayout, fillVitalsFrame -, a rune that reads one draws that itself:
               ScreenGraph::drawsVitals/drawsPouch, parts 1 and 3 leave it out); the rune "Aim" (Basics uses it)
               the cross in the middle ("Target ahead", {target}, {target_hint}; Game::aimTarget;
               ScreenGraph::drawsAim);
               the graph runs also while it is not seen - behind the bag - so the parts are known) or places
               them itself ("Draw a part of the built-in HUD": the game draws the part into an
               overlay of its own at its usual place, Game::drawHudPart via ScreenParts, and the graph moves the
               box around it to an anchor – anchor 0 leaves it where it is; the game then leaves that part out).
               A world without a project gets "Hud" of the package "Standard" as well. The
               screen (event "Draw the screen") is drawn at the scale of the HUD (kHudScale = 0.7 of that of the
               menus, Game::hudScale), the menu at the scale of the menus (Game::uiScale). The screen rune is drawn also while the mouse is free (under the menu; inside the editor
               after the first Esc) – a game in 2D is nothing but this picture. The lines at the top left
               (Game::drawPerformance, on top of everything) are the performance in every game; weather,
               and connection only in a world without a project – they are facts of a game, a project shows
               what it wants with those nodes)
src/ui/        Ui (immediate mode widgets, UiColor; focus(-1) = nothing selected, typing(); textField with caret and
               selection: arrow keys, Home/End, Ctrl = by words, Shift selects, click/drag/double click, Ctrl+A/C/X/V,
               long text scrolls with the caret – state of the one field with the keyboard in Ui: textOwner_ and text_;
               focusNextText for renaming in place), TextEdit (the editing of one line itself: caret, selection,
               clipboard, mouse, scrolling, drawing – Ui::textField uses it, and so does a field that must read the
               keys before the widgets, e.g. the search of the editor's drop-down list), CharacterScreen (shows what the items of the
               project need: slots of the body, of the hand, the bag, the stats), ItemIcons
src/scene/     LiveObjects (what the logic of a match moves, turns, hides: SceneEntity::live/usable/rune, scene lines
               "live ID", "usable ID", "hint ID TEXT" (what using it does, at the cross: GameUi aimTarget, Doing::Use),
               "logic ID PATH"; an object takes everything below it in the tree along. Shared:
               the server decides the state – offset from the place in the scene, turn, hidden – and sends it
               (ObjectsMsg: 20/s while one moves, otherwise 1/s and on a change), both apply it to their copy of the
               scene and collide with the same boxes/shapes (LiveObjects::boxes/shapes with their velocity:
               rideAlong in PlayerMovement.cpp carries who stands on them; free movement stands on shapes, the side
               view on blocks). The fixed parts leave live objects out (SceneEntity::moves; Scene::blocks/shapes,
               appendSceneStatic), the client draws them per frame (appendSceneLive – geometry built anew per frame,
               so keep live objects few and small). Events "Player uses an object" (E, action UseObject, within
               reach), "Player touches an object" (only computed if a rule asks: wantsTouch_), "Object arrives";
               the node "Change model of an object" gives one another model file of the project (ObjectsMsg::Object::model);
               not saved: every start of the map begins with the objects as built. At most kMaxLiveObjects (64).)
               Scene (shared, b3d_common): scene/map as in Unreal/Unity – terrain as its own map (HeightGrid,
               world/HeightGrid.h, 2.5 m grid like the fine terrain grid; Terrain/World have their own constructors for
               it: without mountains around, pond, waters and plants) or seed mode (a landscape of the project from a seed), plus placed
               objects in the scene tree (parent, position x/z + rotation relative, height above the ground – the
               heights of grounded parents add up, so lifting a group lifts everything in it; not grounded = fixed height
               above the parent; Scene::setGrounded passes the kind on to everything below the object, which keeps its
               height as a number: a group off the ground has the shape it was built in, whatever the terrain). Asset
               catalog assetCatalog(): plant (AssetKind::Tree, key "plant": a species of the project by the name of its
               template, SceneEntity::templateName; older maps with "tree.NAME" load as the template of that name), models
               (model.bed, model.banner, model.crystal = a crystal on a stone base, only to look at), torch (light.torch),
               spawn point (spawn), enemy spawn point (enemyspawn: nothing in the game, a marker in the editor), structure (AssetKind::Structure, key "structure": a thing
               with health from a template of the project, rules/Structure.h – see src/logic),
               enemy (AssetKind::Enemy, key "enemy": names a template of the project by name,
               SceneEntity::templateName, line "template ID NAME" – values and look come from the project; editor and
               scene alone show it as a standing figure, game/SceneObjects appendSceneEnemies, in the match it is a
               guard of the server), gathering spot (AssetKind::Resource, key "gather": a template of the project too,
               rules/Resources PlacedGather), group, blocks (AssetKind::Block, block.grass/block.stone: cubes of
               2 m in the grid, sceneBlock/Scene::blocks -> BoxCollider at server and client; level of the side view),
               pickups (AssetKind::Pickup, pickup.spring and pickup.box = an item box, Scene::pickups; whoever
               touches one – any movement, a vehicle with any part of its body – takes it, Server::updatePickups: event
               "Player picks something up" with its kind, back after the seconds its character says (vital spring_back 20 / box_back 5); what it gives
               is up to the rules), boxes of mist (AssetKind::Fog, key "fog.volume", category Light: size like a
               volume, file line "fog ID RRGGBB DENSITY" = SceneEntity::fogColor/fogDensity; Scene::fogs -> SceneFog,
               game/SceneObjects appendSceneFogs -> FrameData::fogVolumes; only to look at), volumes (AssetKind::Volume, key "volume":
               invisible box, SceneEntity::size = width/height/depth, file line "box ID W H D"; Scene::volumes ->
               SceneVolume with contains(); the logic names a volume by the name of its object: the server
               (ServerMatch.cpp updateVolumes, one bit per player and volume, at most kMaxVolumes) reports
               event.volume_entered / event.volume_left, node player.in_volume asks; e.g. with player.defeat a zone in
               which players die. Only the editor draws their edges; server API `volumes`; in the logic inspector the pin
               "Volume" is a list of the volumes of the map, the one selected in the scene first: Editor::volumePicker),
               roads (AssetKind::Road, folder "Roads"; Scene::roads -> SceneRoad: a centripetal Catmull-Rom spline
               (roadSplinePoint: no overshoot where points stand unevenly far apart; an open road runs straight beyond
               its ends) through the
               objects "road.point" below the road in the tree, in their order – fewer than two: a straight piece –,
               sampled every kRoadStep, on the terrain plus a lift, a little more where it passes over itself again at the
               same height (a level crossing: no flicker); file line "road ID WIDTH CLOSED". The height of its points
               above the ground lifts it: a monotone cubic curve along the road through those heights (roadSlopes,
               Fritsch-Carlson – the slope never jumps and the curve never overshoots: ramps begin and end gently, the
               top of a bridge is a crest; SceneRoad::raised). A raised
               road carries players and vehicles (groundHeight), has rails from kRoadRailFrom and below it a dam nobody
               passes – except where a lower road runs beneath (SceneRoad::underpass; PlayerMovement resolveRaisedRoads,
               the same rule): a bridge; appendRoadDam draws dam, deck, rails and the faces at the opening. Where a spot
               lies relative to the roads is asked per pass (rules/PlayerMovement.h roadSpots -> RoadSpot: the nearest
               point of the center line of every run of pieces within reach; RoadSegment::road/along tell the pieces of
               one road and the way along it) – never against single pieces: the piece ahead on a ramp lies higher and
               would count as a wall or lift the figure in steps. game/SceneObjects appendRoad
               draws one ribbon with curbs, edge lines and a dashed center line; Scene::roadSegments -> MoveObstacles::
               roads on server and client: driving beside every road is slower (DriveRules::offroad, "rule offroad");
               no grass under roads, shapes and blocks on the ground: Scene::grassBare. Editor: "Add point" in the
               inspector of the road (Editor::addRoadPoint), the points as posts in the picture, moved like objects),
               shapes (AssetKind::Shape, folder "Shapes" of the asset browser: shape.box/wedge/stairs/sphere, ShapeKind = sub; blockout bodies of
               any size: SceneEntity::size, look (ShapeLook: stone, wood, grass, sand, metal, plaster, brick, asphalt,
               red paint - paints of game/SceneObjects) or a material of the project instead (SceneEntity::material,
               file line "surface ID NAME": a template of the base type "material" with its own images, see
               models/Materials below; without one of that name the shape shows its look), steps, corners = height of the top face at its four corners
               as a share 0..1 – a wedge is a box with the front corners at 0 –, solid; file lines "box", "shape ID LOOK
               STEPS C0..C3", "ghost ID" = without collision, also for blocks and loose objects ("fixed ID": a loose object
               standing like a block). sceneShape gives the parts (stairs one per
               step) as rules/PlayerMovement ShapeCollider: drawn by game/SceneObjects appendShape (top face as the same
               two triangles 0-1-2/0-2-3 as shapeTopAt) and collided with via MoveObstacles::shapes – only players (like
               the beds; enemies and their pathfinder do not know them yet, nor does the side view): low edges up to
               kStepUp and gentle slopes are walked onto, you stand on top; Scene::shapes on server (Server::shapes_,
               log "N shape parts with collision", server API `shapes`) and client (Game::sceneShapes_)). Built-in example scene "Sprunglauf"
               (folder scenes of the example; loadSceneNamed/listScenes know it as long as none of the same name lies in
               the user's folder); "terrain custom EDGE flat H" = flat map without heights.bin, "terrain custom EDGE none" = no ground
               at all (Scene::noGround: the world's grid lies Scene::kNoGroundHeight deep, nothing drawn, objects count
               from y = 0; the server defeats whoever falls 10 m below the lowest part, Server::fallDepth_). File:
               userDataDir()/best3dgame/projects/PROJECT/scenes/NAME/scene.txt (+ heights.bin; sceneDirFor(name, project),
               loadSceneNamed(name, error, project): the project's own, then the older shared folder userDataDir()/scenes,
               the built-in examples, any other project). Game: best3dgame --scene NAME (locally,
               Game::loadScene; trees in the World, the other objects from game/SceneObjects – shared with the editor:
               the unmoving uploaded once, torches/models per frame; start at the first spawn point). The editor's
               "Play (F5)" saves and starts the game like that (output in editor/play.log).
               Map of a match: if the project of the world names a scene (Project::map), the server builds
               the world from it (Server::scene_, Scene::makeWorld: own map or landscape from the seed of the scene + placed
               trees; in a landscape the trees of the seed give way to what the map places - Scene::treeClearings,
               World::clearTrees, the editor shows the same; its settings from Project::worldSettings, area at most as large as the map) and reads what it
               prescribes for the match: spawn points, enemy spawn points (World::places = MapPlaces –
               defaultStart/enemySpawnFor in rules/Match: number 1 the first, then in turn - the number is an input of the nodes "Place enemy spawn point" (mark on the minimap, optional camp) and "Start wave"; startSpawn), structures
               (Scene::structures -> Server::placeMapStructures), guards
               (Scene::enemies -> Server::placeGuards) and gathering spots (Scene::resources -> generateResources(world,
               placed); own map: only these). New world: time of day of the scene. The clients load the scene from the
               server when connecting (net/Content) and build the same world with the same code – therefore only fix
               the order of trees and gathering spots (numbers in the network) in Scene. In the picture the client
               then leaves out what is state of the match (appendSceneStatic/Dynamic with match: structures, gathering
               spots, enemy spawn point and placed enemies come from the server); the unmoving of the scene and the structures
               that are building pieces share one mesh (Game::uploadBuildingMesh). If the scene is missing: message, the
               landscape of the project from the seed of the world applies
src/scene/     Scenes as plans: a project may have more scenes than its map - levels, rooms, waves - and its rules read them
               (server only; the clients see what the rules make of it). A type of the project with the word `placed`
               (`type KEY NAME placed`, in the editor "Stands on maps") has templates one puts on a scene: each is an
               object of the kind AssetKind::Marker ("marker") with template, place, size (its fields "width" and
               "height" at first) and direction. The game never draws it; the editor shows the first picture its
               template names. `scene.count(SCENE, WHAT)` and `scene.object(SCENE, WHAT, N)` (countSceneThings,
               sceneThing: found, place, width, height, looks left) read them; WHAT is a template, a type or the name of an
               object. `scene.ground(SCENE)` is the size of the ground. A field of the kind "scene" (PropertyKind::Scene) names a
               scene in a template: renaming the scene renames it there too, and the editor does not delete a scene a
               template names, nor a template that still stands on a map (renaming one changes the other maps at once). The server keeps the scenes it has read (Server::planScene). "Play" on such a scene
               starts the project with it (--try-scene, ServerConfig::tryScene): `scene.is_tried(SCENE)` tells the rules
               to begin there, and nothing a project keeps for good is written in such a run (Server::keepVariables)
src/editor/    EditorFlat.cpp: a map in 2D in the editor - the same picture as the game (FlatView, between the panels,
               the renderer draws no world: FrameData::screenOnly), a faint grid of the cells; the right button drags
               the view, the wheel zooms about the mouse (FlatCamera::pixels 0.5..12; a scene with painted ground opens
               with all of it in view, and with the cards of the things that stand on it). groundUnderCursor and pickEntity
               answer in the plane (flatPoint, flatPick: the smallest box under the mouse), so placing, selecting, the
               volume pick of a rune and the script step "place" work as in 3D; placeAsset puts a block into the cell
               under the mouse and other objects onto the block below; dragging moves the selection (blocks by cells,
               others by 0.25 m; Esc puts it back: grabs_). The view bar names "Map in 2D" (no gizmo) and has the
               tool "Paint ground" (tool_ Sculpt, EditorGround.cpp): the ground of pixels (world/PixelGround) with its
               own row of tools in the inspector - brush, line, shape (corners or curve, rough edge), fill, smooth,
               roughen, select (move, copy, mirror, delete, clipboard) and clean up -, a preview of what each will change
               and a cursor with its size; the inspector also adds a ground where the view is (addFlatGround), moves
               and sizes it (reframe keeps what overlaps), names the pictures of its materials (fill and what grows on
               top) and removes it. What a tool does to the pixels stands in world/PixelEdit (b3d_common, no editor in
               it): every tool makes a Patch - a material per pixel of a box, or "keep" - that can be shown first and
               that apply() writes, noting one change for all of it (the look composes only that box). Undo keeps of the
               ground only what changed (pixeledit::note: the box, in runs); the scenes of its steps hold no pixels
               (PixelGround::dropMapPixels), and the text it compares leaves out the rows (Scene::text(false)).
               New scene: "Terrain: Map in 2D" (Scene::flatMap: a floor of grass blocks and a start).
src/editor/    Editor (program best3dgame_editor), one class in several files. It starts with the project selection
               in a small window of its own (kLauncherW x kLauncherH units, like the launchers of other engines;
               Editor::fitWindowToPage makes the one window small while the selection is shown and gives it back the
               size of the editor – maximized as it was, "editor-size" in panels.txt – when a project opens;
               platform/Window::resize). The window appears with its first picture (Window::setShowLater, reveal). A
               project opens behind a loading screen in the window as it is (beginOpening, updateOpening, drawOpening:
               its picture, name and progress): one step between two pictures (readProject, showProject), then
               kUnseenFrames pictures of the editor drawn under it, so what they load is there; only then the window
               takes its new size, off the screen until its first pictures are drawn (Window::holdBack - Windows would
               stretch the old picture meanwhile). The log names the times ("window there after", "project open after").
               What the first world needs is computed beside the selection (Renderer::precomputeWorld,
               preloadImportedModels). EditorProjects.cpp: the projects as cards with a picture and their name (the
               ones opened last first; the built-in examples nobody changed lie in the folder "Templates" among them,
               openTemplates, shownProjects), a search above them over both, a right click (or "More ...") = menu: open, show the
               folder, duplicate (the whole folder), remove its own picture, delete / reset to the example; new
               project: empty (Project::empty, the default) or a copy of an example (a map it brings is copied as a
               scene of the project's name); button to the options; at the bottom the folder of the projects with
               "Change ..." (logic/Project.h setProjectsDir: kept in userDataDir()/best3dgame/projects-folder.txt,
               so game and server find the projects there too; a folder dropped onto the window does the same).
               Projects that lie elsewhere (a checkout of its own, another drive) are added by their folder - button
               "Add project" (the dialog of the system, platform/Window::chooseFolder; a field to type the path where
               there is none, as in a hidden test run) or the folder dropped onto the window - and stay there
               (logic/Project.h AddedProject, userDataDir()/best3dgame/added-projects.txt, one path per line;
               projectDirFor finds them by the name in their project.txt, so game, server and scenes need nothing
               more). They have a button "Remove from the list", never the deletion of the files; renamed in the editor
               they keep their folder (followProjectName, setOpenProject). A name exists only once: a second one is refused, also
               when the open project is renamed (nameTaken: nothing is saved over another project).
               Pictures of the projects: the user's own (an image file dropped onto a card, or "This view as the
               picture of the project" in the inspector of the scene: preview.png/.jpg/.bmp in the folder of the
               project) or else the view of its scene the editor takes on Ctrl+S, when the project is closed and
               when the editor is left (Editor::wishPicture/updatePicture: a capture of the frame without the
               interface, cut to the scene; userDataDir()/editor/previews, keyed by the place of the project; what belongs
               to the picture of a map or game in 2D, which is all overlay: Overlay::markPicture). A project that is all screen
               has no scene: its page "Screen" gives a first picture, and the game takes one ten seconds into its
               title or a match (Game::updateProjectPicture, also played in the editor; never over the view of a
               scene). Or else
               the cover of a built-in example (assets/projects/FOLDER/cover.jpg, taken from the game itself by
               tools/cover_pictures.py; no player downloads one and no copy of the example gets it). Any project brings one: the file preview.png, .jpg, .jpeg or .bmp
               beside its project.txt, best 640 x 360 (cards show 16:9, the middle is cut out). One function for the
               editor and the menu of the game: logic/Project.h projectPicture. The pictures lie in the image atlas from kPreviewStripTop (cells kPreviewW x kPreviewH, 30 of them; the atlas is
               2048² since). Everything else needs an open project.
               Building blocks of its interface lie in src/editor/ui (theme, icons and their SVG reader, dimensions
               and text helpers, context menus/explanations/key wait, drop-down list); the workspaces and pages that use
               them stay in src/editor.
               Frame of the window (EditorChrome.cpp, dimensions ui/EditorLayout.h): own title bar (drawTitleBar: on the
               left the button "Project: NAME", "*" = unsaved – it opens the project menu, EditorMenu.cpp: save, undo,
               redo, play, project selection, projects opened last, folder of the project, options, quit; while the menu is open
               Input::swallowFrame hides mouse and keys from everything below, so updateMenu runs first in the frame
               and drawMenu last), main bar (tabs – EditorTabs.cpp –, "Save" = scene and project
               (saveAll, Ctrl+S), "Play (F5)" = play(); the arrow beside it chooses how the game starts – Editor::PlayMode: in
               the editor, a window, full screen, or online with a local server and two players – and that choice is what F5 does
               (saved as "play-mode"); while a game it started has the focus the editor draws ~15 pictures per s), the workspace between contentTop() and contentBottom(), status bar (say() = message,
               hint_ = what mouse and keys do here, figures_ on the right). Areas have a title strip (panelHeader); what is
               longer than its area is a scrollArea() (EditorChrome.cpp: mouse wheel and a bar that can be dragged, used
               by every list and page except the drop-down lists that pop up); every
               edge between two areas is a divider() the user drags – sizes per kind of tab in size_[] (Editor::Size),
               saved by name in userDataDir()/editor/panels.txt together with the options, the projects opened last,
               "maximized" and "monitor" (not in test runs). Options (EditorMenu.cpp drawOptionsPage, a page of its own
               with the scene running next to it): theme, language, interface size (50..200 %; Editor::s() is a fixed
               size like in other tools: Window::displayScale times this option, one unit = one pixel at 100 % – a
               larger window shows more, only a window too small for the layout shrinks it; key "interface-size"),
               font size (Overlay::setTextScale – rows keep their height, so texts must be fitted: fitText/wrappedText), graphics
               of the scene in the editor (Editor::Gfx: shadows, antialiasing, render resolution, reflection, clouds,
               light shafts, bloom, occlusion; -1 = as the renderer starts), "open the last project at the start". Steps that would discard unsaved work need a second click
               (confirmed()). Colors: ui/EditorTheme.h – themes graphite (default), slate, light, bronze (= the look of
               the game); all editor code takes colors from th(), the widgets from UiTheme (Ui::setTheme); the editor
               draws text without shadows except in bronze (Overlay::setShadows).
               Icons (ui/EditorIcons.h, enum Icon; Editor::icon/iconCentered with a color of the theme): drawings are SVG
               files in assets/icons (24 x 24 grid, outlines of width 2 – as Lucide/Feather, README there), embedded by
               CMake (EDITOR_ICONS) and read by an own small reader (ui/SvgIcon.h: path, line, circle, rect ...; no
               library). They are rasterized in the pixel size of the interface (kIconSize units; anew when it
               changes) into the strip of the image atlas below the thumbnails – do not build symbols from rectangles.
               The strip has 64 cells: every icon small, and large only those the cards of the asset browser show
               (kLargeIcons in ui/EditorIcons.cpp; an icon without a large picture is drawn small there). What an
               object is shows an icon of its kind (Editor::kindIcon(AssetKind): tree, light, spawn point, volume,
               group, gathering spot, building piece, road, pickup, structure, enemy spawn point, loose object ...) – in front of
               every row of the list of the objects and on the cards of assets without a thumbnail (group, volume).
               Bars are compact (ui/EditorLayout.h: title 24, bars 26, rows 22 units; buttons in a bar leave kBarGap,
               their label kButtonPad; Editor::dropButton = a button that opens a list). The mouse cursor shows what
               dragging does (Window::setCursor, CursorShape: double arrow over a divider, four arrows while a row, card
               or tab is moved).
               Linked prefabs (scene/Prefabs.h, shared; editor: EditorPrefabs.cpp): a prefab of the project
               (ProjectAsset "prefab", file runes/PATH.prefab = its objects as a small scene) is placed as an instance
               – a group that names it (SceneEntity::prefab = path, prefabStamp = FNV-1a of the state of the prefab
               its objects are; scene line "prefab ID STAMP PATH") with the objects below it. The scene file holds the
               objects too, so a scene alone is complete. syncPrefabs fills every instance whose stamp is not that of
               the prefab anew (new numbers for its objects; instances inside a prefab too): the editor for the open
               scene (opening it, after "Update the prefab from this"), the server for the map of a match when it
               loads it (Server.cpp loadMap, log "Map: N prefab instances filled anew") – the clients get the map like
               that. Making a prefab ("+ New" in the asset browser, script `asset-prefab`) turns the selection into
               its first instance; its card places more. Changes inside an instance stay local until the prefab
               changes; the inspector of an instance: "Update the prefab from this" (the instance becomes the prefab,
               Editor::prefabTextOf), "Reset", "Unlink". Script steps: `prefab-update ID`, `prefab-reset ID`,
               `prefab-unlink ID`. Renaming or moving the card keeps the instances of the open scene
               (Editor::prefabPathChanged); instances in other scenes then name a prefab that is gone and keep their
               objects.
               Keys and mouse (EditorHelp.cpp): F1 shows one page above everything with what mouse and keys do in
               the scene, the asset browser, on the canvas of a rune and everywhere (updateHelp first in the frame,
               drawHelp last; F1, Esc or a click close it; script step `help`). It lists the hints of the status bar
               part by part – a hint that belongs there is a constant in ui/EditorHints.h (trKey, parts separated by
               "  ·  ") used by both. The inspector of the scene only has a button for it.
               Autosave and recovery (EditorRecovery.cpp): while there is unsaved work a copy of the project and
               the open scene is written every two minutes into userDataDir()/editor/recovery/PROJECT (only when a
               step of the history was added since the last copy – Editor::editCount_ – and nothing is being dragged
               or typed; ~35 ms for the example "Runen"); the files of the project stay untouched. Saving, closing the
               project or leaving the editor removes the copy, so it only remains after a crash: a project opened with
               one shows a strip at the top of the workspace (updateRecoveryBanner first in the frame, drawn last) –
               "Restore" takes the copy as the unsaved state, "Discard" deletes it; until then nothing overwrites it.
               Test runs write no copy on their own and end like a crash: script steps `autosave`, `recover`,
               `recover-discard`.
               Asset browser (EditorAssets.cpp): three tabs at the left of its strip (Editor::AssetTab, saved as
               "asset-tab"). "Geometry" and "Gameplay" are the assets of the engine – the same in every project, not
               stored in it – in the fixed categories of the catalog (AssetDef::category; Editor::engineTabOf: spawn,
               volume, enemy spawn point, group, pickups, the enemies and the structures go to Gameplay, the rest to Geometry; the category
               "Templates" there shows the templates of the project (a card places an enemy or a structure, by its base type); cards AssetEntry Engine, path "engine:KEY",
               Editor::engineEntries, in the order of the catalog); below them a category per type of templates that are not
               placed as an asset (items, recipes, the project's own types: Editor::templateTypes, "type:KEY"). The
               explanation of a template's card names the first values that differ from a fresh one of its type, the
               same for every type (Editor::templateFacts). "Project" is what the project itself consists of,
               in its folders (Project::runeFolders): runes, templates (AssetTemplate::folder), scenes, prefabs and model
               files (Project::assets = ProjectAsset: path in the project + key; project.txt "asset PATH KEY",
               "template-folder NAME FOLDER" - only what the user has put into a folder). Older projects listed the engine's assets there too: loading drops
               them and the folders that only held them (Editor::dropEngineAssets; saved so with the next save). Left of
               the cards the folders as a tree (Editor::drawAssetTree; in the project with arrows to fold, a card dropped
               on a row moves there, right click = menu of the folder; in an engine tab "All" and the categories; its
               width is the size "assets-tree"). Strip: tabs, the path (every part a button), search, in the project
               filter, order and "+ New"; below it the cards (AssetEntry: Folder/Rune/Template/Asset/Scene/Engine; names
               unique within a folder):
               click = choose (the inspector shows it: drawAssetInspector/drawRuneInspector) and arm an asset or
               template for placing, double click = open, right click = menu (rename, move to, delete; on empty space:
               new folder, rune, character, camera, HUD, enemy template), dragging a card onto a folder card or a part
               of the path moves it, into the scene places it; F2 renames in place, Del deletes. Editor::renameEntry/
               moveEntry/deleteEntry do it for every kind of the project (moveFolder, moveRune, renameTemplate:
               references follow); an asset of the engine is only placed. A scene is a folder on disk:
               renaming, duplicating and deleting it (EditorSceneFiles.cpp: Editor::renameScene/duplicateScene/
               deleteScene) work on that folder right away and are not undone with Ctrl+Z – deleting asks with a second
               click and refuses the map of the project and built-in examples; the map of the project, the folder of
               the card and the open scene follow a new name. A fourth tab "Favorites" shows the cards the user
               marked with the star in a corner of a card (or the menu of the card) and, as its second list, what was
               used last (placed or opened, the newest first, Editor::noteAssetUsed) – cards of any tab, per project,
               kept with the settings of the editor (dropUsed_ "asset-favorites:PROJECT" / "asset-recent:PROJECT",
               keys as cardChosen_; renaming and moving keep them: Editor::assetPathChanged). F2 and Del only act in
               the tab of the project. Objects placed from an asset are named like
               it (placingName_). Search and filter in the strip: with a text in the field or a kind chosen (AssetFilter)
               the cards are everything of the tab that fits – in the project from all folders (Editor::searchEntries;
               the folder or category of a result stands on its card). Order of the cards in the project: name A-Z, Z-A
               or kind (Editor::sortEntries, folders always first; saved as "asset-sort").
               The mouse resting on a card shows its whole name and what it is (Editor::entryTip: content of a folder,
               nodes and use of a rune, values of a template, key and purpose of an engine asset, objects of a prefab,
               size of a model file, kind of map and objects of a scene). Explanations at the mouse in general:
               Editor::tip(key, title, lines) in every frame the mouse is over the thing, drawn last by drawTip
               (ui/EditorPopup.cpp; after kTipDelay, at once when coming from another explanation).
               The folders shown before are a history as in a file manager (assetBack_/assetForward_; drawAssets
               notices a change of assetFolder_ itself): the side buttons "back"/"forward" of the mouse over the area
               or Alt + left/right go through it (Editor::assetGo); "back" leaves a search. The side buttons arrive
               as the keys VK_XBUTTON1/VK_XBUTTON2 (platform/Window*, Input::wasKeyPressed).
               The files of the folders "images" and "sounds" of the project are cards as well (EditorMedia.cpp; virtual
               folders ":images"/":sounds", paths like ":images/NAME.png", AssetEntry Image/Sound): thumbnail and size or
               waveform, length and play button. A worker thread reads and scales them (the file is read in one go under a
               lock that renaming and deleting take too); 128 px thumbnails lie in an LRU cache in the lower half of the
               image atlas, the large view of a double click there as well. Rows that changed go up with the next picture
               (HudRenderer::queueImageRows), nothing waits for the GPU. Editor::mediaUses is the one walk over templates,
               runes, scripts, prefabs, the project's own scenes (never the shared folder) and pixel pictures behind "Used by", the question before deleting and renaming.
               Renaming and deleting work on the file at once and are not undone: renaming saves what it changed and
               starts the history anew. A name a script puts together at run time is not found. Files a built-in example
               brings can only be looked at. The same thumbnails stand beside every image field of a template (a click opens
               the large view), in the image cells of the table of a type and on the card of a material.
               Assets of the project itself (ProjectAsset::key/data): a prefab (kPrefabKey; "Save as a prefab" in the menu
               of a row or "+ New": the selected objects with everything below them as the text of a small scene,
               file runes/PATH.prefab; placing puts copies into the scene – they are not linked) and a model file
               (kModelFileKey, data = its name in the folder "models": drag a .glb onto the window – Window::
               takeDroppedFiles, Editor::importModelFile copies it there – or "+ New" -> "Model files of the project";
               placed as an object of the kind ModelFile with SceneEntity::model; drawn by appendSceneDynamic with the
               list of loaded model files (templates first, then the scene's: Editor::reloadProjectModels, Game::
               loadProjectModels/loadSceneModels, Server::buildContent sends them to the clients). The editor
               tests the actual triangles in model space after a bounding sphere check for selection and placement.
               Ordinary models are decorative. Grid models have a box for collision (switchable), tree clearings
               and grass. The scene stores `grid ID X Y Z PITCH` with integer counts and pitch in metres, so the
               server knows the dimensions without reading glTF. The origin is at the centre of the base.
               The scenes of the project are cards too (EntryKind::Scene: open, use as the map, move to a folder –
               Project::sceneFolders; "+ New" -> "Scene ..." leads to the page with the form).
               Drop-down lists (ui/EditorDropList.cpp, Editor::dropField + DropItem): the building block for choosing one
               of many values, as the <select> of a web page – the field shows the value, the list opens below it over
               everything (updateDropList first in the frame, drawDropList last, also in tab windows), check mark at the
               value that applies, a search field on top, keys, wheel; entries marked as an action (with an icon)
               stand above the values, then "Recently used" (the last 3 values chosen in lists of the same usedKey –
               the volumes: per project –, saved in panels.txt as "used KEY<tab>VALUE"). Use it for new choices instead of rows of buttons; Editor::dropRow is the same as a framed row with its label like Ui::choice – every choice among names (runes, templates, objects, model files, the options of a property, figures; Editor::pickName) is one, the arrows of Ui::choice stay for a few fixed levels (brush, movement, view, kind of a phase, options of the editor). The pin "Volume" of the
               logic uses it (EditorRunes.cpp) with the action "Pick in the scene" (opens the map, the volume under
               the mouse glows, a click sets the pin and the rune tab comes back).
               Sounds are heard in the editor (EditorMedia.cpp, Editor::toggleSound): a play/stop button beside every row
               where a sound is chosen (template fields of the kind sound, the node pin "Sound", cells of the table of a
               type) and in the drop-down list of sounds (DropItem::sound). It uses audio/Mixer, SoundBank and
               AudioDevice as the game does; the device is opened with the first sound, a machine without one only logs
               it; the volume is that of the game's settings.
               Context menus and renaming in place (ui/EditorPopup.cpp): openPopup(items) at the mouse (PopupItem: label,
               shortcut, action; a heading; a row of colors), updatePopup first in the frame / drawPopup last (it takes
               the input like the menu of the title bar); beginRename(key, text) + renameField(key, ...) where the name
               stands. Names in the inspector: Editor::nameField (keeps what is typed until Enter or leaving the field).
               Numbers: Editor::numberField – dragging left/right on its label changes the value (faster for large
               values, Shift x10, Ctrl x0.1; the mouse cursor shows it); vectorRow puts three of them into one row
               (position X/Y/Z – Y is the height –, width/height/depth of a volume or shape).
               List of the objects (EditorSceneTree.cpp): rows can be dragged – onto the edge of a row = in front of or
               behind it, onto its middle = into it (Scene::moveInTree; several selected rows move together) –,
               renamed in place (F2) and colored (right click; SceneEntity::color, kRowColors in ui/EditorTheme.h). Rows
               with children fold (treeFolded_), a field above the list filters by name, and every row has an eye and
               a lock: hidden objects are left out of the picture (Editor::shownScene = a copy without them, also for
               the trees), locked ones are not selected by a click into the scene – both with everything below them
               (updateTreeFlags) and only for the session (not saved, not undone). An object selected in the scene
               comes into view in the list (revealInTree).
               Copying objects (EditorClipboard.cpp; Ctrl+C/X/V, menu of a row): the selection with everything below
               it becomes a small scene of its own (Editor::clipOf: top objects with their pose in the world), its
               text goes to the clipboard of the system – pasting works across scenes, projects and editor windows
               (insertClip; at the mouse if it points into the scene). A frame dragged in the scene selects what lies
               in it (updateMarquee; not groups, hidden or locked objects).
               Undo and redo (EditorHistory.cpp; Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, project menu): no tool reports its
               changes – whenever input has come to rest (updateHistory: not during a drag or while typing) the editor
               compares Scene::text() and Project::text() with the last step and keeps the state before (HistoryStep:
               scene and project as shared copies; heights of a custom map as the patch sculpting changed,
               terrainTouched_). So new tools are covered without doing anything; what is neither in the scene nor in
               the project (camera, selection, options) is not undone. Another scene or project (documents_) starts
               the history anew.
               Tabs (EditorTabs.cpp, Editor::DocTab, tabs_/activeTab_): documents in the main bar as in Unreal or
               Visual Studio – "Project" always first and only as its icon (its name under the mouse; the button of
               the title bar only says "Project", the window title names it), "Scene" always, every rune and template
               opened with a cross to close (or the middle mouse button on the tab); all but the project can be dragged to another place (tabDrag_, moveTab); the kind of the active tab is the workspace (workspace_: Scene, Project, Logic = its rune
               runeOpen_, Templates = its template, Translations); a rune tab keeps the section of its canvas, and a rune opened again
               shows the spot it was left at (Editor::runeViews_, per project and rune, saved in panels.txt as "rune-view").
               A project opens as it was left: its tabs in their order, the active one, the runes in windows of their own,
               the scene, the folder of the asset browser (Editor::Session, per project, saved in panels.txt as "session" when
               the project or the editor is closed and every few seconds something of it changed; what is gone since is left out).
               Tabs in their own window (EditorWindows.cpp, Editor::TabWindow): a rune tab leaves the main window by
               "Open in its own window" (right click on the tab) or by dragging it down out of the bar, and comes back
               by "Into the main window"; closing its window closes the tab. It is the same process – one project, one
               history: platform/Window::createExtra makes a further window (the main window keeps pumping the messages
               and hands every window its events; Win32: each has its own window procedure), Renderer::
               addOverlayWindow gives it a swapchain of its own that shows only an overlay (FrameData::windowOverlays;
               drawn into the frame of the main window, one submit and one present for all, MAILBOX so a hidden window
               never blocks – hence only runes: scene and template preview need the 3D picture of the main window).
               The editor code draws into "the current window": window_, overlay_ and ui_ are pointers that
               drawTabWindows sets to the tab window's while it is drawn, and the state of the logic workspace
               (LogicView: rune, section, selection, drags, errors ...) is swapped into the members for that time.
               Code that changes what the main window shows (openTab, enterTab, undo) takes the main window's set back
               for its scope (MainViewScope). A new member that belongs to the canvas of a rune goes into LogicView
               and swapLogicView; every window compiles anew when the project changed elsewhere (projectRevision_).
               Playing in the editor (EditorPlay.cpp, PlayMode::Editor, as Unreal's "Play in Editor"): no second
               program – Game runs embedded (Game(Window&, Renderer&), begin / frame(view, FrameData&) / end; the
               program best3dgame runs the same through Game::run) with the editor's window and renderer in the area
               of the scene, exactly as large as it is shown there (another tab: the whole workspace) – the panels
               around it stay usable; the rules run on its server thread as in single player. In and out quickly: the
               game starts with the mouse; Esc frees it for the editor (the game runs on, Game::pauseMenu_ only on a
               second Esc), a click into the game or any button of a gamepad takes it back (Game::frame), and Start of a gamepad opens and closes the menu directly; while the game has the mouse the editor
               sees no input (swallowFrame after the game's frame). The game draws its HUD into
               its own overlay from 0, 0 (viewWidth/viewHeight instead of the client size), the editor appends it moved
               into the section (Overlay::append) and gives the game the mouse from that corner (Input::setOrigin).
               Ending also gives back what the match drew with (Renderer::releaseGamePictures: the atlas of its pictures,
               the ground in depth; Overlay::release: the layers that still held its body) - hundreds of MB.
               Meanwhile the editor draws only its bars; Shift+F5 or "Stop" ends it (also the game's "Quit" / leaving
               the session), then the editor loads its scene, models and graphics levels into the renderer again.
               Where it starts is the project's (Project::playStart, project.txt `play map|title [PAGE]|save NAME`):
               the map = a test world on the scene being edited; the title = GameOptions::title, the embedded game
               loads the project's title and its background world as the program does and ends only by "Quit" there
               (leaving a match goes back to the title); a save = GameOptions::continueWorld. The window mode passes
               --title-page / --continue.
               It plays what the editor has, unsaved changes included: Project::setInMemory / setSceneInMemory hand
               copies to Project::forName and loadSceneNamed in this process (server thread and game) while it runs.
               New code in Game: never window_.clientWidth() (viewWidth), never window_.requestClose() (quitGame).
               Values of templates act in the running game at once: Editor::updatePlayedTemplates compares the templates
               with those the game has (templateChanges, logic/Project.h) whenever the project changed - form, table,
               undo - and hands the differences to Game::changeTemplates at most ten times per second (see "Values of
               templates while a match runs"). The tab of a template keeps its lists while playing and shows the game in
               place of the preview (Editor::playedCorner): it has keys and mouse while the mouse is over it. What the
               game cannot take over is only counted and named in the status bar. Every value changed since the match
               began has a mark (Editor::playedState, drawPlayedMark; green = acts already, orange = with the next
               start) in the form, the table and the list of the templates. While game_ is there the renderer
               holds the models, materials and screen images of the match: nothing of the editor may upload its own.
               Page Project
               (EditorProjectPage.cpp, three columns, scrolls as a whole): name, map, character and camera
               (choice, open, new; EditorStyleRunes.cpp: the tab of a character is a form – movement, figure, values –
               with "used by": project, open scene; the tab of a camera is the canvas with the nodes of the camera
               side, its view and values in the inspector while no node is selected: drawCameraInspector); game mode name and phases; runes of the project (state of their compilation, add, remove,
               new; the rune of the map if the open scene is it) and templates – a click opens them in a tab.
               The texts of the project in other languages have a tab of their own, "Translations"
               (drawTranslationsWorkspace; the page Project only says how far each language is): a table with the
               language, a search and "only without translation"; only the rows in view are drawn, Ui::skip keeps the
               numbers of the others so that Tab goes on to them. Undo knows them (projectStateText).
               "Export" and the menu lead to the window of the export (EditorExport.cpp: drawExportWindow over the
               workspace, which is drawn but gets no input meanwhile; the export runs in a thread of its own, its texts are packed and
               shown by updateExport and drawExportResult). GameExport.cpp does it without the editor: the project goes into game.pak, scripts without their comments (test_export links
               it alone): makePlan checks everything that can fail and lists what goes where, exportGame clears a former
               export (only what its files.txt lists), copies, and dressProgram writes icon and version into the programs
               (Windows: resources; Linux: icon.png and a .desktop file). What such a folder is: docs/export.md.
               Editor::compileProject compiles the rune shown (errors at the canvas) and every rune of a match
               (matchRuneErrors_, projectPlayable: F5 only plays without errors).
               Workspaces: "Scene" (EditorScenePanels.cpp, as follows; the strip above the scene names the scene –
               a click opens the list of the scenes: open, new, "use as the map of the project"; without a scene the
               list is shown – except in a game in 2D (screenProject: Project::hasWorld says no – no map and no landscape; its button "Scenes" leads to the list, a scene chosen as the map gives the project a world), where the tab
               is "Screen" and shows drawScreenPage (EditorScreen.cpp; a project with a world opens it from the inspector
               of its screen rune, Editor::screenPageOpen_): the screen rune as the player sees it, run by a
               ScreenGraph of its own with the start values of the variables shown for the HUD - in the shape of
               window and the size of the interface the user chooses (16:9, 21:9, 4:3, a phone; 50/100/130 %),
               alone or with its menu on a page (drawn by an inert Ui: Ui::setInert) - and an editor of where
               its things stand: the preview records what was drawn where and by which node
               (ScreenGraph::setRecording/things; LogicVm::nodeChain = the running node behind the nodes that
               called into it), Project::screenStyle tells which rune each node of the merged graph came from
               (GraphSource), so a click picks the innermost node that belongs to a rune of the project (for a
               thing a building block of a package drew: the node "Run a rune"); dragging, the arrow keys or the
               panel change its fixed x, y and anchor (Editor::screenMove: x and y count from the anchor) - one
               step of the history per drag; the panel shows every other fixed value of the node too
               (Editor::drawNodeValues, the rows of the inspector of a rune). "Add" puts a new thing in the
               middle (Editor::screenAdd: a node that runs last in the event - runLast walks the flow to its
               end, into a free place of a sequence, behind "Done" of a loop, or puts a sequence before a
               branch - and for a page of the menu behind the branch "Page of the menu == N"; in the rune of
               the project that has the event, screenRuneFor), Del removes the picked one
               (Editor::screenDelete: the flow closes around it, the nodes that only computed its values and
               the plain flows at the exits of a building block go with it)), rune and template tabs (EditorLogic.cpp, shared helpers EditorLogicDetail.h: canvas with nodes from the catalog, connect pins by dragging – color =
               kind, right click disconnects; a link dropped on empty canvas opens a list of the nodes with a fitting
               pin, the chosen one is inserted there and connected: EditorLogicSuggest.cpp –; several nodes at once
               (EditorLogicSelect.cpp: logicSelected_ = the one the inspector shows, logicAlso_ the others – Shift or
               Ctrl + click, a frame dragged on empty canvas (LogicDrag::Frame), Ctrl+A; dragging moves them all, Del
               deletes, Ctrl+D duplicates with the links among them; Ctrl+C/X/V: the nodes, their links and the
               variables they name as text of a .rune file in the clipboard of the system (Editor::nodeClipOf/
               insertNodeClip) – pasted at the mouse, also into another rune or project; nodes of another side are left
               out, missing variables come along); the right mouse button moves the section; comments
               (EditorLogicComments.cpp, LogicGraph::comments = LogicComment: frame with a title and a color around
               nodes, rune file line "comment NO X Y W H COLOR TEXT"; only for the reader – the compiler does not know
               them and the styles packed for the clients leave them out, appendText(out, false)): C puts one around
               the selected nodes, a click on its title selects it (commentSelected_, instead of nodes), dragging the
               title moves it with the nodes and comments that lie in it, the corner at the bottom right resizes, a
               second click on the title renames, Del deletes it alone, Ctrl+C/X/D take it with its nodes;
               watching a match played in the editor (logic/LogicWatch.h: a handoff inside the process like
               Project::setInMemory – Editor::startPlayInEditor turns it on, the server notes per rune which nodes ran
               in an event and the values of its variables, Server::noteWatched; LogicProgram::origin/originAlso name
               the node of every instruction, Entry::node/bodyPc the event once its filters are passed;
               LogicVm::setWatched – off everywhere else, one branch per instruction): on the canvas the nodes that
               just ran glow with the flow between them, a number above each counts the events it ran in, the variables
               show their values (Editor::updateLogicWatch, watch_). A rune tab of the main window therefore shows its
               canvas while the game plays (the game runs on behind it without input and picture,
               Editor::updatePlayInEditor); a rune in its own window shows it next to the game. The numbers stay
               after the match until the graph is edited. Only the rules on the server so far (runes of the match, of
               the map, of objects, behavior) – not the graphs of cameras, characters and HUDs.
               LogicWatch also carries the errors that ended an event (LogicWatch::problem, from the scripts of the rules
               and of the screen: path, line, text) to the editor, which leads to the line (Editor::updateScripts).
               Saving gives a changed screen to the running match (Editor::applyScreenScripts, Game::reloadScreen,
               ScreenGraph::reload: compiled first, with errors the old one goes on; buttons keep the numbers the
               server counts them by; the title screen of the project is changed the same way, and Project::setScreensInMemory gives
               it to the next world of the same game); rules begin anew with the next start of the game;
               fixed values in the inspector on the right (nothing selected: name and use of
               the rune), variables of the rune on the left, compile errors red at the node and as a list below the canvas while there are any; templates with properties – the values on
               the left, next to them "Look" (color fields with suggestions, model from the folder models) and the
               preview: the real renderer draws the model in the studio into a section (setSceneRect,
               previewMesh_/previewModels_; a plant: its models beside each other, FrameData::studioTrees, grown anew from
               the values when one changes), it walks and strikes; the explanation of a property appears under the
               mouse; saving into the project, "Play (F5)" starts a new test world with the project). Scene:
               strip of tools, scene tree, inspector, asset browser (per enemy template of the project a card
               with an icon in its colors, drawTemplateIcon – an enemy of this template gets placed, in the picture with
               its look; selected it shows its attention in red and kGuardLeash outside, in the inspector you change
               the template; per plant template a card with its picture in the category "Plants": Editor::refreshPlants
               builds the catalog anew when a plant template changes, and with it the world and the cards;
               the scene is only computed in between: Renderer::setSceneRect – all scene targets in this size, created anew only after 8
               frames of the same size, stretched until then), gizmo at the selected object (EditorGizmo.cpp: drawn in
               screen space via the overlay, W/E/R move/rotate/scale, Shift snaps, Esc while dragging aborts; snapping is also
               a setting at the right end of the strip above the scene (Editor::snapOn_, snapMove_ in m, snapTurn_ in
               degrees; saved as "snap", "snap-move", "snap-turn"): on = the gizmo and placing by click snap to these
               steps and Shift drags freely, off = Shift snaps to them; heights and sizes use half the step, corners of
               a shape a quarter; blocks and building pieces keep their own grid; at a volume
               or shape alone "Scale" shows squares at its sides and corners instead of the axes (as Unity's
               BoxBoundsHandle / the corner mode of Unreal's CubeGrid; Editor::sizeBox, updateSizeDrag ->
               applySizeGrowth): a side moves alone, the opposite one stays, Alt = both; a corner follows the mouse in
               the screen plane and moves its three sides; Ctrl at a golden top corner of a box/wedge raises only that
               corner (SceneEntity::corners); a second click on the selected volume/shape chooses the side or corner
               there (Editor::part_, pickPart): it glows light blue and the gizmo sits at it with arrows along the axes
               of the object (Handle::Part, applyPartMove – a side one arrow, a corner three; the height arrow of a top
               corner of a box/wedge raises only it), Esc goes back to the whole object; the inspector scrolls with the
               mouse wheel when it is longer; placing and moving on the ground land on any object of the scene, not only
               on the terrain (groundUnderCursor: ray against the triangles of meshes_ by object, sceneParts_, the
               selection left out when dragging it; on a wall the object sits at that height, sticking in it), the marker lies on that
               surface; no ring on the ground under the selection (the outline shows it); dragged
               trees stand at the new spot via TreeMotion::placed, the trees are only set up anew when releasing – only
               the positions: Renderer::updateTreePlacements), viewport with fly camera (RMB + WASD/Q/E; no collision:
               it flies through ground and objects), selection of one or several objects (EditorSelection.cpp: Shift + click
               in the picture adds or removes one, in the list Ctrl + click one and Shift + click a range; selected_ =
               the one the inspector shows and the gizmo sits at, alsoSelected_ the others; the gizmo applies its change
               to all of them around that pivot – Editor::grabs_ –, delete/duplicate/"On the ground" to all, "Put into a
               new group" makes them one object), outline around the selection and everything below it in the tree
               (Editor::buildOutline -> FrameData::outline; SceneParts tells which object produced which triangles),
               selecting/dragging, placing by click, terrain brush (raise, lower, smooth, flatten; only the
               rectangle it changed is computed and loaded anew – Editor::noteTerrainChange/uploadTerrain ->
               World::updateTerrainData -> Renderer::updateTerrain: the rows go into a staging buffer and are copied at
               the start of the next frame (TerrainRenderer::recordUpdates), nothing waits for the GPU: < 1 ms instead
               of 60–80 ms for the whole terrain; grass, placed trees and the mesh for ray-traced shadows follow when
               the mouse is released; a change at the edge of the map still loads everything). Thumbnails in the asset browser (EditorThumbnails.cpp): every
               asset on its own on a small map pictured with the real renderer (Renderer::requestCapture/takeCapture:
               grabbed before the HUD), saved in userDataDir()/editor/thumbnails.bin one by one with a key per asset
               (thumbKey: AssetDef + kThumbVersion) – they survive restarts and builds, only a new or changed asset is
               rendered (5 frames), and that behind the project selection (updateThumbnails; steps that build a world
               wait via whenReady). After changed models: increase Editor::kThumbVersion, or --new-thumbnails, or the
               button in the options. 128² into the image atlas of the interface (HudRenderer binding 1, Renderer::uploadUiImages,
               Overlay::image: u from 2 = image atlas); a test run with --screenshot writes it as FILE.thumbnails.bmp.
               Game and editor share everything except main (CMake library b3d_client)
src/models/    PlayerModel/TreeModels (procedural meshes; TreeModels grows the models of a PlantCatalog, one after the
               other, in the two generic ways of world/Plants.h – same numbers and seed = same model –, and draws the
               small picture of a species for its card in the editor, plantPicture; vehicles: appendVehicleModel – the car, or a kart with its
               driver sitting at the wheel (PlayerPose::seated: pelvis on the seat, tilted with the kart, hands on the
               wheel turned by the steering; the sprout: SproutModel appendSproutSeated – built once per step of the
               wheel at 40 % of her segments, SproutModel gDetail/seg, then only moved: ~0.4-0.8 ms per sprout kart in
               the picture instead of 7-20 ms) – with a CarLook per vehicle: it
               leans by the ground under its four wheels (Game::standingAt at carWheelSpot: up a ramp, across a
               slope), out of a bend and with gas and brake, the front wheels turn into the bend and against a slide,
               all wheels roll, flames at the back with a boost, a ring of lights with a shield; computed per frame on
               every client from the states it shows, nothing of it in the network), MonsterModel (the built-in looks of an enemy, template property "look": an upright figure in plain clothes - the players' body from PlayerModel - and a stooped brute; the crystal on a stone base = the built-in look of a structure, the camp at an enemy spawn point
               (MatchState::camp); eyes and crystal in the material "glow" 8 of character.frag; the building pieces among the built-in
               looks of structures are models/StructureModels: floor, walls, door, palisade, workbench on the terrain,
               darker when damaged; recolored and reshaped per enemy
               kind via MonsterPose::style = MonsterStyle of the template – bark/moss in shades of the two base colors,
               the eye color wanders in hue per individual; enemies with a custom model: monsterModelInstance, the rigid
               model bobs, lunges at the blow and sinks at death), PropModels (props: the details of the
               landscape, world/Details.h – from seed, terrain and templates, one fixed mesh up to 180 m around the
               middle; props.vert with wind + character.frag material plant/stone, stones at the pond wet; shadow maps
               without wind, not in the ray-tracing scene. A model of the project is painted at its corners from its
               materials (loadDetails) and becomes part of that mesh: no draw of its own. Limits: one piece per cell of
               3 m, 600 triangles per model file, 900 000 in all - beyond that the mesh is thinned out evenly and the log
               says so. The preview of the editor: appendDetailPreview), ModelKit (shared parts: lofts, tubes along curves, winding and outline hull for
               culled toon meshes), SproutModel (anime figure after a concept image, only in the model viewer;
               toon.vert/toon.frag: cel shading with outline, FrameData::toonObjects),
               ImportedModels (models from Blender as glTF; GltfFile = own reader for .gltf/.glb without a library). The
               engine has no model files of its own: all are those of a project (loadProjectModels), ModelId = place in
               the uploaded list; at most 6 MB per .glb, at the client from the content of the server
               (Game::loadProjectModels).
               Optional glTF root extras.b3dGrid (models/ModelGrid.h, example tools/wohnhaus.py) makes a model
               editable in cells. One indexed primitive, one material. pitch is the cell size in metres. cells, min,
               max, begin and end are triples in XYZ order. On each axis [begin,end) repeats or shortens to fit
               between fixed edge cells. Each row of ranges gives exclusive vertex and index ends followed by
               three slots. Each piece must reference only its own vertices. A slot >= 0 names its source cell,
               -1/-2 attach to the low/high edge, -3 holds position and -4 stretches around the origin. Counts
               are limited to 1..32 and generated geometry to 128 MiB per load. Identical sizes share one mesh.
               Variants follow source files in the model list and share the source texture set.
               Every image is one ModelTexture behind a TextureRef (renderer/ModelData.h, shareTexture stamps an id):
               loading decodes an image once per call however many materials and files embed it (TextureCache, by
               the checksum of the encoded bytes), and the renderer keeps it once in video memory.
               Materials (a project's own surfaces): a template of the base type "material" (logic/Project.h
               MaterialDef, PropertyKind::Image = a file of the folder "images") names up to six images - color,
               normal map, height, roughness, occlusion, metal (one packed glTF image can be named for the last
               three) - and tile size (m per repeat), tint, roughness and metal without an image, relief depth, glow.
               loadMaterials puts them together into the three textures model.frag reads (picture; normals with the
               height in the alpha - from the height alone if there is no normal map; occlusion/roughness/metal),
               each made once per content ("name/size/checksum" of its files plus the values it depends on,
               MaterialSet::made), side by side on several threads, at most 2048 px (ORM 1024). Loading again takes
               over what is unchanged (the editor after every edit: a new tile size reads no file, sameFiles);
               after the upload the pixels are freed (MaterialSet::dropPixels). Shapes of a map name a material
               (SceneEntity::material); game/SceneObjects notes them in a SurfaceBatch instead of the mesh of the
               other objects and buildSurfaces makes one SurfaceMesh (ModelVertex with texture coordinates and
               tangent) with one part per material. appendSurfaceShape lays the picture along the faces in metres
               (texture coordinate = metres / tile size, counted from the origin of the world: two boxes side by
               side show one unbroken wall; a shape the logic moves counts from its foot point). Tile size, tint,
               relief and glow are in the vertices (ModelVertex::maps, parallaxScale, color), not in the textures.
               The game uploads the mesh of the standing shapes once (Renderer::uploadSurfaces), live objects go
               per frame (FrameData::surfaces); the editor builds all of it per frame like its other meshes.
               Models show them too: a material of a model file whose name is that of a material of the project
               takes its three images, tint, glow and relief (depth / tile size unless the file says
               "extras.parallaxScale") from there instead of embedding images (convert in ImportedModels.cpp,
               loadProjectModels(..., &materials); the texture coordinates are the file's, expected to repeat every
               tile size). So the materials are loaded and uploaded before the models (Game::loadMaterials, then
               loadProjectModels; the editor: reloadProjectModels asks reloadMaterials first, and a changed
               material a loaded file names reads the files again - ModelData::materialNames). Which materials a
               map needs is asked the same way everywhere: those its shapes name and those the materials of its
               model files are called (gltfMaterialNames reads only the JSON of a file; GltfFile is in b3d_common
               for it) - the server sends the images of exactly those, the game loads exactly those.
               Online the server sends the images of the materials the map's shapes name with the content (2 MB
               each, like every image; "content installed": only checked) and the templates carry the values;
               server API `materials` (names, images, how many shapes and model files name each; "missing" = named
               by a shape, not in the project). Editor: "+ Material" / asset browser "Material", the images as drop-down rows of the
               template, a preview (block and ball), the row "Material" in the inspector of a shape, a material
               card dropped onto a shape, script step `surface ID NAME|-`; image files are watched (write time,
               once a second), so a picture saved in a paint program shows at once.
               A material whose name ends in "OwnerColor" takes the color of whoever owns the structure
               (kTintMaterial, ModelInstance::tint; the blanket of the example's bed); one part per material (ModelPart, one draw per
               part) with textures base color, normal map and ORM (Blender bake; factors of the material included),
               reduced to at most 1024² when loading. Grid models and relief materials keep up to 2048² for base color
               and normals, with 1024² ORM. For repeating UVs, optional glTF material.extras.parallaxScale
               sets relief depth in UV units (0 by default, capped at 0.05). Use a tangent-space normal PNG
               with linear height in alpha (white at the surface, black at maximum depth). For example,
               0.003 gives 12 mm of depth on a 4 m tile. The effect only offsets texture lookups. If the dimensions of a model change, adjust the collision too
               (bed: kBed* in rules/Match.h)
src/effects/   TorchFire (flame, sparks and point light of a torch from position + server time; who carries a torch
               stands in the equipment), CombatEffects, TreeEffects, VehicleEffects (smoke from the rear tires of a
               vehicle that slides, dust off the road, sparks of a boost – from the states of all vehicles), GrassTrail (grass gives way to all figures: trail,
               straightens up in ~3.5 s; FrameLight.grassBenders -> grass.vert), Ambience (fog banks, birds, insects and
               fireflies as the landscape says - LandscapeLife -, falling leaves of the plants that lose them, rain - streaks in a box around the camera, not under the roofs of Player::obstacles: particles from world cells + server time, therefore the same for everyone without network) –
               purely visual, client-side
src/renderer/  Renderer (2 frames in flight; split up: Renderer.cpp setup/settings, RendererFrame.cpp flow of a frame,
               RendererLight.cpp FrameLight, RendererViews.cpp shadow maps/probe/mirror, RendererScreenshot.cpp;
               shared helpers RendererDetail.h; init makes only device, swapchain and HUD - everything a world is drawn with (passes, pipelines, images of the scene, shadows, probe, ground textures, cloud noise) is made by createScene at the first upload of a part of a world or the first frame that shows one; a frame without a scene for a game in 2D: FrameData::screenOnly ->
               recordScreenOnly, the cleared swapchain image and the overlay, nothing else), Camera, Frustum, SceneConstants, *Data,
               ColorGrading (color table 32³: built in from sliders or textures/grading.* next to the program)
               Depth is reversed (reversed Z: 1 = near, 0 = far, depth test "greater"; perspectiveVk, viewDepth() in
               the shaders), view distance 20 km; shadow maps keep the normal depth
  vulkan/      VulkanContext, Swapchain, Pipeline (shaderFor: shadow variant), Buffer, DynamicBuffer, Mesh, ...
  passes/      *Renderer per object kind (sky, world/water/figures, trees, grass, particles, HUD, FlatRenderer: maps
               in 2D with their light image); ModelRenderer: models
               from files (ModelData.h) fixed in GPU memory with textures (set 2: base color, normal map, ORM - every
               image once in video memory by ModelTexture::id and one descriptor set per combination of three
               images, both counted by their users: parts, models and materials share them; the log line "Models and
               materials: N images in video memory (X MB)" says what they take), the surfaces of shapes covered
               with a material of the project in the same pipeline (uploadMaterials = the table of the materials,
               uploadSurfaces = the fixed mesh, FrameData::surfaces = the one of this frame; one draw per material
               and mesh through an instance that changes nothing, also in the shadow maps, the ray-tracing scene -
               ShadowScene::setSurfaces, and per frame a second geometry of the dynamic BLAS - and the outline), per
               placement an instance with position, rotation, color and size (ModelInstance::scale, also in the
               ray-tracing scene)
               (FrameData::models, one draw per model, up to 250 m), light like the figures (characterlight.glsl,
               model.frag), shadows in all three modes (fixed BLAS per model in ShadowScene); ParticleRenderer:
               one instanced draw, premultiplied alpha, fog reads the depth from SceneCopy (soft particles); also the
               boxes of mist (recordFog, fogvolume.vert/.frag: 36 vertices per box from the vertex index, both sides,
               the shader keeps the far one and gathers mist along the view ray up to the depth of SceneCopy - density
               exponential in the height, a third of the box per e-fold, optical depth top to bottom = the density;
               out through the bottom = solid colour; no depth test; a visible box forces the second pass)
               Phone GPUs (tile-based, Adreno/Mali): discard turns off early rejection, branches per pixel are often
               computed "flat" (both sides always), every triangle runs through the vertex shader twice, and the device
               throttles by ~20 % when warm (measuring runs: pause in between, otherwise they drift).
               Therefore: terrain nodes completely below 30 m with a shader variant without the mountain branch
               (GraphicsPipelineDesc::shaderVariant = specialization constant 2, terrain.frag kTerrainZone); props
               sorted into 32 m cells when uploading and per pass only the cells in the view cone drawn
               (WorldRenderer::recordProps); with shader detail "simple" the full tree level only up to 28 m
               (kSimpleLodDistance).
               Lean path for phone GPUs (Renderer::mobilePath, TargetFormat::mobile; by GPU – Adreno, Mali, PowerVR –,
               on the PC for testing with --mobile 1; the PC path stays untouched): own preset once
               (Game::chooseMobileGpuPreset, mark "mobilepreset" in the settings: without ambient occlusion and light
               shafts, otherwise like integrated GPUs, but full resolution); scene in 32 instead of 64 bits
               (Renderer::kCompactHdrFormat, --hdr32; without alpha if the GPU can draw into it); shading per 2x2
               pixels (VK_KHR_fragment_shading_rate per pipeline, GraphicsPipelineDesc::coarseShading, --vrs: terrain,
               props, grass, leaves and bark after the prepass – edges and depth stay fine); terrain levels with half
               the range (kMobileLodRange, terrain.vert kTerrainVariant bit 1); real trees only up to 70 m
               (kMobileFarStart, treefar.vert kTreeVariant); shadow cascades alternating per frame (near only every
               second). Adreno 750, 3120 x 1440, forest: 54 -> 19 ms.
               TerrainRenderer: CDLOD quadtree up to the horizon, terrain.vert reads heights from two storage buffers
               (set 2, shaders/terrain.glsl), morphing against cracks; normal per pixel from normal grids. Contact
               without screen-space methods: trunk foot grid (TerrainData::trunkCells, trunkFootOcclusion) and grass
               mask only darken the indirect light (lighting(..., indirect) in common.glsl), likewise the trunk foot
               (bark.frag) and blade roots.
               Below every grass tuft: lighting/GrassContact (map 1024² R8 over ±18 m around the camera, a soft spot
               per tuft – grasscontact.vert/.frag, added; redrawn after 2 m of travel or new grass; set 0 binding 3,
               FrameLight.grassContact), terrain.frag takes sky light and sun there up to 15 m (grass casts no shadows
               in shadow maps/RT scene). SSAO hardly hits thin blades and flickered there.
               The ground has seven places, named by where they lie (GroundLook.h GroundZone, terrainmaterials.glsl):
               flat open ground, bare soil, ground under plants, steep rock, loose slopes, high ground, shore. What
               lies there is said by the landscape of the project; the engine only has a standard for each.
               terrain.frag decides where which place is and reads its large-scale colors from GROUND
               (common.glsl GroundLook = GroundPalette in GroundLook.h, at the end of the FrameLight block: colors
               per place, colors and height of the grass, how the far plants and the water look, where the high ground
               begins, tile size and gloss per place) - grass.vert/.frag and water.frag read the same, therefore near
               and far, both shader details and the grass agree. The defaults of GroundPalette are the standard.
               TerrainTextures: the near detail, one layer per place in two texture arrays 1024² with mipmaps. The
               standard comes from textures/terrain/*.jpg next to the program (source assets/terrain, ambientCG CC0, see
               SOURCES.txt; CMake copies them), missing ones are baked (terrainbake.frag); pictures of a project replace
               single layers (setPictures; only the layers that change are filled, before the next frame with a world,
               and the standard is only read if a landscape leaves the place to it). The tiles only provide the detail
               (picture / its mean), transitions by height.
               The ground of a landscape: GroundDef (logic/Project.h, Project::groundDefOf) = the properties
               ground_flat ... ground_shore (each a material of the project, empty = the standard), high_ground, grass
               color, length and density, flowers, far plants, color of the water. loadGround (models/Materials.h)
               makes a GroundLook of it: a picture per place, scaled to the layer, and the palette from its mean color
               times the tint; a place the landscape leaves empty keeps the standard. Which landscape counts says
               Project::groundLandscape (that of the map, else that of the project); it travels in the content
               (ContentPack::landscape), whose templates and images the client loads it from (Game::loadGround). The
               editor asks every frame whether it changed (Editor::reloadGround), so values and images show at once.
               PatternAtlas: leaf patterns of the leaf cards (leafpattern.glsl) and blade patterns of the grass tufts
               (grasspattern.glsl), both procedural, baked into texture arrays once at startup (atlasbake.vert +
               leafbake.frag: 5 leaf shapes x 1024², set 0 binding 4; grassbake.frag: 4 tuft kinds x 8 variants x
               256², binding 6; RGBA8 with mipmaps, edges as a ramp like a distance field, therefore sharp up close
               too); leaves.frag, treeshadow.frag, treedepth.frag, grass.frag and the shadow ray only read the texture
               (computing the pattern per pixel cost ~6 of 15 ms on a Radeon 890M). Shadow casters bind set 0 for it
               (casterLayout_). Trees in the picture without MSAA with a depth prepass (treedepth.frag writes only
               depth, then leaves and bark with depth test "equal" and without discard: GraphicsPipelineDesc::
               depthEqual, kAfterPrepass; --prepass 0 turns it off for measuring). Far tree level (from 45 m): branches
               with half as many rings, the thin twigs of plants in tiers gone completely (Skeleton::farTwigRadius); a plant without
               leaves keeps every second twig as a plain stick - nothing hides them. Fronds are strips along their rib
               (emitFrond), no cards; ribs are modelled in the near level, painted and lit in both (bark.frag). In the picture
               the trees are drawn from front to back (near crowns already hide the ones behind in the depth test).
               NoiseLattice: random values of the value noise as a texture (2048² R8, set 0 binding 5); latticeNoise()
               / latticeFbm() in common.glsl read the four corners of a cell with one textureGather – the same pattern
               as valueNoise, without integer hashes (terrain, water, haze, cloud shadows, particles). valueNoise stays
               for bake shaders without set 0 and for everything that must match the C++ code exactly (wind).
               TreeRenderer: the colors of a species travel with every instance (PlantLook in TreeInstance, tree.glsl), so
               species cost no draw calls or bindings of their own; search in a 64 m grid, parts stump/trunk/branches/leaves (TreeModelRanges; felled: per
               part rotation + offset around the cut face, TreeInstance turn/shift), from 300 m trees only as an image
               (treefar.*, all trees fixed in GPU memory; five outlines, FarOutline: round, pointed, bare, fronds, bush - the shadow
               shapes in treefarshadow.frag match them). CloudRenderer: volumetric clouds after Nubis (Guerrilla):
               cumulus 900–3800 m (mountains reach into them, more above the mountains), Perlin-Worley base shape
               with erosion, adaptive steps; up to half overcast loose, white fair-weather clouds, only with a lot of
               cover high, dark towers (cloudHeaviness); rays in 1/4 resolution (at most 480 wide), temporally upscaled
               to 1/2 (cloudresolve.frag, reprojection with FrameLight.cloudPrevViewProj, Catmull-Rom, variance
               clamping); detail level CloudQuality (options "Clouds", --cloud-quality); mixed into the picture with
               correct depth (cloudcomposite.frag), there also the cirrus clouds at 9 km in full resolution
               (cloudshared.glsl); cloud shadows via sunVisibility() (common.glsl cloudShade). LightShaftRenderer:
               light shafts (options "Light shafts", --shafts 0|1|2): screen space towards the sun from sky x cloud
               transmittance, on "high" additionally volumetric (sunVisibility per step, lightshafts.frag in all three
               shadow variants; off when a cloud stands in front of the sun); fixed 4x4 pattern of the steps, smoothed
               in the small image (lightshaftblur.frag)
  lighting/    TerrainShadow: terrain shadow map (shadows of the mountains – shadow maps reach ~500 m, the RT scene only
               over the valley): 1024² RG16F over ±4 km around the camera, per pixel the height from which the sun comes
               over the mountains (terrainshadow.frag marches with terrainHeight towards the sun), plus the distance of
               the mountain for the penumbra; recomputed in 16 strips over 16 frames (into the second image, then
               swapped) when the sun has moved > 0.2°, the camera walked > 1.2 km or a new terrain is loaded (~0.08 ms
               per strip on an RTX 5080). Reading: terrainShade() in common.glsl (set 0 binding 2,
               FrameLight.terrainShadow), included in sunVisibility() – also light shafts, water, far trees
               (treefar.vert, bark.frag far); not computed in shadow mode "off". That way the valley lies in the shadow
               of the ridge in the morning, in the evening only the peaks glow. Test:
               --project Verteidigung --alone --seed 1137344796 --cam -29.81 90 42.59 86.7 -12 --time 7.2|7.6|8.6|18.8
  lighting/    LightClusters: point lights (FrameData::lights, PointLight in LightData.h) via clustered forward
               shading – 16 x 9 tiles x 24 exponential depth slices (0.5–300 m), assignment on the CPU (after
               Persson/Avalanche), set 0 binding 1; shaders: pointLighting() + addLocalLight() in common.glsl (torch
               light is not desaturated at night). Model surfaces with ORM evaluate diffuse and specular light
               together in the cluster loop. Metal coverage blends continuously, including across mip levels.
               Roughness broadens highlights and blends the reflected sky towards ambient light.
               Still without shadows for point lights (PointLight::shadow is meant
               for it: rooms, caves)
               ShadowScene (BLAS/TLAS, ray-traced shadows), ShadowMaps (3 cascades up to ~130 m + far view up to
               ~500 m with trees as cone/ellipsoid, treefarshadow.*; without ray tracing; models, props and figures
               drawn with depth clamp where the GPU has it, so casters farther towards the sun than a cascade's depth
               range - mountains at a low sun - still shade it; trees keep kCasterReach 120 m, for cost),
               Water: fine grid (0.2 m), water.vert lifts it with wind waves (waterwaves.glsl, deliberately weak: pond);
               shore soft via depth (grid, vertex color r = depth in m); with a valid SceneCopy (scene.sunDir.w)
               refraction (ground from the copy, offset by normal, foreground protection) and turbidity by water
               thickness, otherwise alpha; wet shore strip in the terrain (terrain.frag, FrameLight.pond);
               reflection on "high": PlanarReflection (scene from the camera mirrored at the water surface, half
               resolution, recordMirror; below the surface gl_ClipDistance cuts off: mirrorclip.glsl in the vertex
               shaders, scene.sunDir.w = -2, FrameLight.mirror; one plane per frame – with several waters the most
               important one). SSR from SceneCopy + ReflectionProbe (cube texture with depth at the pond, the ray is
               traced through it) stay as fallback or level "simple"; levels Reflections::High/Simple/Off (options)
  overlay/     Overlay (2D text/rectangles), FlatLayer (the picture of a map in 2D inside an overlay), Font (system font rasterized into an atlas: FreeType/fontconfig or GDI)
src/server/    Server (60 Hz tick, snapshots 30 Hz; ServerMatch.cpp: building blocks of a match – enemy AI
               with thinkNpc and simulatePlayer, combat against players and structures, gathering spots and recipes;
               ServerStructures.cpp: the structures – placing by rules, map and players, owners, lying in one,
               collision, paths; ServerLogic.cpp: loads the project
               of the world (its map already the constructor: Server::scene_ before world_; buildContent packs
               templates and map for the clients), reports the events to the logic (fireLogic queues, runLogic runs at
               fixed spots of the tick – never in the loop over the enemies) and implements the nodes (logicCall);
               phase, variables, start place and structures saved in match.txt, a fight not (after loading the phase before applies).
               A variable that is kept (LogicVariable::kept, "Keep for new worlds") is also written to kept/PROJECT.txt
               beside the worlds whenever it changed: every new match begins with it (Server::resetVariables, keepVariables).
               Only what a match changed is written, so an older world does not bring back what newer ones left behind.
               Who may join: a world started alone is a hosted server for 8 that begins closed (ServerConfig::joinable);
               the node "Let others join" opens it - then Game shows addresses and its menu no longer stops the
               time (Server::alone) - or closes it, on a server of its own too. API: let_join. A named button of the
               menu lets a stopped match run on for a moment, so its rules hear of it (Game::singlePlayerPaused).
               A match only exists on the server: the single-player game starts a server inside the game for it,
               Game::startHosting with solo), WorldStore (text files, atomic saving, lock; also the save state in
               single player: Game::startLocal/saveLocal, the same worlds as when hosting),
               HostedServer ("Host a game": server in its own thread in the game, the host connects via 127.0.0.1),
               ServerChat.cpp (chat: ChatSendMsg/ChatMsg, the newest lines to everyone; "/ki" queue and admin commands
               for tools/mcp, "AI is thinking" in the ChatMsg; AiRunner starts Claude Code without a
               window with only this MCP server on "/ki" – ServerConfig::ai, pause menu when hosting, --ai, console
               "ai on|off"; child processes via core/System startProcess)
shaders/       GLSL; common.glsl (push constants = SceneConstants.h, set 0 = FrameLight: light of the frame),
               shadow.glsl (set 1: -DRAY_SHADOWS or -DMAP_SHADOWS), water.frag set 2 = SceneCopy
tools/mcp/     MCP server (Node, without packages) for the AI in the game chat: "/ki TEXT" of the players -> server queue ->
               Claude Code of the host (.mcp.json, command /game-ai) -> tools (spawn enemies, kill all, restart the
               match, ...) via admin packets "B3DAI ..." on the game port, only from loopback (server/ServerChat.cpp);
               README there
tools/server-ui/  Web interface for best3dgame_server: server.mjs (Node, without packages; starts the server, controls it
               via its console, reads players from its log lines), src/ (React, Vite). Not part of the CMake build.
```

`b3d_common` (CMake) contains everything game **and** server need – no Vulkan, no window there.
`b3d_server` (Server, WorldStore, HostedServer) is linked by `best3dgame_server` and by the game.
When hosted the server runs in a second thread: server code must not share global state with the game.

### Network model (details: header comment in src/net/Protocol.h)

- UDP, own messages, increase `kProtocolVersion` on every format change. Default port 8172 (the user only has
  8172–8191 available). Dual-stack socket: IPv6 and IPv4, IPv4 internally as `::ffff:a.b.c.d`.
- The client sends commands (`PlayerCommand`, 60/s) including all unconfirmed ones; the server simulates with the
  **same** `simulatePlayer()` and sends snapshots. The client reconciles and simulates open commands anew.
  A world without a landscape (a game on the screen) has no figure anyone sees: the client sends an input only when
  its keys or an action change, otherwise 4 times a second, with only the commands where the keys changed
  (NetClient::sendInput sparse), and the server sends snapshots 4 times a second (kScreenSnapshotInterval).
- Actions (move an item, axe blow, a click on a button) run as `PlayerAction` with a sequence number, are repeated until confirmed; the
  server sends the complete state back. No reliability layer.
- Therefore build new game mechanics like this: rules in shared code (`src/rules`, `src/world`, part of `b3d_common`),
  the server executes and distributes, the client predicts (if needed) and shows; the local game uses the same rules.
- The world comes completely from the seed (`World`), only the changing state is transmitted (e.g. `FellingMsg`).
  Exception: worlds with a project – templates and map (scene) the client loads once when connecting (`net/Content`).
  Values of templates while a match runs (the editor that plays it, server API `template`): `TemplateChange` = template,
  property, new value. `Server::changeTemplates` checks it (`changesWhileRunning`: not what is built once - land, plants,
  boxes of structures, camps; a model or image only if the clients have the file), puts it into `Project::templates`, makes the
  catalogs anew (items, races, enemies ...), rewrites the tables of the running programs (`LogicVm::setTemplates`; a new text gets a
  number behind the others, `addTemplateTexts`) and fires the event "Templates changed". The content stays as at the start; every
  client gets the changes behind it in `TemplatesMsg` (by ascending revision, a value that changed again only once), repeated every
  0.2 s until `TemplatesKnownMsg` says that it has them - so one that joins later has them too, also with "content installed".
  `Game::onTemplates` does the same with its copies. Nothing is sent or compared as long as nobody changes a value. From another
  thread: `Server::queueTemplates`. Not saved: the world begins with the templates of the project the next time.
  A project with "content installed" (project.txt) sends none of its map and files: every player has the project, the
  server only sends checksums to compare (no download limit then).

### Renderer

- Vulkan 1.3 without render passes (dynamic rendering), synchronization2. MSAA 1/2/4. sRGB swapchain, colors linear.
  The scene goes into an HDR intermediate image (`Renderer::kHdrFormat` = RGBA16F, linear; likewise scene copy,
  mirror, probe). Every world shader only does the color grading at the end (`grade()` = `gradeLinear` in
  common.glsl: saturation, paler at night except in torch light); premultiplied colors (clouds) via
  `gradePremultiplied`. Self-luminous things (flames, fireflies) without `grade`, may go above 1. Afterwards
  passes/PostProcess: bloom (mip chain, bloomdown/bloomup.frag, threshold 1.0) and the final post.frag into the sRGB
  swapchain image: shoulder from 0.72 (tonemap.glsl), color grading from three tables (ColorGrading: day, golden hour,
  night – mixed by the sun position, sliders per mood in ColorGrading.cpp kLooks), very light vignette, dithering;
  the HUD comes afterwards and stays untouched. Pixel look (Renderer::setPixelSize, from CameraStyle::pixels of the
  own camera; Game sets it per frame, 1 outside of play): the scene targets are window/N large, post.frag samples the
  HDR image with a nearest sampler (PostProcess::nearestSampler_) and sharpening is off, so every pixel of the picture
  is N x N window pixels; the HUD stays sharp. Changing it waits for the GPU and recreates the targets. Model viewer: background cleared with alpha 0, stays raw.
  passes/MotionVectors (off; Renderer::setMotionVectors, --motion-vectors): where every pixel was in the picture before, for a
  temporal upscaler (FSR, DLSS - none is built in). First the whole picture from its depth (clipToBefore: clip space of this
  picture -> of the one before), then the models that have moved once more with both of their places. Things have no number
  of their own in the lists of a picture: MotionHistory finds which one it was (same mesh, near in the list, nearest). Made
  between the two passes of the scene (which it asks for) or, in a game in 2D, from the ground in depth, whose projection
  ReliefView::viewProj gives as a matrix. `upscalerInput` hands out colour, depth, motion, sizes and offset.
  passes/OutlineRenderer (editor: outline of the selection, FrameData::outline = OutlineData.h): the chosen objects are
  drawn once more from the camera into a depth image of their own with the depth-only pipelines of the shadow maps
  (Renderer::recordOutlineMask; trees TreePass::Outline, parts of the dynamic mesh, models), outline.frag colors the
  pixels next to that mask over the finished image, before the HUD – also where something stands in front. A new kind of
  object that can be selected needs its draw in recordOutlineMask.
  passes/AmbientOcclusion (SSAO, half resolution from the depth of the scene copy, between the two passes; in the
  second first multiplied onto the opaque, before water/clouds/particles; it recognizes leaves and grass by the depth
  and holds back there; every thing counts as at most 15 cm thick – otherwise leaf cards would give dark edges that
  move through crowns as stripes when jumping; check: three images with --cam ... 2.50/2.53/2.56 ... --wind 0, unrest
  |c - 2b + a| with and without --ssao). NaN/infinity from a shader did not stand out in the old 8-bit image, now they
  would give black or bloom-smeared bright spots (post.frag/bloomdown.frag catch them; fix the cause anyway: no
  `normalize(0)`, `mod(x, 0)`, `pow(<0, y)`). Light shafts are added, damped by the brightness of the scene (acts like
  brightening, also above 1).
- Two passes of the scene (as soon as clouds, occlusion, fog, light shafts or water need the scene copy): without MSAA
  the first draws directly into the scene copy (lighting/SceneCopy, no copying), the second into the HDR image – its
  first draw transfers the color including ambient occlusion (ssaoapply.frag, FrameLight.debug.zw), the depth of the
  copy is at the same time depth buffer (read only) and texture (SceneCopy::kDepthLayout; whoever writes it into a
  descriptor set must give this layout). Therefore nothing may write depth in the second pass. With MSAA it is resolved
  into the copy as before and the occlusion is mixed onto the image.
- Shaders are compiled by CMake into `<name>.inc` (SPIR-V as a list of numbers) and embedded via `#include`.
  Enter new shaders in `SHADERS` (and if needed `RAY_SHADOW_SHADERS`) in CMakeLists.txt.
- Shadows: ShadowMode Ray (ray query, optional), Map (shadow maps, everywhere) or Off. Shaders with shadows exist in
  three variants (`*.inc`, `*.sm.inc` with -DMAP_SHADOWS, `*.rt.inc` with -DRAY_SHADOWS; selection via `shaderFor`),
  `sunVisibility()` in shadow.glsl is the shared interface. It must look good in all three modes.
- Push constant layouts in C++ and GLSL must match exactly (comments point it out).
