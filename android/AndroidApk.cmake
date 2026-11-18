# Android-APK (aus CMakeLists.txt eingebunden, nur beim Bauen für Android): Ziel "apk" packt libmain.so (das Spiel),
# libSDL3.so, SDLs Java-Klassen mit unserer B3dActivity und die Spieldateien (Bodentexturen, Modelle) zu
# best3dgame.apk im Build-Ordner. Ohne Gradle: javac/jar/keytool aus einem JDK, d8/aapt/aapt2/zipalign/apksigner aus
# den Android-Build-Tools – die Schritte stehen in BuildApk.cmake. Aufruf: build-android.bat bzw. build-android.sh

set(ANDROID_SDK "" CACHE PATH "Android SDK (leer: zwei Ebenen über dem NDK)")
if(NOT ANDROID_SDK)
  # NDK liegt im SDK unter ndk/VERSION (so legt sdkmanager es an)
  set(ndk_dir "${ANDROID_NDK}")
  if(NOT ndk_dir)
    set(ndk_dir "${CMAKE_ANDROID_NDK}")
  endif()
  get_filename_component(ANDROID_SDK "${ndk_dir}/../.." ABSOLUTE)
endif()
set(ANDROID_BUILD_TOOLS "36.0.0" CACHE STRING "Version der Android-Build-Tools im SDK")
set(ANDROID_COMPILE_PLATFORM "android-36" CACHE STRING "android.jar, gegen das die Java-Klassen übersetzt werden")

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
    -DMODELS_DIR=${CMAKE_SOURCE_DIR}/assets/models
    -DWORK=${CMAKE_BINARY_DIR}/apk
    -DOUT=${CMAKE_BINARY_DIR}/best3dgame.apk
    -P ${CMAKE_SOURCE_DIR}/android/BuildApk.cmake
  COMMENT "APK packen: best3dgame.apk"
  VERBATIM)
add_dependencies(apk best3dgame SDL3-shared)
