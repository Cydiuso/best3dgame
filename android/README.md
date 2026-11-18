# best3dgame auf Android

Das Spiel läuft auf Android-Handys mit Vulkan 1.3 und Android 13 oder neuer (getestet: Galaxy S24 Ultra, Adreno 750).

Steuerung (src/game/TouchControls): links ein Stick, der unter dem Daumen entsteht (über den Ring hinaus = sprinten),
rechts wischen = umsehen, Knöpfe Angriff (halten, dabei wischen dreht mit), Springen, Benutzen, oben Menü und Tasche.
Zurück-Geste = Esc. In Menüs tippt man wie mit der Maus. Testen per adb, z. B. Stick nach vorn:
`adb shell input swipe 300 1150 300 960 4000`.

## Bauen und starten

```sh
build-android.bat              # Windows: baut build/android-Release/best3dgame.apk, installiert und startet sie
./build-android.sh             # Linux
build-android.bat Release nur-bauen
```

Voraussetzungen:

- **Android SDK** (`%ANDROID_HOME%`, sonst `%LOCALAPPDATA%\Android\Sdk` bzw. `~/Android/Sdk`) mit den Paketen
  `platform-tools`, `build-tools;36.0.0`, `platforms;android-36` und einem NDK (`ndk;29.x`). Ohne Android Studio:
  Kommandozeilen-Werkzeuge von developer.android.com laden, dann
  `sdkmanager --sdk_root=SDK --package_file=pakete.txt` (Paketnamen je Zeile; unter cmd trennt `;` sonst die Namen).
- **JDK** 11 oder neuer (javac, jar, keytool) und **CMake** mit **Ninja** (unter Windows aus Visual Studio).
- Am Handy: Entwickleroptionen, **USB-Debugging** an. Samsung: "Automatische Sperre" aus, sonst kommt die Abfrage
  "USB-Debugging zulassen?" nicht.

## Wie es aufgebaut ist

- Das Spiel ist `libmain.so`. **SDL3** (Fenster, Ton, Touch, wie unter Linux) und **FreeType** (Schrift aus
  `/system/fonts`) werden per CMake FetchContent aus dem Quelltext gebaut.
- `java/.../B3dActivity.java` erbt SDLs `SDLActivity`; Testargumente wie am PC über das Intent-Extra `args`:
  `adb shell am start -n org.best3dgame.spiel/.B3dActivity --es args "--time 22.5 --run-npcs"`
- `AndroidApk.cmake` / `BuildApk.cmake` packen die APK ohne Gradle (javac, d8, aapt2, aapt, zipalign, apksigner).
  Signiert wird mit `~/.android/debug.keystore` (wird bei Bedarf angelegt).
- Bodentexturen und Modelle liegen in der APK unter `assets/` und werden beim ersten Start (bzw. nach einem Update)
  in den App-Speicher ausgepackt (`src/platform/AndroidApp.cpp`); Einstellungen und Welten liegen ebenfalls dort.
- Das System dreht das Bild (Display hochkant, Spiel quer): `Swapchain::rotatedByCompositor`.
- Ausgaben: `adb logcat -s best3dgame SDL`. Dateien der App: `adb shell run-as org.best3dgame.spiel ls files`.

## Offen

- Touch: Schnellleiste antippen, Bauen/Verteidigung (B, V, N, G), Charakteransicht mit Ziehen und Rechtsklick
  (Anlegen) – dort gibt es bisher nur Tippen als Linksklick.
- App wechseln und zurück: Android nimmt dabei die Zeichenfläche weg; der Renderer legt Surface und Swapchain dann
  noch nicht neu an.
