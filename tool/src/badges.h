// Symbole der Achievements fuer die Liste, geladen von RetroAchievements.
//
// Laden und Dekodieren laufen in einem Nebenlaeufer. Jedes Bild wird unter
// %LOCALAPPDATA%\\ra-saturn\\badges abgelegt und nur einmal geholt.
#pragma once

#include <string>

namespace badges {

// OpenGL-Textur zum Bildnamen, 0 solange sie noch nicht da ist. Der erste
// Aufruf stoesst das Laden an. Nur aus dem Zeichen-Thread.
unsigned Textur(const std::string& name);

// Beim Programmende aufrufen, solange der OpenGL-Kontext noch besteht.
void Beenden();

}  // namespace badges
