// Platzhalter: ohne die Umsetzung gibt es keine Einblendung ueber das OSSC.
#include "ossc.h"

namespace ossc {

bool verfuegbar() { return false; }
void zeigen(const std::string&, const std::string&, int, const std::string&) {}
void status(const std::string&, const std::string&, bool) {}
void testen() {}
void liste(const std::string&, const std::vector<Eintrag>&) {}
std::vector<Ergebnis> abholen() { return {}; }
void aktiv(bool) {}
Ergebnis zustand() { return Ergebnis::Unbekannt; }
void beenden() {}

}  // namespace ossc
