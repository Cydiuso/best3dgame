#pragma once

#include <vector>

#include "renderer/ModelData.h"

// Modelle aus Dateien (in Blender gebaut, als glTF exportiert): liegen neben dem Programm unter models/ (Quelle im
// Projekt: assets/models, CMake kopiert sie). Welche Datei zu welchem ModelId gehört, steht in ImportedModels.cpp.
//
// Aus Blender: Datei > Exportieren > glTF 2.0, Format "glTF Separate" (oder .glb), +Y oben, Normalen, UVs und
// Tangenten an; Maßstab 1 = 1 m, Fußpunkt im Ursprung, Vorderseite nach -Y in Blender (wird -z im Spiel).
// Je Modell zählt eine Textur je Art: Grundfarbe, Normal Map und ORM (Verdeckung/Rauheit/Metall, wie Blender sie
// backt); größer als 1024² wird beim Laden verkleinert. Materialien ohne Texturen nehmen ihre Grundfarbe; Metall
// (metallic > 0,5) glänzt wie Metall der Figuren, sonst Licht wie Stoff/Holz (characterlight.glsl). Normal-Map-Stärke
// und Verdeckungsstärke aus dem Material werden nicht ausgewertet (Blender exportiert 1).
//
// Liefert je ModelId ein ModelData (Reihenfolge = ModelId). Fehlt eine Datei oder ist sie kaputt, bleibt der Eintrag
// leer – das Spiel zeichnet dann das eingebaute Ersatzmodell (z. B. appendBed); die Ausgabe nennt den Grund.
std::vector<ModelData> loadImportedModels();
