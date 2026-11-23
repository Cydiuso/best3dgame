#pragma once

// Android only (main.cpp calls it before the game): on the phone the game is a library inside the app, there is no
// program folder and no $HOME. Here
//   - settings and worlds are put into the app storage ($HOME, $XDG_CONFIG_HOME, $XDG_DATA_HOME, core/System),
//   - the game files from the APK (assets/: ground textures, models) are unpacked there – only if their list
//   (assets/files.txt, android/BuildApk.cmake) changed since last time – and reported as the program folder
//   (setExecutableDir), so the game finds them as on the PC.
void prepareAndroidApp();
