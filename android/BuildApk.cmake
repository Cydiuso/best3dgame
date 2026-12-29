# Builds the APK from the finished parts (cmake -P, called by the target "apk" in AndroidApk.cmake; the parameters
# are there). Steps:
#   1. Java: the classes of SDL (org.libsdl.app) + B3dActivity -> javac -> jar -> d8 -> classes.dex
#   2. Game files into assets/ (textures/terrain, models) and a list files.txt (path + size) – the game
#      unpacks them into the app storage at start (src/platform/AndroidApp.cpp) if the list has changed
#   3. aapt2: manifest -> APK, aapt: classes.dex, the .so files and the assets added to it
#   4. zipalign, apksigner with the debug key (~/.android/debug.keystore, created when needed)

if(CMAKE_HOST_WIN32)
  set(bat ".bat")
  set(exe ".exe")
endif()

# Run a tool, abort with its output on failure
function(run)
  cmake_parse_arguments(RUN "" "WORKING_DIRECTORY" "COMMAND" ${ARGN})
  if(NOT RUN_WORKING_DIRECTORY)
    set(RUN_WORKING_DIRECTORY "${WORK}")
  endif()
  execute_process(COMMAND ${RUN_COMMAND} WORKING_DIRECTORY "${RUN_WORKING_DIRECTORY}"
                  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "Failed (${result}): ${RUN_COMMAND}\n${output}")
  endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/classes" "${WORK}/stage/lib/${ABI}" "${WORK}/assets")

# 1. Java -> classes.dex (via a jar: otherwise the many class files would blow the command line under Windows)
file(GLOB_RECURSE java_sources "${SDL_JAVA}/*.java" "${GAME_JAVA}/*.java")
run(COMMAND "${JAVAC}" --release 11 -nowarn -encoding UTF-8 -classpath "${PLATFORM_JAR}" -d "${WORK}/classes"
            ${java_sources})
run(COMMAND "${JAR}" cf "${WORK}/classes.jar" -C "${WORK}/classes" .)
run(COMMAND "${BUILD_TOOLS}/d8${bat}" --release --min-api ${MIN_SDK} --lib "${PLATFORM_JAR}"
            --output "${WORK}/stage" "${WORK}/classes.jar")

# 2. Game files (into stage/assets – they go in with aapt in step 3: aapt2 -A writes backslashes into the paths
#    under Windows, Android does not find the files then)
#    A file lies there under its number, files.txt says "SIZE PATH" line by line: the names of an example (spaces, umlauts)
#    never have to be names of an asset
file(COPY "${TERRAIN_DIR}/" DESTINATION "${WORK}/files/textures/terrain")
file(COPY "${EXAMPLES_DIR}/" DESTINATION "${WORK}/files/examples")
file(GLOB_RECURSE asset_files RELATIVE "${WORK}/files" "${WORK}/files/*")
list(SORT asset_files)
file(MAKE_DIRECTORY "${WORK}/stage/assets/files")
set(listing "")
set(apk_entries "")
set(number 0)
foreach(f IN LISTS asset_files)
  math(EXPR number "${number} + 1")
  file(SIZE "${WORK}/files/${f}" size)
  file(COPY_FILE "${WORK}/files/${f}" "${WORK}/stage/assets/files/${number}")
  string(APPEND listing "${size} ${f}\n")
  list(APPEND apk_entries "assets/files/${number}")
endforeach()
file(WRITE "${WORK}/stage/assets/files.txt" "${listing}")
list(APPEND apk_entries "assets/files.txt")

# 3. Assemble the APK: aapt2 compiles the manifest, aapt adds the remaining files under exactly these paths
run(COMMAND "${BUILD_TOOLS}/aapt2${exe}" link --manifest "${MANIFEST}" -I "${PLATFORM_JAR}"
            --min-sdk-version ${MIN_SDK} --target-sdk-version 35 --debug-mode -o "${WORK}/unsigned.apk")
file(COPY "${GAME_LIB}" "${SDL_LIB}" DESTINATION "${WORK}/stage/lib/${ABI}")
get_filename_component(game_lib_name "${GAME_LIB}" NAME)
get_filename_component(sdl_lib_name "${SDL_LIB}" NAME)
run(COMMAND "${BUILD_TOOLS}/aapt${exe}" add "${WORK}/unsigned.apk" classes.dex
            "lib/${ABI}/${game_lib_name}" "lib/${ABI}/${sdl_lib_name}" ${apk_entries}
    WORKING_DIRECTORY "${WORK}/stage")

# 4. Align and sign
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
message(STATUS "Done: ${OUT} (${apk_mb} MB)")
