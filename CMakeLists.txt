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

if(NOT WIN32)
  # Fenster und Eingabe über SDL3 (X11/Wayland), Schrift über FreeType + fontconfig
  find_package(SDL3 REQUIRED CONFIG)
  find_package(Freetype REQUIRED)
  find_package(Fontconfig REQUIRED)
endif()

# --- Shader -> SPIR-V als Zahlenliste (<name>.inc), wird direkt in die exe einkompiliert ---
set(SHADERS
  sky.vert     sky.frag
  world.vert   terrain.frag   water.frag   character.frag
  tree.vert    bark.frag      leaves.frag
  grass.vert   grass.frag
  hud.vert     hud.frag
  treeshadow.frag
)
# Diese gibt es zusätzlich mit Raytracing-Schatten (-DRAY_SHADOWS, <name>.rt.inc) und mit Shadow Maps
# (-DMAP_SHADOWS, <name>.sm.inc)
set(RAY_SHADOW_SHADERS terrain.frag water.frag character.frag bark.frag leaves.frag grass.vert grass.frag tree.vert)
# Baum-Vertex-Shader für die Shadow Maps (ohne Wind, -DSHADOW_CASTER, tree.vert.caster.inc)
set(CASTER_SHADERS tree.vert)
# per #include eingebundene Dateien (Änderung -> alle Shader neu bauen)
set(SHADER_INCLUDES
  ${CMAKE_SOURCE_DIR}/shaders/common.glsl
  ${CMAKE_SOURCE_DIR}/shaders/tree.glsl
  ${CMAKE_SOURCE_DIR}/shaders/leafpattern.glsl
  ${CMAKE_SOURCE_DIR}/shaders/shadow.glsl)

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

# --- Gemeinsamer Code von Spiel und Server (Welt, Bewegung, Netzwerk; ohne Vulkan) ---
set(COMMON_SOURCES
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

  src/game/Combat.cpp
  src/game/Combat.h
  src/game/Equipment.cpp
  src/game/Equipment.h
  src/game/Faction.cpp
  src/game/Faction.h
  src/game/NpcAi.cpp
  src/game/NpcAi.h
  src/game/Forest.cpp
  src/game/Forest.h
  src/game/Grass.cpp
  src/game/Grass.h
  src/game/OcclusionMap.cpp
  src/game/OcclusionMap.h
  src/game/PlayerMovement.cpp
  src/game/PlayerMovement.h
  src/game/Race.cpp
  src/game/Race.h
  src/game/Terrain.cpp
  src/game/Terrain.h
  src/game/Trees.cpp
  src/game/Trees.h
  src/game/World.cpp
  src/game/World.h

  src/net/Protocol.cpp
  src/net/Protocol.h
  src/net/Socket.cpp
  src/net/Socket.h
)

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

add_library(b3d_common STATIC ${COMMON_SOURCES})
apply_project_options(b3d_common)
if(WIN32)
  target_link_libraries(b3d_common PUBLIC ws2_32 iphlpapi shell32)
endif()

# --- Server-Logik: im dedizierten Server und im Spiel ("Spiel hosten") ---
set(SERVER_SOURCES
  src/server/HostedServer.cpp
  src/server/HostedServer.h
  src/server/Server.cpp
  src/server/Server.h
  src/server/WorldStore.cpp
  src/server/WorldStore.h
)
find_package(Threads REQUIRED)
add_library(b3d_server STATIC ${SERVER_SOURCES})
apply_project_options(b3d_server)
target_link_libraries(b3d_server PUBLIC b3d_common Threads::Threads)

# --- Dedizierter Server (Konsolenprogramm, keine GPU nötig) ---
add_executable(best3dgame_server src/server/main.cpp)
apply_project_options(best3dgame_server)
target_link_libraries(best3dgame_server PRIVATE b3d_server)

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

  src/renderer/AttachmentImage.cpp
  src/renderer/AttachmentImage.h
  src/renderer/Buffer.cpp
  src/renderer/Buffer.h
  src/renderer/Camera.h
  src/renderer/DynamicBuffer.cpp
  src/renderer/DynamicBuffer.h
  src/renderer/Frustum.h
  src/renderer/GrassRenderer.cpp
  src/renderer/GrassRenderer.h
  src/renderer/Font.cpp
  src/renderer/HudRenderer.cpp
  src/renderer/HudRenderer.h
  src/renderer/Mesh.cpp
  src/renderer/Mesh.h
  src/renderer/Overlay.cpp
  src/renderer/Overlay.h
  src/renderer/Pipeline.cpp
  src/renderer/Pipeline.h
  src/renderer/Renderer.cpp
  src/renderer/Renderer.h
  src/renderer/ReflectionProbe.cpp
  src/renderer/ReflectionProbe.h
  src/renderer/ShadowMaps.cpp
  src/renderer/ShadowMaps.h
  src/renderer/SceneCopy.cpp
  src/renderer/SceneCopy.h
  src/renderer/ShadowScene.cpp
  src/renderer/ShadowScene.h
  src/renderer/SceneConstants.h
  src/renderer/SkyRenderer.cpp
  src/renderer/SkyRenderer.h
  src/renderer/Swapchain.cpp
  src/renderer/Swapchain.h
  src/renderer/VkCheck.h
  src/renderer/VulkanContext.cpp
  src/renderer/VulkanContext.h
  src/renderer/TreeData.h
  src/renderer/TreeRenderer.cpp
  src/renderer/TreeRenderer.h
  src/renderer/WorldRenderer.cpp
  src/renderer/WorldRenderer.h

  src/game/CharacterScreen.cpp
  src/game/CombatEffects.cpp
  src/game/CombatEffects.h
  src/game/CharacterScreen.h
  src/game/FpsCounter.h
  src/game/Game.cpp
  src/game/Game.h
  src/game/GameAudio.cpp
  src/game/GameAudio.h
  src/game/GameUi.cpp
  src/game/ItemIcons.cpp
  src/game/ItemIcons.h
  src/game/Player.cpp
  src/game/Player.h
  src/game/PlayerInventory.cpp
  src/game/PlayerInventory.h
  src/game/PlayerModel.cpp
  src/game/PlayerModel.h
  src/game/RemotePlayers.cpp
  src/game/RemotePlayers.h
  src/game/TreeEffects.cpp
  src/game/TreeEffects.h
  src/game/TreeModels.cpp
  src/game/TreeModels.h
  src/game/Ui.cpp
  src/game/Ui.h

  src/net/NetClient.cpp
  src/net/NetClient.h
)

if(WIN32)
  list(APPEND SOURCES src/platform/Window.cpp src/platform/AudioDevice.cpp)
else()
  list(APPEND SOURCES src/platform/WindowSdl.cpp src/platform/AudioDeviceSdl.cpp)
endif()

add_executable(best3dgame ${SOURCES} ${SHADER_INCS})
apply_project_options(best3dgame)
target_include_directories(best3dgame PRIVATE ${SHADER_OUT})
target_link_libraries(best3dgame PRIVATE b3d_server Vulkan::Vulkan)

if(WIN32)
  target_compile_definitions(best3dgame PRIVATE VK_USE_PLATFORM_WIN32_KHR)
  target_link_libraries(best3dgame PRIVATE ole32) # COM für WASAPI (Ton)
else()
  target_link_libraries(best3dgame PRIVATE SDL3::SDL3 Freetype::Freetype Fontconfig::Fontconfig)
endif()

if(MSVC)
  # Debug: Konsolenfenster (für Validation-Ausgaben). Release: reines Fenster.
  target_link_options(best3dgame PRIVATE
    "$<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS>"
    "$<$<CONFIG:Release>:/ENTRY:mainCRTStartup>")
endif()
