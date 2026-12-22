// Update per Klick.
//
// Ablauf: Das Release-Archiv wird von GitHub geladen und gegen die dort
// hinterlegte SHA-256 geprueft. Eine Kopie der laufenden Exe tauscht danach
// die Dateien, startet die neue Version und wartet auf deren Bestaetigung.
// Bleibt sie aus, kommt die bisherige Version zurueck.
//
// Name, Repository und Exe-Name des Programms stehen in update_ziel.h.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace direktupdate {

using Bytes = std::vector<unsigned char>;

struct Paket {
    std::string version, url, digest;
    size_t groesse = 0;
};

// Neueste Veroeffentlichung bei GitHub. Wirft bei Netz- oder Formatfehlern.
Paket Neueste();
// Laedt, prueft und uebergibt an den Helfer. Danach muss sich das Programm
// beenden. Wirft, wenn etwas nicht stimmt; dann ist nichts veraendert.
void Vorbereiten(const Paket& paket, int build);

// Vor dem Fensteraufbau aufrufen. -1 bedeutet normalen Programmstart, sonst
// ist der Wert der Rueckgabewert des Programms.
int HelferStart();
// Nach dem ersten Bild des Hauptfensters: die neue Version laeuft.
void StartBestaetigen();
bool StartPruefung();
// true, wenn ein Update gescheitert ist und dies die alte Version ist.
bool Zurueckgerollt();
// Entfernt den Arbeitsordner, sobald der Helfer fertig ist. Je Bild aufrufbar.
void Aufraeumen(bool warten = false);

// --- Einzelteile, auch fuer die Proben -------------------------------------
std::string Sha256(const Bytes& bytes);
Paket ReleasePruefen(const std::string& json);
Bytes ExeAusZip(const Bytes& zip, const std::string& digest);
Bytes Laden(const std::string& url, size_t grenze);

struct Kennung {
    std::string name, version;
    int build = 0;
};
Kennung KennungLesen(const std::filesystem::path& exe);

struct Ablauf {
    std::function<bool()> sichern, installieren, starten, bestaetigt, stoppen, zurueck;
};
enum class Ergebnis { Fertig, Unveraendert, Zurueck, RettungNoetig };

inline Ergebnis Tauschen(const Ablauf& a) {
    auto sicher = [](const std::function<bool()>& f) {
        try { return f(); } catch (...) { return false; }
    };
    if (!sicher(a.sichern)) return Ergebnis::Unveraendert;
    if (!sicher(a.installieren)) return sicher(a.zurueck) ? Ergebnis::Zurueck : Ergebnis::RettungNoetig;
    if (sicher(a.starten) && sicher(a.bestaetigt)) return Ergebnis::Fertig;
    if (!sicher(a.stoppen)) return Ergebnis::RettungNoetig;
    return sicher(a.zurueck) ? Ergebnis::Zurueck : Ergebnis::RettungNoetig;
}

}  // namespace direktupdate
