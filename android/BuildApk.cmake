# Baut die APK aus den fertigen Teilen (cmake -P, aufgerufen vom Ziel "apk" in AndroidApk.cmake; dort stehen die
# Parameter). Schritte:
#   1. Java: SDLs Klassen (org.libsdl.app) + B3dActivity -> javac -> jar -> d8 -> classes.dex
#   2. Spieldateien nach assets/ (textures/terrain, models) und eine Liste dateien.txt (Pfad + Größe) – das Spiel
#      packt sie beim Start in den App-Speicher aus (src/platform/AndroidApp.cpp), wenn sich die Liste geändert hat
#   3. aapt2: Manifest -> APK, aapt: classes.dex, die .so-Dateien und die assets dazu
#   4. zipalign, apksigner mit dem Debug-Schlüssel (~/.android/debug.keystore, wird bei Bedarf angelegt)

if(CMAKE_HOST_WIN32)
  set(bat ".bat")
  set(exe ".exe")
endif()

# Werkzeug ausführen, bei Fehler mit seiner Ausgabe abbrechen
function(run)
  cmake_parse_arguments(RUN "" "WORKING_DIRECTORY" "COMMAND" ${ARGN})
  if(NOT RUN_WORKING_DIRECTORY)
    set(RUN_WORKING_DIRECTORY "${WORK}")
  endif()
  execute_process(COMMAND ${RUN_COMMAND} WORKING_DIRECTORY "${RUN_WORKING_DIRECTORY}"
                  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "Fehlgeschlagen (${result}): ${RUN_COMMAND}\n${output}")
  endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/classes" "${WORK}/stage/lib/${ABI}" "${WORK}/assets")

# 1. Java -> classes.dex (über ein jar: die vielen Klassendateien sprengten sonst die Befehlszeile unter Windows)
file(GLOB_RECURSE java_sources "${SDL_JAVA}/*.java" "${GAME_JAVA}/*.java")
run(COMMAND "${JAVAC}" --release 11 -nowarn -encoding UTF-8 -classpath "${PLATFORM_JAR}" -d "${WORK}/classes"
            ${java_sources})
run(COMMAND "${JAR}" cf "${WORK}/classes.jar" -C "${WORK}/classes" .)
run(COMMAND "${BUILD_TOOLS}/d8${bat}" --release --min-api ${MIN_SDK} --lib "${PLATFORM_JAR}"
            --output "${WORK}/stage" "${WORK}/classes.jar")

# 2. Spieldateien (nach stage/assets – sie kommen in Schritt 3 mit aapt hinein: aapt2 -A schreibt unter Windows
#    Backslashes in die Pfade, Android findet die Dateien dann nicht)
file(COPY "${TERRAIN_DIR}/" DESTINATION "${WORK}/stage/assets/textures/terrain")
file(COPY "${MODELS_DIR}/" DESTINATION "${WORK}/stage/assets/models")
file(GLOB_RECURSE asset_files RELATIVE "${WORK}/stage/assets" "${WORK}/stage/assets/*")
list(SORT asset_files)
set(listing "")
set(apk_entries "")
foreach(f IN LISTS asset_files)
  file(SIZE "${WORK}/stage/assets/${f}" size)
  string(APPEND listing "${size} ${f}\n")
  list(APPEND apk_entries "assets/${f}")
endforeach()
file(WRITE "${WORK}/stage/assets/dateien.txt" "${listing}")
list(APPEND apk_entries "assets/dateien.txt")

# 3. APK zusammensetzen: aapt2 übersetzt das Manifest, aapt fügt die übrigen Dateien unter genau diesen Pfaden an
run(COMMAND "${BUILD_TOOLS}/aapt2${exe}" link --manifest "${MANIFEST}" -I "${PLATFORM_JAR}"
            --min-sdk-version ${MIN_SDK} --target-sdk-version 35 --debug-mode -o "${WORK}/unsigned.apk")
file(COPY "${GAME_LIB}" "${SDL_LIB}" DESTINATION "${WORK}/stage/lib/${ABI}")
get_filename_component(game_lib_name "${GAME_LIB}" NAME)
get_filename_component(sdl_lib_name "${SDL_LIB}" NAME)
run(COMMAND "${BUILD_TOOLS}/aapt${exe}" add "${WORK}/unsigned.apk" classes.dex
            "lib/${ABI}/${game_lib_name}" "lib/${ABI}/${sdl_lib_name}" ${apk_entries}
    WORKING_DIRECTORY "${WORK}/stage")

# 4. Ausrichten und signieren
run(COMMAND "${BUILD_TOOLS}/zipalign${exe}" -f -p 4 "${WORK}/unsigned.apk" "${WORK}/aligned.apk")
if(DEFINED ENV{USERPROFILE})
  set(home "$ENV{USERPROFILE}")
else()
  set(home "$ENV{HOME}")
endif()
set(keystore "${home}/.android/debug.keystore")
if(NOT EXISTS "${keystore}")
  file(MAKE_DIRECTORY "${home}/.android")
  run(COMMAND "${KEYTOOL}" -genkeypair -keystore "${keystore}" -alias androiddebugkey -storepass android
              -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US")
endif()
run(COMMAND "${BUILD_TOOLS}/apksigner${bat}" sign --ks "${keystore}" --ks-pass pass:android --key-pass pass:android
            --ks-key-alias androiddebugkey --out "${OUT}" "${WORK}/aligned.apk")
file(SIZE "${OUT}" apk_size)
math(EXPR apk_mb "${apk_size} / 1048576")
message(STATUS "Fertig: ${OUT} (${apk_mb} MB)")
