# Android APK (included from CMakeLists.txt, only when building for Android): the target "apk" packs libmain.so (the
# game), libSDL3.so, the Java classes of SDL with our B3dActivity and the game files (ground textures, models) into
# best3dgame.apk in the build folder. Without Gradle: javac/jar/keytool from a JDK, d8/aapt/aapt2/zipalign/apksigner
# from the Android build tools – the steps are in BuildApk.cmake. Usage: build-android.bat or build-android.sh

set(ANDROID_SDK "" CACHE PATH "Android SDK (empty: two levels above the NDK)")
if(NOT ANDROID_SDK)
  # The NDK lies in the SDK under ndk/VERSION (that is how sdkmanager sets it up)
  set(ndk_dir "${ANDROID_NDK}")
  if(NOT ndk_dir)
    set(ndk_dir "${CMAKE_ANDROID_NDK}")
  endif()
  get_filename_component(ANDROID_SDK "${ndk_dir}/../.." ABSOLUTE)
endif()
set(ANDROID_BUILD_TOOLS "36.0.0" CACHE STRING "Version of the Android build tools in the SDK")
set(ANDROID_COMPILE_PLATFORM "android-36" CACHE STRING "android.jar the Java classes are compiled against")

find_package(Java 11 REQUIRED COMPONENTS Development)
get_filename_component(JAVA_BIN_DIR "${Java_JAVAC_EXECUTABLE}" DIRECTORY)
find_program(JAVA_JAR jar HINTS "${JAVA_BIN_DIR}" REQUIRED)
find_program(JAVA_KEYTOOL keytool HINTS "${JAVA_BIN_DIR}" REQUIRED)

add_custom_target(apk ALL
  COMMAND ${CMAKE_COMMAND}
    -DSDK=${ANDROID_SDK}
    -DBUILD_TOOLS=${ANDROID_SDK}/build-tools/${ANDROID_BUILD_TOOLS}
    -DPLATFORM_JAR=${ANDROID_SDK}/platforms/${ANDROID_COMPILE_PLATFORM}/android.jar
    -DMIN_SDK=${CMAKE_SYSTEM_VERSION}
    -DJAVAC=${Java_JAVAC_EXECUTABLE}
    -DJAR=${JAVA_JAR}
    -DKEYTOOL=${JAVA_KEYTOOL}
    -DSDL_JAVA=${sdl3_SOURCE_DIR}/android-project/app/src/main/java
    -DGAME_JAVA=${CMAKE_SOURCE_DIR}/android/java
    -DMANIFEST=${CMAKE_SOURCE_DIR}/android/AndroidManifest.xml
    -DGAME_LIB=$<TARGET_FILE:best3dgame>
    -DSDL_LIB=$<TARGET_FILE:SDL3-shared>
    -DABI=${ANDROID_ABI}
    -DTERRAIN_DIR=${CMAKE_SOURCE_DIR}/assets/terrain
    -DEXAMPLES_DIR=${CMAKE_SOURCE_DIR}/assets/projects
    -DWORK=${CMAKE_BINARY_DIR}/apk
    -DOUT=${CMAKE_BINARY_DIR}/best3dgame.apk
    -P ${CMAKE_SOURCE_DIR}/android/BuildApk.cmake
  COMMENT "Packing the APK: best3dgame.apk"
  VERBATIM)
add_dependencies(apk best3dgame SDL3-shared)
