#pragma once

#include <vector>

#include "renderer/ModelData.h"

// Modelle aus Dateien (in Blender gebaut, als glTF exportiert): liegen neben dem Programm unter models/ (Quelle im
// Projekt: assets/models, CMake kopiert sie). Welche Datei zu welchem ModelId gehört, steht in ImportedModels.cpp.
//
// Aus Blender: Datei > Exportieren > glTF 2.0, Format "glTF Separate" (oder .glb), +Y oben, Normalen, UVs und
// Tangenten an; Maßstab 1 = 1 m, Fußpunkt im Ursprung, Vorderseite nach -Y in Blender (wird -z im Spiel).
// Jedes Material wird ein Teil mit eigenen Texturen (ModelPart, ein Draw je Teil): Grundfarbe, Normal Map und ORM
// (Verdeckung/Rauheit/Metall, wie Blender sie backt); größer als 1024² wird beim Laden verkleinert. Grundfarbe,
// Rauheit und Metall des Materials wirken als Faktoren (wie in glTF), auch ohne Textur. Metall (> 0,5) glänzt wie
// Metall der Figuren, sonst Licht wie Stoff/Holz (characterlight.glsl). Normal-Map-Stärke und Verdeckungsstärke aus
// dem Material werden nicht ausgewertet (Blender exportiert 1).
//
// Liefert je ModelId ein ModelData (Reihenfolge = ModelId). Fehlt eine Datei oder ist sie kaputt, bleibt der Eintrag
// leer – das Spiel zeichnet dann das eingebaute Ersatzmodell (z. B. appendBed); die Ausgabe nennt den Grund.
std::vector<ModelData> loadImportedModels();
