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
  message(FATAL_ERROR "glslc nicht gefunden - ist das Vulkan SDK (Windows) bzw. shaderc (Linux) installiert?")
endif()

if(ANDROID)
  # Android (android/, build-android.bat): Fenster, Ton und Touch über SDL3, Schrift über FreeType – dieselben
  # Bibliotheken wie unter Linux, hier aus dem Quelltext gebaut (feste Versionen, beim ersten Konfigurieren geladen).
  # Kein fontconfig: die Systemschriften liegen fest in /system/fonts (Font.cpp)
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
  # Fenster und Eingabe über SDL3 (X11/Wayland), Schrift über FreeType + fontconfig
  find_package(SDL3 REQUIRED CONFIG)
  find_package(Freetype REQUIRED)
  find_package(Fontconfig REQUIRED)
endif()

# --- Shader -> SPIR-V als Zahlenliste (<name>.inc), wird direkt in die exe einkompiliert ---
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
  treeshadow.frag  treefarshadow.vert  treefarshadow.frag  treedepth.frag
  particle.vert  particle.frag
  clouds.vert    clouds.frag    cloudresolve.frag    cloudcomposite.frag
  lightshafts.frag    lightshaftmask.frag lightshaftblur.frag lightshaftcomposite.frag
  post.vert  post.frag  bloomdown.frag  bloomup.frag  ssao.frag  ssaoblur.frag  ssaoapply.frag  terrainshadow.frag
  grasscontact.vert  grasscontact.frag
)
# Diese gibt es zusätzlich mit Raytracing-Schatten (-DRAY_SHADOWS, <name>.rt.inc) und mit Shadow Maps
# (-DMAP_SHADOWS, <name>.sm.inc)
set(RAY_SHADOW_SHADERS terrain.frag water.frag waterfall.frag character.frag toon.frag model.frag bark.frag leaves.frag grass.vert
  grass.frag tree.vert particle.vert lightshafts.frag)
# Vertex-Shader für die Shadow Maps (ohne Wind, -DSHADOW_CASTER, *.vert.caster.inc)
set(CASTER_SHADERS tree.vert props.vert)
# per #include eingebundene Dateien (Änderung -> alle Shader neu bauen)
set(SHADER_INCLUDES
  ${CMAKE_SOURCE_DIR}/shaders/common.glsl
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

# --- Physik: Jolt Physics (MIT-Lizenz, github.com/jrouwe/JoltPhysics) ---
# Wird beim ersten Konfigurieren heruntergeladen (feste Version). Offline: -DFETCHCONTENT_SOURCE_DIR_JOLTPHYSICS=<Ordner>
# mit einem entpackten Stand derselben Version. Plattformübergreifend deterministisch: Server unter Linux und Windows
# rechnen gleich (der Server ist ohnehin die Autorität, src/world/LogPhysics.h).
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

# --- Gemeinsamer Code von Spiel und Server (Welt, Bewegung, Netzwerk; ohne Vulkan) ---
set(COMMON_SOURCES
  src/scene/Scene.cpp # Szenen/Maps des Editors (Editor, Spiel, Server)
  src/scene/Scene.h
  src/world/HeightGrid.h
  src/world/GroundSurface.cpp
  src/world/GroundSurface.h
  src/world/LogPhysics.cpp
  src/world/LogPhysics.h
  src/models/TreeModels.cpp # Baummodelle; der Server braucht daraus die Stämme (Kollision)
  src/models/TreeModels.h
  src/core/CommandLine.cpp
  src/core/CommandLine.h
  src/core/Log.cpp
  src/core/Log.h
  src/core/System.cpp
  src/core/System.h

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
  src/rules/NpcAi.cpp
  src/rules/Defense.cpp
  src/rules/SideScroller.cpp
  src/rules/SideScroller.h
  src/rules/Resources.cpp
  src/rules/Crafting.cpp
  src/rules/Building.cpp
  src/rules/Pathing.cpp
  src/rules/NpcAi.h
  src/world/Forest.cpp
  src/world/Forest.h
  src/world/Grass.cpp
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
  src/net/Content.cpp
  src/net/Protocol.h
  src/net/Socket.cpp
  src/net/Socket.h

  # Visuelle Logik und Projekte (Vorlagen, Spielmodus als Graph): Editor, Spiel und Server
  src/logic/LogicNodes.cpp
  src/logic/LogicNodes.h
  src/logic/LogicGraph.cpp
  src/logic/LogicGraph.h
  src/logic/LogicProgram.cpp
  src/logic/LogicProgram.h
  src/logic/Project.cpp
  src/logic/Project.h
)

# --- Beispielprojekt (assets/projekte/verteidigung) als Zahlenliste ins Programm (logic/Project.cpp) ---
set(EMBED_OUT ${CMAKE_BINARY_DIR}/embedded)
file(MAKE_DIRECTORY ${EMBED_OUT})
set(EMBED_INCS)
# Quelle unter assets | Name der eingebetteten Datei: Beispiel "Verteidigung", Beispiel "Sprunglauf" mit seiner Karte
set(EMBED_FILES
  "projekte/verteidigung/projekt.txt|projekt.txt"
  "projekte/verteidigung/vorlagen.txt|vorlagen.txt"
  "projekte/verteidigung/modus.txt|modus.txt"
  "projekte/sprunglauf/projekt.txt|sprunglauf-projekt.txt"
  "projekte/sprunglauf/vorlagen.txt|sprunglauf-vorlagen.txt"
  "projekte/sprunglauf/modus.txt|sprunglauf-modus.txt"
  "szenen/sprunglauf/szene.txt|sprunglauf-szene.txt")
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
    COMMENT "Projekt einbetten: ${file}")
  list(APPEND EMBED_INCS ${out})
endforeach()

function(apply_project_options target)
  target_include_directories(${target} PRIVATE src)
  if(WIN32)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WINSOCK_DEPRECATED_NO_WARNINGS)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8 /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-missing-field-initializers -finput-charset=UTF-8 -fexec-charset=UTF-8)
  endif()
endfunction()

add_library(b3d_common STATIC ${COMMON_SOURCES} ${EMBED_INCS})
apply_project_options(b3d_common)
target_include_directories(b3d_common PRIVATE ${EMBED_OUT})
target_link_libraries(b3d_common PUBLIC Jolt)
if(WIN32)
  target_link_libraries(b3d_common PUBLIC ws2_32 iphlpapi shell32)
elseif(ANDROID)
  target_link_libraries(b3d_common PUBLIC log) # core/Log schreibt ins Systemprotokoll (logcat)
endif()

# --- Server-Logik: im dedizierten Server und im Spiel ("Spiel hosten") ---
set(SERVER_SOURCES
  src/server/HostedServer.cpp
  src/server/HostedServer.h
  src/server/Server.cpp
  src/server/ServerDefense.cpp
  src/server/ServerLogic.cpp
  src/server/ServerChat.cpp
  src/server/KiRunner.cpp
  src/server/Server.h
  src/server/WorldStore.cpp
  src/server/WorldStore.h
)
find_package(Threads REQUIRED)
add_library(b3d_server STATIC ${SERVER_SOURCES})
apply_project_options(b3d_server)
target_link_libraries(b3d_server PUBLIC b3d_common Threads::Threads)

# --- Dedizierter Server (Konsolenprogramm, keine GPU nötig) ---
if(NOT ANDROID) # auf dem Handy nur das Spiel (es kann trotzdem selbst hosten)
add_executable(best3dgame_server src/server/main.cpp)
apply_project_options(best3dgame_server)
target_link_libraries(best3dgame_server PRIVATE b3d_server)
# MCP-Server für die KI im Chat (tools/mcp) neben die Programme: KiRunner startet ihn von dort (mcp/server.mjs)
add_custom_command(TARGET best3dgame_server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/tools/mcp/server.mjs
          $<TARGET_FILE_DIR:best3dgame_server>/mcp/server.mjs)
endif()

# --- Spiel ---
set(SOURCES
  src/main.cpp

  src/platform/AudioDevice.h
  src/platform/Clock.h
  src/platform/Input.h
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
  src/renderer/passes/PostProcess.cpp
  src/renderer/passes/PostProcess.h
  src/renderer/passes/AmbientOcclusion.cpp
  src/renderer/passes/AmbientOcclusion.h
  src/renderer/passes/PostShared.h
  src/renderer/ColorGrading.cpp
  src/renderer/ColorGrading.h
  src/renderer/passes/HudRenderer.h
  src/renderer/vulkan/Mesh.cpp
  src/renderer/vulkan/Mesh.h
  src/renderer/overlay/Overlay.cpp
  src/renderer/overlay/Overlay.h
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
  src/game/ModelViewer.cpp
  src/game/ModelViewer.h
  src/game/SkyLight.cpp
  src/game/SkyLight.h
  src/ui/ItemIcons.cpp
  src/ui/ItemIcons.h
  src/game/Player.cpp
  src/game/Player.h
  src/game/TouchControls.cpp
  src/game/TouchControls.h
  src/game/PlayerInventory.cpp
  src/game/PlayerInventory.h
  src/models/PlayerModel.cpp
  src/models/PropModels.cpp
  src/models/MonsterModel.cpp
  src/models/BuildingModels.cpp
  src/models/ModelKit.cpp
  src/models/ModelKit.h
  src/models/SproutModel.cpp
  src/models/SproutModel.h
  src/models/GltfFile.cpp
  src/models/GltfFile.h
  src/models/ImportedModels.cpp
  src/models/ImportedModels.h
  src/models/PlayerModel.h
  src/game/RemotePlayers.cpp
  src/game/DefenseView.cpp
  src/game/RemotePlayers.h
  src/effects/TreeEffects.cpp
  src/effects/Ambience.cpp
  src/effects/TorchFire.cpp
  src/effects/GrassTrail.cpp
  src/effects/GrassTrail.h
  src/effects/TorchFire.h
  src/game/GrassField.cpp
  src/game/SceneObjects.cpp
  src/game/CollisionDebug.cpp
  src/game/CollisionDebug.h
  src/effects/TreeEffects.h
  src/ui/Ui.cpp
  src/ui/Ui.h

  src/net/NetClient.cpp
  src/net/NetClient.h
)

if(WIN32)
  list(APPEND SOURCES src/platform/Window.cpp src/platform/AudioDevice.cpp)
else()
  list(APPEND SOURCES src/platform/WindowSdl.cpp src/platform/AudioDeviceSdl.cpp)
endif()

# Alles außer main als Bibliothek: das Spiel und der Editor (best3dgame_editor) nutzen denselben Renderer
list(REMOVE_ITEM SOURCES src/main.cpp)
add_library(b3d_client STATIC ${SOURCES} ${SHADER_INCS})
apply_project_options(b3d_client)
target_include_directories(b3d_client PUBLIC ${SHADER_OUT})
# stb_image (Bilddateien lesen, gemeinfrei, eine Header-Datei): als SYSTEM, damit seine Warnungen nicht stören
target_include_directories(b3d_client SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(b3d_client PUBLIC b3d_server Vulkan::Vulkan)
if(WIN32)
  target_compile_definitions(b3d_client PUBLIC VK_USE_PLATFORM_WIN32_KHR)
  target_link_libraries(b3d_client PUBLIC ole32) # COM für WASAPI (Ton)
elseif(ANDROID)
  target_link_libraries(b3d_client PUBLIC SDL3::SDL3 freetype android log)
else()
  target_link_libraries(b3d_client PUBLIC SDL3::SDL3 Freetype::Freetype Fontconfig::Fontconfig)
endif()

if(ANDROID)
  # Auf Android ist das Spiel eine Bibliothek libmain.so: SDLActivity (Java) lädt sie und ruft SDL_main auf.
  # Die APK baut das Ziel "apk" (android/BuildApk.cmake: javac, d8, aapt2, apksigner – ohne Gradle)
  add_library(best3dgame SHARED src/main.cpp src/platform/AndroidApp.cpp src/platform/AndroidApp.h)
  set_target_properties(best3dgame PROPERTIES OUTPUT_NAME main)
  apply_project_options(best3dgame)
  target_link_libraries(best3dgame PRIVATE b3d_client)
  include(android/AndroidApk.cmake)
  return() # Editor und Dateien neben dem Programm gibt es auf dem Handy nicht
endif()

add_executable(best3dgame src/main.cpp)
apply_project_options(best3dgame)
target_link_libraries(best3dgame PRIVATE b3d_client)

# --- Szenen-Editor (Karten bauen wie in Unreal/Unity, src/editor) ---
add_executable(best3dgame_editor src/editor/EditorMain.cpp src/editor/Editor.cpp src/editor/Editor.h
               src/editor/EditorGizmo.cpp src/editor/EditorLogic.cpp)
apply_project_options(best3dgame_editor)
target_link_libraries(best3dgame_editor PRIVATE b3d_client)

# Bodentexturen (assets/terrain, ambientCG) und Modelle aus Blender (glTF, models/ImportedModels.h) neben die Programme
foreach(target best3dgame best3dgame_editor)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/terrain
            $<TARGET_FILE_DIR:${target}>/textures/terrain
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/models
            $<TARGET_FILE_DIR:${target}>/models)
endforeach()

if(MSVC)
  # Debug: Konsolenfenster (für Validation-Ausgaben). Release: reines Fenster.
  foreach(target best3dgame best3dgame_editor)
    target_link_options(${target} PRIVATE
      "$<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS>"
      "$<$<CONFIG:Release>:/ENTRY:mainCRTStartup>")
  endforeach()
endif()
