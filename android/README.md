# best3dgame on Android

The game runs on Android phones with Vulkan 1.3 and Android 13 or newer (tested: Galaxy S24 Ultra, Adreno 750).

Controls (src/game/TouchControls): on the left a stick that appears under the thumb (beyond the ring = sprint),
swiping on the right = look around, buttons attack (hold it, swiping meanwhile turns along), jump, use, at the top menu
and bag. The back gesture = Esc. In menus you tap like with the mouse. Testing via adb, e.g. stick forward:
`adb shell input swipe 300 1150 300 960 4000`.

## Building and starting

```sh
build-android.bat              # Windows: builds build/android-Release/best3dgame.apk, installs and starts it
./build-android.sh             # Linux
build-android.bat Release build-only
```

Requirements:

- **Android SDK** (`%ANDROID_HOME%`, otherwise `%LOCALAPPDATA%\Android\Sdk` or `~/Android/Sdk`) with the packages
  `platform-tools`, `build-tools;36.0.0`, `platforms;android-36` and an NDK (`ndk;29.x`). Without Android Studio:
  download the command line tools from developer.android.com, then
  `sdkmanager --sdk_root=SDK --package_file=packages.txt` (one package name per line; under cmd `;` would otherwise
  split the names).
- **JDK** 11 or newer (javac, jar, keytool) and **CMake** with **Ninja** (under Windows from Visual Studio).
- On the phone: developer options, **USB debugging** on. Samsung: turn "Auto Blocker" off, otherwise the question
  "Allow USB debugging?" does not come.

## How it is built

- The game is `libmain.so`. **SDL3** (window, sound, touch, as under Linux) and **FreeType** (font from
  `/system/fonts`) are built from source via CMake FetchContent.
- `java/.../B3dActivity.java` inherits SDL's `SDLActivity`; test arguments as on the PC via the intent extra `args`:
  `adb shell am start -n org.best3dgame.game/.B3dActivity --es args "--time 22.5 --run-npcs"`
- `AndroidApk.cmake` / `BuildApk.cmake` pack the APK without Gradle (javac, d8, aapt2, aapt, zipalign, apksigner).
  It is signed with `~/.android/debug.keystore` (created when needed).
- Ground textures and the examples lie in the APK under `assets/` and are unpacked into the app storage at the first start
  (or after an update) (`src/platform/AndroidApp.cpp`, list `assets/files.txt`); settings and worlds lie there too.
- The package is `org.best3dgame.game` (until November 2026 `org.best3dgame.spiel` – an installed old version stays
  as a separate app and can be uninstalled).
- The system rotates the picture (display portrait, game landscape): `Swapchain::rotatedByCompositor`.
- Output: `adb logcat -s best3dgame SDL`. Files of the app: `adb shell run-as org.best3dgame.game ls files`.

## Open

- Touch: tapping the hotbar, building/defense (B, V, N, G), character view with dragging and right click (equipping)
  – so far there is only tapping as a left click there.
- Switching apps and back: Android takes the drawing surface away; the renderer does not create surface and swapchain
  anew yet.
