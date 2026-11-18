#pragma once

// Nur Android (main.cpp ruft es vor dem Spiel auf): Auf dem Handy ist das Spiel eine Bibliothek in der App, es gibt
// keinen Programmordner und kein $HOME. Hier werden
//   - Einstellungen und Welten in den App-Speicher gelegt ($HOME, $XDG_CONFIG_HOME, $XDG_DATA_HOME, core/System),
//   - die Spieldateien aus der APK (assets/: Bodentexturen, Modelle) dorthin ausgepackt – nur wenn sich ihre Liste
//     (assets/dateien.txt, android/BuildApk.cmake) seit dem letzten Mal geändert hat – und als Programmordner
//     gemeldet (setExecutableDir), damit das Spiel sie wie am PC findet.
void prepareAndroidApp();
