// Achievement-Einblendung im Bild eines OSSC (Open Source Scan Converter) mit
// passender Firmware, uebertragen ueber einen USB-Blaster am JTAG-Anschluss.
//
// Die Umsetzung liegt in einer eigenen Datei, die nicht zum veroeffentlichten
// Quelltext gehoert. Ohne sie wird ossc_leer.cpp gebaut: die Funktion fehlt
// dann, verfuegbar() liefert false.
#pragma once

#include <string>
#include <vector>

namespace ossc {

enum class Ergebnis {
    Gesendet,       // Einblendung uebertragen
    Bereit,         // Test: OSSC antwortet
    KeinBlaster,    // kein USB-Blaster angesteckt
    FalscherTreiber,// USB-Blaster da, aber nicht mit dem Treiber libusb-win32
    Belegt,         // USB-Blaster von einem anderen Programm benutzt
    KeinOssc,       // keine Antwort ueber JTAG
    KeineFirmware,  // OSSC ohne passende Firmware
    Fehler,         // Uebertragung abgebrochen
    Unbekannt       // noch nicht geprueft
};

// Ist die Funktion in diesem Bau vorhanden?
bool verfuegbar();

// Einblendung in die Warteschlange stellen; die Uebertragung laeuft im
// Hintergrund, mehrere Einblendungen nacheinander. Texte in UTF-8.
void zeigen(const std::string& titel, const std::string& beschreibung, int punkte,
            const std::string& einheit);

// Kurze Rueckmeldung im Statusfenster (Farbverlauf statt Gold): Zustand und
// Detail; stehend = bleibt, bis die naechste Meldung kommt, sonst 5 s.
void status(const std::string& zustand, const std::string& detail, bool stehend = false);

// Verbindung pruefen und eine Probe-Einblendung senden (im Hintergrund).
void testen();

struct Eintrag {
    std::string titel;
    int punkte = 0;
    bool frei = false;
    std::string beschreibung;
};

// Achievement-Liste des laufenden Spiels. OK auf der OSSC-Fernbedienung zeigt
// sie im Bild, hoch/runter waehlt einen Eintrag, OK zeigt seine Einzelheiten,
// BACK schliesst. Leerer Name = kein Spiel (die Fernbedienung wird dann nicht
// abgefragt und der USB-Blaster freigegeben).
void liste(const std::string& spiel, const std::vector<Eintrag>& eintraege);

// Ergebnisse fertiger Auftraege abholen (aus dem Oberflaechen-Thread).
std::vector<Ergebnis> abholen();

// Verbindung halten: an = das OSSC wird alle paar Sekunden gesucht und der
// Zustand laufend nachgefuehrt (Anzeige im Programm); aus = USB-Blaster frei.
void aktiv(bool an);

// Letzter bekannter Zustand der Verbindung (Bereit = OSSC antwortet).
Ergebnis zustand();

// Beim Programmende aufrufen.
void beenden();

}  // namespace ossc
