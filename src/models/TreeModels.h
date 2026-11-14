#pragma once

#include <cstdint>
#include <span>

#include "world/Trees.h"
#include "renderer/TreeData.h"

// Erzeugt wenige detaillierte Baummodelle (Eichen, Birken, Fichten, Kiefern; je zwei Detailstufen) und ordnet
// jedem Baum der Welt eines davon zu. Die Modelle wachsen prozedural: Stamm mit Wurzelansatz, sich mehrfach
// verzweigende Äste und Blatt- bzw. Nadelbüschel aus Karten, auf die der Shader einzelne Blätter zeichnet.
TreeData buildTreeData(std::span<const Tree> trees, uint32_t seed);

// Name der Baumart, wie buildTreeData sie wählt (z. B. "Eiche")
const char* treeSpeciesName(const Tree& tree);
