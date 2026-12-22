// Kurze Geheimnisse verschluesselt ablegen (Windows-Datenschutz, DPAPI).
//
// Lesbar nur fuer dasselbe Windows-Benutzerkonto auf demselben Rechner. Eine
// kopierte Einstellungsdatei ist damit anderswo wertlos.
#pragma once

#include <string>

namespace core {

// Ergebnis als Hex-Text, leer bei Fehler oder leerer Eingabe.
std::string GeheimVerschluesseln(const std::string& klar);
std::string GeheimEntschluesseln(const std::string& hex);

}  // namespace core
