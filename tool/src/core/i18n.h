// Sprachen: Deutsch, Englisch, Spanisch, Portugiesisch, Französisch, Italienisch, Polnisch.
//
// Muster wie in mega-raw (i18n.h): Der deutsche Text steht im Quelltext und ist
// zugleich der Schluessel. T() liefert die Uebersetzung aus i18n.cpp (Englisch)
// oder i18n_weitere.inc (alle anderen). Fehlt eine Uebersetzung, erscheint
// Englisch, ohne Tabelleneintrag Deutsch.
//
// Liegt in core/, weil auch Meldungen der Kernschicht (Fehlertexte beim
// Schreiben der saroocfg.txt, Anschlusssuche) im Fenster landen. Es haengt an
// keiner Oberflaechen-Bibliothek.
#pragma once

#include <vector>

namespace i18n {

enum class Sprache { De, En, Es, Pt, Fr, It, Pl };
constexpr int kSprachAnzahl = 7;

void SpracheSetzen(Sprache s);
Sprache AktuelleSprache();
const char* Kennung(Sprache s);           // "de", "en" ..., fuer die Einstellungsdatei
const char* Name(Sprache s);              // Name in der Sprache selbst
Sprache AusKennung(const char* kennung);  // Unbekanntes ergibt Deutsch

// Deutscher Text rein, Text in der aktuellen Sprache raus. Der Zeiger bleibt
// gueltig, solange das Programm laeuft. Aus jedem Thread aufrufbar.
const char* T(const char* de);
const char* TIn(Sprache s, const char* de);

// Fuer den Selbsttest.
std::vector<const char*> AlleSchluessel();
bool Vollstaendig(const char* de);

}  // namespace i18n

// Markiert einen deutschen Text als Uebersetzungsschluessel, der NICHT sofort,
// sondern erst bei der Anzeige mit T() uebersetzt wird -- etwa Zustandshinweise,
// die sonst bei einem Sprachwechsel in der alten Sprache stehen blieben. Tut zur
// Laufzeit nichts.
#define TK(de) (de)

using i18n::T;
