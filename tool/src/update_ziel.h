// Angaben dieses Programms fuer direktupdate.cpp.
#pragma once

#include "buildinfo.h"

namespace direktupdate::ziel {
constexpr const char* kName = "RAW-TURN";        // auch Anfang des Archivnamens
constexpr const char* kRepo = "raw-turn";
constexpr const char* kExe = "raw-turn.exe";    // Name im Archiv
constexpr int kBuild = buildinfo::kBuild;
}
