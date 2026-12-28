cmake_minimum_required(VERSION 3.20)
project(best3dgame LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug oder Release" FORCE)
endif()

# Windows: Vulkan SDK + MSVC (build.bat). Linux: build.sh, Pakete siehe dort.
find_package(Vulkan REQUIRED)
if(NOT Vulkan_GLSLC_EXECUTABLE)
  message(FATAL_ERROR "glslc not found - is the Vulkan SDK (Windows) or shaderc (Linux) installed?")
endif()

if(ANDROID)
  # Android (android/, build-android.bat): window, sound and touch via SDL3, font via FreeType – the same
  # libraries as under Linux, built here from source (fixed versions, downloaded when configuring the first time).
  # No fontconfig: the system fonts lie fixed in /system/fonts (Font.cpp)
  include(FetchContent)
  set(SDL_SHARED ON CACHE BOOL "" FORCE)
  set(SDL_STATIC OFF CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.18
    GIT_SHALLOW    TRUE)
  foreach(feature ZLIB BZIP2 PNG HARFBUZZ BROTLI)
    set(FT_DISABLE_${feature} ON CACHE BOOL "" FORCE)
  endforeach()
  FetchContent_Declare(freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG        VER-2-14-3
    GIT_SHALLOW    TRUE)
  FetchContent_MakeAvailable(SDL3 freetype)
elseif(NOT WIN32)
  # Window and input via SDL3 (X11/Wayland), font via FreeType + fontconfig
  find_package(SDL3 REQUIRED CONFIG)
  find_package(Freetype REQUIRED)
  find_package(Fontconfig REQUIRED)
endif()

# --- Shaders -> SPIR-V as a list of numbers (<name>.inc), compiled directly into the exe ---
set(SHADERS
  sky.vert     sky.frag
  terrainbake.vert  terrainbake.frag
  atlasbake.vert  leafbake.frag  grassbake.frag
  world.vert   props.vert   terrain.vert   terrain.frag   water.vert   water.frag   character.frag   toon.vert   toon.frag
  model.vert   model.frag
  waterfall.vert   waterfall.frag
  tree.vert    bark.frag      leaves.frag   treefar.vert   treefar.frag
  grass.vert   grass.frag
  hud.vert     hud.frag
  flat.vert    flat.frag    flatlight.frag  flatisland.frag
  relief.vert  relief.frag  reliefshade.frag  reliefglow.frag  reliefcopy.frag
  treeshadow.frag  treefarshadow.vert  treefarshadow.frag  treedepth.frag
  particle.vert  particle.frag  fogvolume.vert  fogvolume.frag
  clouds.vert    clouds.frag    cloudresolve.frag    cloudcomposite.frag
  lightshafts.frag    lightshaftmask.frag lightshaftblur.frag lightshaftcomposite.frag
  post.vert  post.frag  bloomdown.frag  bloomup.frag  ssao.frag  ssaoblur.frag  ssaoapply.frag  terrainshadow.frag
  grasscontact.vert  grasscontact.frag
  outline.frag
)
# These also exist with ray-traced shadows (-DRAY_SHADOWS, <name>.rt.inc) and with shadow maps
# (-DMAP_SHADOWS, <name>.sm.inc)
set(RAY_SHADOW_SHADERS terrain.frag water.frag waterfall.frag character.frag toon.frag model.frag bark.frag leaves.frag grass.vert
  grass.frag tree.vert particle.vert lightshafts.frag)
# Vertex shaders for the shadow maps (without wind, -DSHADOW_CASTER, *.vert.caster.inc)
set(CASTER_SHADERS tree.vert props.vert relief.vert)
# Fragment shaders for models a screen rune places (-DMODELS, <name>.model.inc)
set(MODEL_SHADERS relief.frag)
# Files pulled in via #include (change -> rebuild all shaders)
set(SHADER_INCLUDES
  ${CMAKE_SOURCE_DIR}/shaders/common.glsl
  ${CMAKE_SOURCE_DIR}/shaders/flat.glsl
  ${CMAKE_SOURCE_DIR}/shaders/relief.glsl
  ${CMAKE_SOURCE_DIR}/shaders/reliefrock.glsl
  ${CMAKE_SOURCE_DIR}/shaders/tree.glsl
  ${CMAKE_SOURCE_DIR}/shaders/leafpattern.glsl
  ${CMAKE_SOURCE_DIR}/shaders/grasspattern.glsl
  ${CMAKE_SOURCE_DIR}/shaders/shadow.glsl
  ${CMAKE_SOURCE_DIR}/shaders/characterlight.glsl
  ${CMAKE_SOURCE_DIR}/shaders/particle.glsl
  ${CMAKE_SOURCE_DIR}/shaders/terrain.glsl
  ${CMAKE_SOURCE_DIR}/shaders/cloudshared.glsl
  ${CMAKE_SOURCE_DIR}/shaders/terrainmaterials.glsl
  ${CMAKE_SOURCE_DIR}/shaders/waterwaves.glsl
  ${CMAKE_SOURCE_DIR}/shaders/mirrorclip.glsl
  ${CMAKE_SOURCE_DIR}/shaders/tonemap.glsl
  ${CMAKE_SOURCE_DIR}/shaders/post.glsl)

set(SHADER_OUT ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT})
set(SHADER_INCS)
foreach(shader ${SHADERS})
  set(src ${CMAKE_SOURCE_DIR}/shaders/${shader})
  set(out ${SHADER_OUT}/${shader}.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -mfmt=num ${src} -o ${out}
    DEPENDS ${src} ${SHADER_INCLUDES}
    COMMENT "glslc ${shader}")
  list(APPEND SHADER_INCS ${out})
endforeach()
foreach(shader ${RAY_SHADOW_SHADERS})
  set(src ${CMAKE_SOURCE_DIR}/shaders/${shader})
  set(out ${SHADER_OUT}/${shader}.rt.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -mfmt=num --target-env=vulkan1.3 -DRAY_SHADOWS ${src} -o ${out}
    DEPENDS ${src} ${SHADER_INCLUDES}
    COMMENT "glslc ${shader} (Raytracing-Schatten)")
  list(APPEND SHADER_INCS ${out})
  set(out ${SHADER_OUT}/${shader}.sm.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -mfmt=num -DMAP_SHADOWS ${src} -o ${out}
    DEPENDS ${src} ${SHADER_INCLUDES}
    COMMENT "glslc ${shader} (Shadow Maps)")
  list(APPEND SHADER_INCS ${out})
endforeach()
foreach(shader ${CASTER_SHADERS})
  set(src ${CMAKE_SOURCE_DIR}/shaders/${shader})
  set(out ${SHADER_OUT}/${shader}.caster.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -mfmt=num -DSHADOW_CASTER ${src} -o ${out}
    DEPENDS ${src} ${SHADER_INCLUDES}
    COMMENT "glslc ${shader} (Schattenwerfer)")
  list(APPEND SHADER_INCS ${out})
endforeach()
foreach(shader ${MODEL_SHADERS})
  set(src ${CMAKE_SOURCE_DIR}/shaders/${shader})
  set(out ${SHADER_OUT}/${shader}.model.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -mfmt=num -DMODELS ${src} -o ${out}
    DEPENDS ${src} ${SHADER_INCLUDES}
    COMMENT "glslc ${shader} (models)")
  list(APPEND SHADER_INCS ${out})
endforeach()

# --- Physik: Jolt Physics (MIT-Lizenz, github.com/jrouwe/JoltPhysics) ---
# Downloaded when configuring the first time (fixed version). Offline: -DFETCHCONTENT_SOURCE_DIR_JOLTPHYSICS=<folder>
# with an unpacked copy of the same version. Deterministic across platforms: servers under Linux and Windows
# compute the same (the server is the authority anyway, src/world/LogPhysics.h).
include(FetchContent)
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics
  GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
  GIT_TAG        v5.5.0
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  Build)
FetchContent_MakeAvailable(JoltPhysics)

# --- Scripts: Luau (MIT licence, github.com/luau-lang/luau) ---
# The language of the scripts of a project (src/logic/Script.h). Only what runs and compiles a script; its command line
# programs, tests, type checker and machine code generator are left out: the folder for SOURCE_SUBDIR does not exist, so
# CMake only downloads the sources. Offline: -DFETCHCONTENT_SOURCE_DIR_LUAU=<folder> with an unpacked copy of the version
FetchContent_Declare(Luau
  GIT_REPOSITORY https://github.com/luau-lang/luau.git
  GIT_TAG        0.751
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  not-its-cmake)
FetchContent_MakeAvailable(Luau)
file(GLOB LUAU_SOURCES CONFIGURE_DEPENDS ${luau_SOURCE_DIR}/Common/src/*.cpp ${luau_SOURCE_DIR}/Ast/src/*.cpp
  ${luau_SOURCE_DIR}/Bytecode/src/*.cpp ${luau_SOURCE_DIR}/Compiler/src/*.cpp ${luau_SOURCE_DIR}/VM/src/*.cpp)
add_library(luau STATIC ${LUAU_SOURCES})
foreach(part Common Ast Bytecode Compiler VM) # (SYSTEM: its warnings are not ours)
  target_include_directories(luau SYSTEM PUBLIC ${luau_SOURCE_DIR}/${part}/include)
endforeach()
if(MSVC)
  target_compile_options(luau PRIVATE /w)
  target_compile_definitions(luau PRIVATE _CRT_SECURE_NO_WARNINGS)
  # (as its own build: an optimization that makes the loop of the interpreter much slower)
  set_source_files_properties(${luau_SOURCE_DIR}/VM/src/lvmexecute.cpp PROPERTIES COMPILE_OPTIONS /d2ssa-pre-)
else()
  target_compile_options(luau PRIVATE -w -fno-math-errno)
endif()

# --- Code shared by game and server (world, movement, network; without Vulkan) ---
set(COMMON_SOURCES
  src/scene/Scene.cpp # scenes/maps of the editor (editor, game, server)
  src/scene/Scene.h
  src/scene/Prefabs.cpp # linked prefabs: instances follow the prefab of the project
  src/scene/Prefabs.h
  src/models/GltfFile.cpp # reader of model files (the server asks which materials a model names)
  src/models/GltfFile.h
  src/scene/LiveObjects.cpp # what the logic of a match moves (doors, lifts)
  src/scene/LiveObjects.h
  src/world/HeightGrid.h
  src/world/GroundSurface.cpp
  src/world/GroundSurface.h
  src/world/LogPhysics.cpp
  src/world/PropPhysics.cpp
  src/world/LogPhysics.h
  src/world/PropPhysics.h
  src/models/TreeModels.cpp # tree models; the server needs the trunks from them (collision)
  src/models/TreeModels.h
  src/core/CommandLine.cpp
  src/core/InputCode.cpp
  src/core/CommandLine.h
  src/core/Log.cpp
  src/core/Log.h
  src/core/System.cpp
  src/core/System.h
  src/core/Text.cpp
  src/core/Text.h

  src/math/Math.h
  src/math/Noise.h
  src/math/Random.h

  src/renderer/GrassData.h
  src/renderer/MeshData.h

  src/rules/Combat.cpp
  src/rules/Combat.h
  src/world/DayCycle.cpp
  src/world/DayCycle.h
  src/world/Wind.cpp
  src/world/Wind.h
  src/rules/Equipment.cpp
  src/rules/Equipment.h
  src/rules/Faction.cpp
  src/rules/Faction.h
  src/rules/DriveAi.cpp # a computer player at the wheel: follows the roads of the map
  src/rules/NpcAi.cpp
  src/rules/Match.cpp
  src/rules/Structure.cpp
  src/rules/SideScroller.cpp
  src/rules/SideScroller.h
  src/rules/PlayStyle.cpp
  src/rules/PlayStyle.h
  src/rules/CharacterGraph.cpp # graph of a character rune per simulation step
  src/rules/CharacterGraph.h
  src/rules/Resources.cpp
  src/rules/Crafting.cpp
  src/rules/Pathing.cpp
  src/rules/DriveAi.h
  src/rules/NpcAi.h
  src/world/Felling.cpp
  src/world/Felling.h
  src/world/Grass.cpp
  src/world/PixelGround.cpp # ground of pixels of a map in 2D: collision, carving, chunks
  src/world/PixelGround.h
  src/world/GroundPhysics.cpp
  src/world/GroundPhysics.h
  src/world/Grass.h
  src/world/OcclusionMap.cpp
  src/world/OcclusionMap.h
  src/rules/PlayerMovement.cpp
  src/rules/PlayerMovement.h
  src/rules/Race.cpp
  src/rules/Race.h
  src/world/Heightmap.cpp
  src/world/Terrain.cpp
  src/world/Water.cpp
  src/world/Water.h
  src/world/Terrain.h
  src/world/Trees.cpp
  src/world/Trees.h
  src/world/World.cpp
  src/world/World.h
  src/world/WorldSettings.h

  src/net/Protocol.cpp
  src/net/Discovery.cpp
  src/net/Content.cpp
  src/net/Protocol.h
  src/net/Socket.cpp
  src/net/Socket.h

  # Visual logic and projects (templates, game mode as a graph): editor, game and server
  src/logic/LogicFormula.cpp
  src/logic/LogicFormula.h
  src/logic/LogicNodes.cpp
  src/logic/LogicNodes.h
  src/logic/LogicGraph.cpp
  src/logic/LogicGraph.h
  src/logic/LogicProgram.cpp
  src/logic/LogicWatch.cpp
  src/logic/LogicProgram.h
  src/logic/Script.cpp # scripts (Luau) as an alternative to a rune of the rules
  src/logic/ScriptIndex.cpp # the names in their sources, for the editor
  src/logic/Script.h
  src/logic/ScreenLayout.cpp
  src/logic/ScreenLayout.h
  src/logic/Project.cpp
  src/logic/Project.h
  src/logic/FinishedGame.cpp # an exported game: its file beside the program
  src/logic/FinishedGame.h
)

# --- Example projects (assets/projects) as lists of numbers into the program (logic/Project.cpp, scene/Scene.cpp),
# likewise the built-in language files (assets/lang, core/Text.cpp) ---
set(EMBED_OUT ${CMAKE_BINARY_DIR}/embedded)
file(MAKE_DIRECTORY ${EMBED_OUT})
set(EMBED_INCS)
# Source under assets | name of the embedded file: example "Verteidigung", example "Sprunglauf" with its map, "Runen",
# "Rennen", "TicTacToe", "Pixelsprung" with its map, "Funkstille" with its map, German
set(EMBED_FILES
  "projects/verteidigung/project.txt|project.txt"
  "projects/verteidigung/templates.txt|templates.txt"
  "projects/verteidigung/runes/GameMode.rune|gamemode.rune"
  "projects/verteidigung/runes/ShakeCamera.rune|shakecamera.rune"
  "projects/verteidigung/runes/Verteidiger.rune|verteidiger.rune"
  "projects/verteidigung/runes/Hud.rune|verteidigung-hud.rune"
  "projects/verteidigung/runes/Menu.rune|verteidigung-menu.rune"
  "projects/verteidigung/lang/de.txt|verteidigung-lang-de.txt"
  "projects/sprunglauf/project.txt|sprunglauf-project.txt"
  "projects/sprunglauf/templates.txt|sprunglauf-templates.txt"
  "projects/sprunglauf/runes/GameMode.rune|sprunglauf-gamemode.rune"
  "projects/sprunglauf/runes/Character.rune|sprunglauf-character.rune"
  "projects/sprunglauf/runes/SideCamera.rune|sprunglauf-sidecamera.rune"
  "projects/sprunglauf/runes/Hud.rune|sprunglauf-hud.rune"
  "projects/sprunglauf/runes/Menu.rune|sprunglauf-menu.rune"
  "scenes/sprunglauf/scene.txt|sprunglauf-scene.txt"
  "projects/runen/project.txt|runen-project.txt"
  "projects/runen/templates.txt|runen-templates.txt"
  "projects/runen/runes/GameMode.rune|runen-gamemode.rune"
  "projects/runen/runes/Hero.rune|runen-hero.rune"
  "projects/runen/runes/ChaseCamera.rune|runen-chasecamera.rune"
  "projects/runen/runes/TopDown.rune|runen-topdown.rune"
  "projects/runen/runes/Eyes.rune|runen-eyes.rune"
  "projects/runen/runes/Orbit.rune|runen-orbit.rune"
  "projects/runen/runes/Hud.rune|runen-hud.rune"
  "projects/runen/runes/Menu.rune|runen-menu.rune"
  "projects/runen/runes/Archer.rune|runen-archer.rune"
  "projects/runen/runes/Objects/Door.rune|runen-door.rune"
  "projects/runen/runes/Objects/Lift.rune|runen-lift.rune"
  "projects/runen/runes/Objects/Trap.rune|runen-trap.rune"
  "projects/runen/runes/Objects/Sundial.rune|runen-sundial.rune"
  "scenes/runen/scene.txt|runen-scene.txt"
  "projects/rennen/project.txt|rennen-project.txt"
  "projects/rennen/templates.txt|rennen-templates.txt"
  "projects/rennen/runes/GameMode.rune|rennen-gamemode.rune"
  "projects/rennen/runes/Auto.rune|rennen-auto.rune"
  "projects/rennen/runes/Verfolger.rune|rennen-verfolger.rune"
  "projects/rennen/runes/Hud.rune|rennen-hud.rune"
  "projects/rennen/runes/Menu.rune|rennen-menu.rune"
  "scenes/rennen/scene.txt|rennen-scene.txt"
  "projects/tictactoe/project.txt|tictactoe-project.txt"
  "projects/tictactoe/templates.txt|tictactoe-templates.txt"
  "projects/tictactoe/runes/GameMode.rune|tictactoe-gamemode.rune"
  "projects/tictactoe/runes/Bildschirm.rune|tictactoe-screen.rune"
  "projects/tictactoe/runes/Brett.rune|tictactoe-brett.rune"
  "projects/tictactoe/runes/Menu.rune|tictactoe-menu.rune"
  "projects/pixelsprung/project.txt|pixelsprung-project.txt"
  "projects/pixelsprung/templates.txt|pixelsprung-templates.txt"
  "projects/pixelsprung/runes/GameMode.rune|pixelsprung-gamemode.rune"
  "projects/pixelsprung/runes/Character.rune|pixelsprung-character.rune"
  "projects/pixelsprung/runes/PixelKamera.rune|pixelsprung-pixelkamera.rune"
  "projects/pixelsprung/runes/Hud.rune|pixelsprung-hud.rune"
  "projects/pixelsprung/runes/Menu.rune|pixelsprung-menu.rune"
  "scenes/pixelsprung/scene.txt|pixelsprung-scene.txt"
  "scenes/pixelsprung_hoehlen/scene.txt|pixelsprung-hoehlen-scene.txt"
  "projects/funkstille/models/Wohnhaus.glb|funkstille-wohnhaus.glb"
  "projects/funkstille/project.txt|funkstille-project.txt"
  "projects/funkstille/templates.txt|funkstille-templates.txt"
  "projects/funkstille/runes/GameMode.rune|funkstille-gamemode.rune"
  "projects/funkstille/runes/Überlebender.rune|funkstille-character.rune"
  "projects/funkstille/runes/Schulter.rune|funkstille-camera.rune"
  "projects/funkstille/runes/Hud.rune|funkstille-hud.rune"
  "projects/funkstille/runes/Menu.rune|funkstille-menu.rune"
  "projects/funkstille/runes/Objects/Munition.rune|funkstille-ammo.rune"
  "projects/funkstille/runes/Objects/Logbuch.rune|funkstille-logbook.rune"
  "scenes/funkstille/scene.txt|funkstille-scene.txt"
  "pixel/looks.txt|pixel-looks.txt"
  "packages/standard/runes/Menu.rune|standard-menu.rune"
  "packages/standard/runes/Hud.rune|standard-hud.rune"
  "packages/standard/runes/Basics.rune|standard-basics.rune"
  "packages/standard/runes/FigureChoice.rune|standard-figurechoice.rune"
  "packages/standard/runes/Lines.rune|standard-lines.rune"
  "packages/standard/runes/Defeat.rune|standard-defeat.rune"
  "packages/standard/runes/Marks.rune|standard-marks.rune"
  "packages/standard/runes/Actions.rune|standard-actions.rune"
  "packages/standard/runes/Vitals.rune|standard-vitals.rune"
  "packages/standard/runes/Pouch.rune|standard-pouch.rune"
  "packages/standard/runes/Aim.rune|standard-aim.rune"
  "packages/standard/runes/Build.rune|standard-build.rune"
  "packages/standard/runes/Keys.rune|standard-keys.rune"
  "packages/standard/runes/Craft.rune|standard-craft.rune"
  "packages/standard/runes/Entry.rune|standard-entry.rune"
  "packages/standard/runes/DisplayOptions.rune|standard-displayoptions.rune"
  "packages/standard/runes/GraphicsOptions.rune|standard-graphicsoptions.rune"
  "packages/standard/runes/Connection.rune|standard-connection.rune"
  "packages/standard/lang/de.txt|standard-lang-de.txt"
  "packages/natur/templates.txt|natur-templates.txt"
  "lang/de.txt|lang-de.txt")
foreach(entry ${EMBED_FILES})
  string(REPLACE "|" ";" parts "${entry}")
  list(GET parts 0 relative)
  list(GET parts 1 file)
  set(src ${CMAKE_SOURCE_DIR}/assets/${relative})
  set(out ${EMBED_OUT}/${file}.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${out} -P ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    DEPENDS ${src} ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    COMMENT "Embedding project file: ${file}")
  list(APPEND EMBED_INCS ${out})
endforeach()

# The images of an example (assets/projects/FOLDER/images: PNG and JPEG) the same way, every file of the folder;
# FOLDER-images.inc lists them for logic/Project.cpp as TABLE (EmbeddedImage: name, bytes, size). "Pixelsprung" (written
# by tools/pixel_art.py) and "Funkstille" (its title picture, tools/funkstille.py)
function(embed_project_images folder table)
  file(GLOB images CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/projects/${folder}/images/*.png
       ${CMAKE_SOURCE_DIR}/assets/projects/${folder}/images/*.jpg)
  list(SORT images)
  set(arrays "")
  set(rows "")
  set(incs ${EMBED_INCS})
  foreach(src ${images})
    get_filename_component(name ${src} NAME)
    string(MAKE_C_IDENTIFIER ${name} id)
    set(out ${EMBED_OUT}/${folder}-image-${name}.inc)
    add_custom_command(
      OUTPUT ${out}
      COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${out} -P ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
      DEPENDS ${src} ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
      COMMENT "Embedding image: ${folder}/${name}")
    list(APPEND incs ${out})
    string(APPEND arrays "const unsigned char k${table}_${id}[] = {\n#include \"${folder}-image-${name}.inc\"\n};\n")
    string(APPEND rows "    {\"${name}\", k${table}_${id}, sizeof(k${table}_${id})},\n")
  endforeach()
  file(CONFIGURE OUTPUT ${EMBED_OUT}/${folder}-images.inc
       CONTENT "${arrays}constexpr EmbeddedImage k${table}[] = {\n${rows}};\n")
  set(EMBED_INCS ${incs} PARENT_SCOPE)
endfunction()
embed_project_images(pixelsprung PixelImages)
embed_project_images(funkstille FunkstilleImages)

# The covers of the examples (assets/projects/FOLDER/cover.jpg, tools/cover_pictures.py; the folder is the name in small
# letters): covers.inc lists them for logic/Project.cpp as kCovers. No files of the projects: only the lists show them
set(COVER_ARRAYS "")
set(COVER_ROWS "")
foreach(name Verteidigung Sprunglauf Runen Rennen TicTacToe Pixelsprung Funkstille)
  string(TOLOWER ${name} folder)
  set(src ${CMAKE_SOURCE_DIR}/assets/projects/${folder}/cover.jpg)
  set(out ${EMBED_OUT}/${folder}-cover.jpg.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${out} -P ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    DEPENDS ${src} ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    COMMENT "Embedding cover: ${name}")
  list(APPEND EMBED_INCS ${out})
  string(APPEND COVER_ARRAYS "const unsigned char kCover${name}[] = {\n#include \"${folder}-cover.jpg.inc\"\n};\n")
  string(APPEND COVER_ROWS "    {\"${name}\", kCover${name}, sizeof(kCover${name})},\n")
endforeach()
file(CONFIGURE OUTPUT ${EMBED_OUT}/covers.inc
     CONTENT "${COVER_ARRAYS}constexpr EmbeddedImage kCovers[] = {\n${COVER_ROWS}};\n")

# Icons of the editor (assets/icons/NAME.svg, src/editor/ui/EditorIcons.cpp) the same way
set(EDITOR_ICONS chevron-down window-minimize window-maximize window-restore close save play projects project folder
    options quit rune script scene template translation character camera screen chevron-right eye eye-off lock search prefab model
    crosshair check
    group volume tree light spawn rock wall road star crystal house cone stop sound image)
set(EDITOR_ICON_INCS)
foreach(name ${EDITOR_ICONS})
  set(src ${CMAKE_SOURCE_DIR}/assets/icons/${name}.svg)
  set(out ${EMBED_OUT}/icon-${name}.svg.inc)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${out} -P ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    DEPENDS ${src} ${CMAKE_SOURCE_DIR}/cmake/EmbedText.cmake
    COMMENT "Embedding icon: ${name}")
  list(APPEND EDITOR_ICON_INCS ${out})
endforeach()

function(apply_project_options target)
  target_include_directories(${target} PRIVATE src)
  if(WIN32)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WINSOCK_DEPRECATED_NO_WARNINGS)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /bigobj) # (bigobj: Game.cpp with checks has too many sections)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-missing-field-initializers -finput-charset=UTF-8 -fexec-charset=UTF-8)
  endif()
endfunction()

add_library(b3d_common STATIC ${COMMON_SOURCES} ${EMBED_INCS})
apply_project_options(b3d_common)
target_include_directories(b3d_common PRIVATE ${EMBED_OUT})
target_link_libraries(b3d_common PUBLIC Jolt PRIVATE luau)
if(WIN32)
  target_link_libraries(b3d_common PUBLIC ws2_32 iphlpapi shell32 winmm)
elseif(ANDROID)
  target_link_libraries(b3d_common PUBLIC log) # core/Log schreibt ins Systemprotokoll (logcat)
endif()

# --- Server logic: in the dedicated server and in the game ("Spiel hosten") ---
set(SERVER_SOURCES
  src/server/HostedServer.cpp
  src/server/HostedServer.h
  src/server/Server.cpp
  src/server/ServerMatch.cpp
  src/server/ServerLogic.cpp
  src/server/ServerRunes.cpp
  src/server/ServerStructures.cpp
  src/server/ServerChat.cpp
  src/server/AiRunner.cpp
  src/server/Server.h
  src/server/WorldStore.cpp
  src/server/WorldStore.h
)
find_package(Threads REQUIRED)
add_library(b3d_server STATIC ${SERVER_SOURCES})
apply_project_options(b3d_server)
target_link_libraries(b3d_server PUBLIC b3d_common Threads::Threads)

# --- Dedicated server (console program, no GPU needed) ---
if(NOT ANDROID) # on the phone only the game (it can still host itself)
add_executable(best3dgame_server src/server/main.cpp)
apply_project_options(best3dgame_server)
target_link_libraries(best3dgame_server PRIVATE b3d_server)
# MCP server for the AI in the chat (tools/mcp) next to the programs: AiRunner starts it from there (mcp/server.mjs)
add_custom_command(TARGET best3dgame_server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/tools/mcp/server.mjs
          $<TARGET_FILE_DIR:best3dgame_server>/mcp/server.mjs)
endif()

# --- Game ---
set(SOURCES
  src/main.cpp

  src/platform/AudioDevice.h
  src/platform/Clock.h
  src/platform/Input.h
  src/platform/Online.cpp
  src/platform/Online.h
  src/platform/OnlinePlugin.h
  src/platform/Keys.h
  src/platform/Window.h

  src/audio/Mixer.cpp
  src/audio/Mixer.h
  src/audio/SoundBank.cpp
  src/audio/SoundBank.h
  src/audio/SoundSynth.cpp
  src/audio/WavFile.cpp
  src/audio/WavFile.h

  src/renderer/vulkan/AttachmentImage.cpp
  src/renderer/vulkan/AttachmentImage.h
  src/renderer/vulkan/Buffer.cpp
  src/renderer/vulkan/Buffer.h
  src/renderer/Camera.h
  src/renderer/vulkan/DynamicBuffer.cpp
  src/renderer/vulkan/DynamicBuffer.h
  src/renderer/Frustum.h
  src/renderer/passes/GrassRenderer.cpp
  src/renderer/passes/TerrainRenderer.cpp
  src/renderer/passes/TerrainTextures.cpp
  src/renderer/passes/PatternAtlas.cpp
  src/renderer/passes/PatternAtlas.h
  src/renderer/passes/NoiseLattice.cpp
  src/renderer/passes/NoiseLattice.h
  src/renderer/image/ImageFile.cpp
  src/renderer/image/ImageFile.h
  src/renderer/passes/CloudRenderer.cpp
  src/renderer/passes/LightShaftRenderer.cpp
  src/renderer/passes/ParticleRenderer.cpp
  src/renderer/passes/GrassRenderer.h
  src/renderer/overlay/Font.cpp
  src/renderer/passes/HudRenderer.cpp
  src/renderer/passes/FlatRenderer.cpp
  src/renderer/passes/ReliefRenderer.cpp
  src/renderer/passes/SeaWaves.cpp
  src/renderer/passes/PostProcess.cpp
  src/renderer/passes/PostProcess.h
  src/renderer/passes/AmbientOcclusion.cpp
  src/renderer/passes/AmbientOcclusion.h
  src/renderer/passes/OutlineRenderer.cpp
  src/renderer/passes/OutlineRenderer.h
  src/renderer/OutlineData.h
  src/renderer/passes/PostShared.h
  src/renderer/ColorGrading.cpp
  src/renderer/ColorGrading.h
  src/renderer/passes/HudRenderer.h
  src/renderer/passes/FlatRenderer.h
  src/renderer/passes/ReliefRenderer.h
  src/renderer/passes/SeaWaves.h
  src/renderer/vulkan/Mesh.cpp
  src/renderer/vulkan/Mesh.h
  src/renderer/overlay/Overlay.cpp
  src/renderer/overlay/Overlay.h
  src/renderer/overlay/FlatLayer.h
  src/renderer/vulkan/Pipeline.cpp
  src/renderer/vulkan/Pipeline.h
  src/renderer/Renderer.cpp
  src/renderer/RendererFrame.cpp
  src/renderer/RendererLight.cpp
  src/renderer/RendererScreenshot.cpp
  src/renderer/RendererViews.cpp
  src/renderer/Renderer.h
  src/renderer/RendererDetail.h
  src/renderer/ModelData.h
  src/renderer/ModelMotion.cpp src/renderer/ModelMotion.h
  src/renderer/passes/ModelRenderer.cpp
  src/renderer/passes/ModelRenderer.h
  src/renderer/lighting/ReflectionProbe.cpp
  src/renderer/lighting/PlanarReflection.cpp
  src/renderer/lighting/ReflectionProbe.h
  src/renderer/lighting/LightClusters.cpp
  src/renderer/lighting/LightClusters.h
  src/renderer/LightData.h
  src/renderer/lighting/ShadowMaps.cpp
  src/renderer/lighting/ShadowMaps.h
  src/renderer/lighting/SceneCopy.cpp
  src/renderer/lighting/TerrainShadow.cpp
  src/renderer/lighting/TerrainShadow.h
  src/renderer/lighting/GrassContact.cpp
  src/renderer/lighting/GrassContact.h
  src/renderer/lighting/SceneCopy.h
  src/renderer/lighting/ShadowScene.cpp
  src/renderer/lighting/ShadowScene.h
  src/renderer/SceneConstants.h
  src/renderer/passes/SkyRenderer.cpp
  src/renderer/passes/SkyRenderer.h
  src/renderer/vulkan/Swapchain.cpp
  src/renderer/vulkan/Swapchain.h
  src/renderer/vulkan/VkCheck.h
  src/renderer/vulkan/VulkanContext.cpp
  src/renderer/vulkan/VulkanContext.h
  src/renderer/TreeData.h
  src/renderer/passes/TreeRenderer.cpp
  src/renderer/passes/TreeRenderer.h
  src/renderer/passes/WorldRenderer.cpp
  src/renderer/passes/WorldRenderer.h

  src/ui/CharacterScreen.cpp
  src/effects/BulletHoles.cpp
  src/effects/BulletHoles.h
  src/effects/CombatEffects.cpp
  src/effects/CombatEffects.h
  src/ui/CharacterScreen.h
  src/game/FpsCounter.h
  src/game/Game.cpp
  src/game/Game.h
  src/game/GameAudio.cpp
  src/game/GameAudio.h
  src/game/GameUi.cpp
  src/game/GameChat.cpp
  src/game/GameReport.cpp
  src/game/Launcher.cpp
  src/game/Launcher.h
  src/game/ModelViewer.cpp
  src/game/ModelViewer.h
  src/game/SkyLight.cpp
  src/game/SkyLight.h
  src/ui/ItemIcons.cpp
  src/ui/ItemIcons.h
  src/game/Bindings.cpp
  src/game/Player.cpp
  src/game/Player.h
  src/game/TouchControls.cpp
  src/game/TouchControls.h
  src/game/PlayerActions.cpp
  src/game/PlayerActions.h
  src/game/PlayerInventory.cpp
  src/game/PlayerInventory.h
  src/models/HumanoidMotion.cpp
  src/models/HumanoidMotion.h
  src/models/PlayerModel.cpp
  src/models/PropModels.cpp
  src/models/MonsterModel.cpp
  src/models/StructureModels.cpp
  src/models/ModelKit.cpp
  src/models/ModelKit.h
  src/models/SproutModel.cpp
  src/models/SproutModel.h
  src/models/ImportedModels.cpp
  src/models/ImportedModels.h
  src/models/Materials.cpp
  src/models/Materials.h
  src/models/PlayerModel.h
  src/game/CameraGraph.cpp
  src/game/CameraGraph.h
  src/game/ScreenGraph.cpp
  src/game/GroundDebris.cpp
  src/game/GroundRelief.cpp
  src/game/ReliefModels.cpp
  src/game/ReliefRock.cpp
  src/game/ScreenGraph.h
  src/game/FlatView.cpp
  src/game/FlatView.h
  src/game/RemotePlayers.cpp
  src/game/MatchView.cpp
  src/game/RemotePlayers.h
  src/effects/TreeEffects.cpp
  src/effects/Ambience.cpp
  src/effects/VehicleEffects.cpp # tire smoke, dust and boost sparks of vehicles
  src/effects/TorchFire.cpp
  src/effects/GrassTrail.cpp
  src/effects/GrassTrail.h
  src/effects/TorchFire.h
  src/effects/VehicleEffects.h
  src/game/GrassField.cpp
  src/game/SceneObjects.cpp
  src/game/CollisionDebug.cpp
  src/game/CollisionDebug.h
  src/effects/TreeEffects.h
  src/ui/Ui.cpp
  src/ui/TextEdit.cpp
  src/ui/Ui.h

  src/net/NetClient.cpp
  src/net/NetClient.h
)

if(WIN32)
  list(APPEND SOURCES src/platform/Window.cpp src/platform/AudioDevice.cpp)
else()
  list(APPEND SOURCES src/platform/WindowSdl.cpp src/platform/AudioDeviceSdl.cpp)
endif()

# Everything except main as a library: the game and the editor (best3dgame_editor) use the same renderer
list(REMOVE_ITEM SOURCES src/main.cpp)
add_library(b3d_client STATIC ${SOURCES} ${SHADER_INCS})
apply_project_options(b3d_client)
target_include_directories(b3d_client PUBLIC ${SHADER_OUT})
target_include_directories(b3d_client PRIVATE ${EMBED_OUT}) # (game/FlatView: the built-in pixel pictures, made by b3d_common)
# stb_image (reads image files, public domain, one header file): as SYSTEM so that its warnings do not disturb
target_include_directories(b3d_client SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(b3d_client PUBLIC b3d_server Vulkan::Vulkan)
if(WIN32)
  target_compile_definitions(b3d_client PUBLIC VK_USE_PLATFORM_WIN32_KHR)
  target_link_libraries(b3d_client PUBLIC ole32 xinput hid dwmapi) # COM for WASAPI (sound); XInput and HID = gamepads; window on the desktop
elseif(ANDROID)
  target_link_libraries(b3d_client PUBLIC SDL3::SDL3 freetype android log)
else()
  target_link_libraries(b3d_client PUBLIC SDL3::SDL3 Freetype::Freetype Fontconfig::Fontconfig)
endif()

if(ANDROID)
  # On Android the game is a library libmain.so: SDLActivity (Java) loads it and calls SDL_main.
  # The target "apk" builds the APK (android/BuildApk.cmake: javac, d8, aapt2, apksigner – without Gradle)
  add_library(best3dgame SHARED src/main.cpp src/platform/AndroidApp.cpp src/platform/AndroidApp.h)
  set_target_properties(best3dgame PROPERTIES OUTPUT_NAME main)
  apply_project_options(best3dgame)
  target_link_libraries(best3dgame PRIVATE b3d_client)
  include(android/AndroidApk.cmake)
  return() # the editor and files next to the program do not exist on the phone
endif()

add_executable(best3dgame src/main.cpp)
apply_project_options(best3dgame)
target_link_libraries(best3dgame PRIVATE b3d_client)

# CPU checks for the procedural skeleton. No window, project or graphics device required.
add_executable(test_humanoid EXCLUDE_FROM_ALL tools/test_humanoid.cpp)
apply_project_options(test_humanoid)
target_link_libraries(test_humanoid PRIVATE b3d_client)

# glTF reader, rigid motion, GPU slot mapping and placement, without Vulkan.
add_executable(test_model_motion EXCLUDE_FROM_ALL tools/test_model_motion.cpp)
apply_project_options(test_model_motion)
target_link_libraries(test_model_motion PRIVATE b3d_client)

# Character bindings and input/snapshot round trips without a window.
add_executable(test_character_actions EXCLUDE_FROM_ALL tools/test_character_actions.cpp)
apply_project_options(test_character_actions)
target_link_libraries(test_character_actions PRIVATE b3d_client)

# Rune queries, carving and placement of map layers in a screen without a graphics device.
add_executable(test_screen_ground EXCLUDE_FROM_ALL tools/test_screen_ground.cpp)
apply_project_options(test_screen_ground)
target_link_libraries(test_screen_ground PRIVATE b3d_client)

# Screen music selection, sample-accurate wrapping and voice ownership without audio hardware.
add_executable(test_screen_music EXCLUDE_FROM_ALL tools/test_screen_music.cpp)
apply_project_options(test_screen_music)
target_link_libraries(test_screen_music PRIVATE b3d_client)

# Buttons chosen by keys and the values of a match on a screen rune, without a window.
add_executable(test_screen_buttons EXCLUDE_FROM_ALL tools/test_screen_buttons.cpp)
apply_project_options(test_screen_buttons)
target_link_libraries(test_screen_buttons PRIVATE b3d_client)

# The rune language: custom events with values, limits and what is said about them.
add_executable(test_logic EXCLUDE_FROM_ALL tools/test_logic.cpp)
apply_project_options(test_logic)
target_link_libraries(test_logic PRIVATE b3d_common)

# Scripts: declarations, events, engine functions, sandbox, limits, projects with scripts, and what an event costs.
add_executable(test_script EXCLUDE_FROM_ALL tools/test_script.cpp)
apply_project_options(test_script)
target_link_libraries(test_script PRIVATE b3d_common)

# Where projects lie: the projects folder and those added from elsewhere
add_executable(test_projects EXCLUDE_FROM_ALL tools/test_projects.cpp)
apply_project_options(test_projects)
target_link_libraries(test_projects PRIVATE b3d_common)

# Projectile protocol, visual hit testing and decal lifetime without Vulkan.
add_executable(test_bullet_holes EXCLUDE_FROM_ALL tools/test_bullet_holes.cpp)
apply_project_options(test_bullet_holes)
target_link_libraries(test_bullet_holes PRIVATE b3d_client)

# A project as a finished game: what goes along, what stays out, replacing a former export, icon and version of the program
add_executable(test_export EXCLUDE_FROM_ALL tools/test_export.cpp src/editor/GameExport.cpp src/editor/GameExport.h)
apply_project_options(test_export)
target_link_libraries(test_export PRIVATE b3d_client)
if(WIN32)
  target_link_libraries(test_export PRIVATE version)
endif()

# Finding games in the network and join codes
add_executable(test_discovery EXCLUDE_FROM_ALL tools/test_discovery.cpp)
apply_project_options(test_discovery)
target_link_libraries(test_discovery PRIVATE b3d_common)

# --- Plugins for playing with friends (platform/OnlinePlugin.h, docs/online.md): libraries of their own in plugins/
# beside the programs, loaded at runtime. The engine builds and runs without any of them ---
function(add_online_plugin target name)
  apply_project_options(${target})
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src)
  set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME ${name}
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins
    BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
endfunction()

# Steam: only with the Steamworks SDK. Its licence does not let us pass it on - who needs it downloads it from Valve
# (https://partner.steamgames.com) and unpacks it so that third_party/steamworks/sdk/public/steam/steam_api.h exists
set(B3D_STEAM_SDK "${CMAKE_SOURCE_DIR}/third_party/steamworks/sdk" CACHE PATH "Folder \"sdk\" of the Steamworks SDK (optional)")
if(EXISTS "${B3D_STEAM_SDK}/public/steam/steam_api.h")
  if(WIN32)
    set(STEAM_LINK "${B3D_STEAM_SDK}/redistributable_bin/win64/steam_api64.lib")
    set(STEAM_LIBRARY "${B3D_STEAM_SDK}/redistributable_bin/win64/steam_api64.dll")
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    set(STEAM_LIBRARY "${B3D_STEAM_SDK}/redistributable_bin/linuxarm64/libsteam_api.so")
    set(STEAM_LINK "${STEAM_LIBRARY}")
  else()
    set(STEAM_LIBRARY "${B3D_STEAM_SDK}/redistributable_bin/linux64/libsteam_api.so")
    set(STEAM_LINK "${STEAM_LIBRARY}")
  endif()
  add_library(online_steam MODULE plugins/steam/SteamPlugin.cpp)
  add_online_plugin(online_steam steam)
  target_include_directories(online_steam SYSTEM PRIVATE "${B3D_STEAM_SDK}/public")
  target_link_libraries(online_steam PRIVATE "${STEAM_LINK}")
  add_custom_command(TARGET online_steam POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${STEAM_LIBRARY}" $<TARGET_FILE_DIR:online_steam>)
  message(STATUS "Plugin steam: built with ${B3D_STEAM_SDK}")
else()
  message(STATUS "Plugin steam: not built, no Steamworks SDK (docs/online.md)")
endif()

# A service that only exists on this computer, to test the way to a friend's match with two games (docs/testing/game.md)
add_library(online_test MODULE EXCLUDE_FROM_ALL tools/test_online_plugin.cpp)
add_online_plugin(online_test test)
target_link_libraries(online_test PRIVATE b3d_common)
add_executable(test_online EXCLUDE_FROM_ALL tools/test_online.cpp)
apply_project_options(test_online)
target_link_libraries(test_online PRIVATE b3d_client)
add_dependencies(test_online online_test)

# Values of templates that change in the running match: a server and players on a bad line
add_executable(test_templates EXCLUDE_FROM_ALL tools/test_templates.cpp)
apply_project_options(test_templates)
target_link_libraries(test_templates PRIVATE b3d_client)

# --- Szenen-Editor (Karten bauen wie in Unreal/Unity, src/editor) ---
add_executable(best3dgame_editor src/editor/EditorMain.cpp src/editor/Editor.cpp src/editor/Editor.h src/editor/EditorFlat.cpp
               src/editor/EditorChrome.cpp src/editor/ui/EditorLayout.h src/editor/ui/EditorTheme.cpp src/editor/ui/EditorTheme.h
               src/editor/EditorMenu.cpp src/editor/EditorProjects.cpp src/editor/EditorScreen.cpp src/editor/EditorScenePanels.cpp src/editor/EditorThumbnails.cpp
               src/editor/EditorGizmo.cpp src/editor/EditorLogic.cpp
               src/editor/EditorLogicSuggest.cpp src/editor/EditorLogicSelect.cpp src/editor/EditorLogicComments.cpp src/editor/EditorAssets.cpp src/editor/EditorSceneFiles.cpp src/editor/EditorRecovery.cpp src/editor/EditorHelp.cpp src/editor/ui/EditorHints.h src/editor/EditorPrefabs.cpp src/editor/EditorClipboard.cpp src/editor/EditorHistory.cpp src/editor/ui/EditorPopup.cpp src/editor/ui/EditorDropList.cpp src/editor/EditorPlay.cpp
               src/editor/EditorSceneTree.cpp src/editor/EditorWindows.cpp src/editor/EditorRunes.cpp src/editor/EditorTabs.cpp src/editor/EditorStyleRunes.cpp src/editor/EditorTypes.cpp src/editor/EditorMedia.cpp src/editor/EditorScript.cpp src/editor/EditorScriptNames.cpp src/editor/EditorSearch.cpp src/editor/ui/CodeEdit.cpp src/editor/ui/CodeEdit.h
               src/editor/EditorProjectPage.cpp src/editor/EditorExport.cpp src/editor/GameExport.cpp src/editor/GameExport.h src/editor/EditorLogicDetail.h src/editor/EditorSelection.cpp src/editor/ui/EditorIcons.cpp src/editor/ui/EditorIcons.h src/editor/ui/SvgIcon.cpp src/editor/ui/SvgIcon.h
               ${EDITOR_ICON_INCS})
target_include_directories(best3dgame_editor PRIVATE ${EMBED_OUT})
apply_project_options(best3dgame_editor)
target_link_libraries(best3dgame_editor PRIVATE b3d_client)

# Ground textures (assets/terrain, ambientCG), models from Blender (glTF, models/ImportedModels.h) and the language
# files (assets/lang, core/Text.h: German is embedded as well, further languages only lie here) next to the programs
foreach(target best3dgame best3dgame_editor)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/terrain
            $<TARGET_FILE_DIR:${target}>/textures/terrain
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/models
            $<TARGET_FILE_DIR:${target}>/models
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/lang
            $<TARGET_FILE_DIR:${target}>/lang
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/licences
            $<TARGET_FILE_DIR:${target}>/licences)
endforeach()

# What the editor puts beside a game it exports (editor/GameExport.cpp, docs/export.md) so it runs on a computer without
# the tools of a developer
if(MSVC)
  # The runtime of the compiler, the files Microsoft allows to pass on: into redist/ beside the programs
  # (InstallRequiredSystemLibraries of CMake only knows the versions of Visual Studio older than itself)
  string(REGEX REPLACE "/VC/Tools/MSVC/.*$" "/VC/Redist/MSVC" REDIST_DIR "${CMAKE_CXX_COMPILER}")
  file(GLOB REDIST_FILES "${REDIST_DIR}/[0-9]*/x64/Microsoft.VC*.CRT/*.dll")
  if(REDIST_FILES)
    file(COPY ${REDIST_FILES} DESTINATION ${CMAKE_BINARY_DIR}/redist)
  endif()
elseif(NOT WIN32)
  # An exported game brings its SDL in the folder libs (only looked at if it is there)
  set_target_properties(best3dgame PROPERTIES BUILD_RPATH "$ORIGIN/libs")
endif()

if(CMAKE_HOST_WIN32)
  # Building works while a program is running (the editor is open): it is moved aside before the new one is linked
  foreach(target best3dgame best3dgame_editor best3dgame_server)
    add_custom_command(TARGET ${target} PRE_LINK
      COMMAND cmd /c call "$<SHELL_PATH:${CMAKE_SOURCE_DIR}/tools/free_program.bat>" "$<SHELL_PATH:$<TARGET_FILE:${target}>>")
  endforeach()
endif()

if(MSVC)
  # Debug: console window (for validation output). Release: plain window.
  foreach(target best3dgame best3dgame_editor)
    target_link_options(${target} PRIVATE
      "$<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS>"
      "$<$<CONFIG:Release>:/ENTRY:mainCRTStartup>"
      # Without it a computer that has no Vulkan never starts the program and shows a message of Windows nobody
      # understands; so the program says itself what is missing (VulkanContext::init)
      /DELAYLOAD:vulkan-1.dll)
    target_link_libraries(${target} PRIVATE delayimp)
  endforeach()
endif()
