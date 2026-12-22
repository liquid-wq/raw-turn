// Firmware ueber die Befehlszeile der offiziellen SAROO-Firmware aufspielen.
//
// Die offizielle v0.9 bietet auf der seriellen Leitung eine Befehlszeile
// ("stm32> "). Ihre Befehle "upmcu" und "upss" nehmen eine Datei per XMODEM an
// und schreiben sie als /SAROO/mcuapp.bin und /SAROO/ssfirm.bin auf die Karte.
// Die Karte kann dabei in der SAROO bleiben.
//
// Laeuft schon die RAW-TURN-Firmware, ist Connection::DateiSenden der bessere
// Weg: Dort prueft das Geraet Laenge und Pruefsumme der ganzen Datei.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace core {

// Zugang zur Leitung, getrennt vom Anschluss, damit der Selbsttest ein
// nachgebildetes Geraet einsetzen kann.
struct ShellLeitung {
    std::function<int(uint8_t* puffer, int max_bytes, int timeout_ms)> lesen;   // < 0: Fehler
    std::function<bool(const uint8_t* daten, int anzahl)> schreiben;
    std::function<void(int ms)> warten;
    std::function<bool()> abbruch;
    std::function<void(int prozent)> fortschritt;
};

// Codestelle der offiziellen v0.9, an der sie erkannt wird.
struct ShellProbe { uint32_t adresse; uint32_t wert; };
constexpr int kShellProben = 5;
extern const ShellProbe kShellV09[kShellProben];

// Spielt beide Dateien auf. Wirkt nach dem naechsten Einschalten.
bool ShellAufspielen(const ShellLeitung& l, const std::vector<uint8_t>& ssfirm,
                     const std::vector<uint8_t>& mcuapp, std::string* fehler);

// Ein Spiel auf der Karte, so wie die SAROO es beim Laden meldet.
struct ShellSpiel {
    std::string kennung;   // 16 Byte Produktnummer und Version
    std::string titel;
    std::string md5;       // RA-Pruefsumme aus dem Disc-Kopf
    std::string ordner;    // Name in der Spieleliste der SAROO
};

// Codestellen der RAW-TURN-Firmware, an denen sie erkannt wird.
extern const ShellProbe kShellEigen[kShellProben];

// Liest alle Spiele der Karte ueber die Befehlszeile der RAW-TURN-Firmware:
// "lscue" listet sie, "load" laedt eines, und dabei meldet die Firmware dessen
// Disc-Kopf. Geschrieben wird nichts: Das Anlegen von Spielstaenden ist so
// lange abgeschaltet. Der Disc-Thread ist so lange angehalten,
// weil FatFs in der Firmware nicht threadsicher ist. Die Saturn muss im
// SAROO-Menue stehen. `stand` bekommt (gelesen, gesamt); false hoert auf.
// `unlesbar` bekommt die Namen der Spiele, deren Disc-Kopf nicht kam.
bool ShellBibliothek(const ShellLeitung& l, std::vector<ShellSpiel>* spiele,
                     std::vector<std::string>* unlesbar,
                     const std::function<bool(int, int)>& stand, std::string* fehler);

// Welche Firmware laeuft? Fragt die Befehlszeile nur ab, aendert nichts.
enum class ShellFirmware { Keine, Offiziell, RawTurn, Andere };
ShellFirmware ShellErkennen(const ShellLeitung& l);

// Lebenszeichen: Der USB-Adapter haengt am PC und bleibt auch bei
// ausgeschalteter Saturn verbunden. Ist die Leitung still, geht deshalb eine
// leere Eingabe an die Befehlszeile, die sie mit einer neuen Zeile beantwortet.
class Lebenszeichen {
public:
    explicit Lebenszeichen(unsigned long jetzt) : gehoert_(jetzt), gefragt_(jetzt) {}
    void Gelesen(unsigned long jetzt) { gehoert_ = jetzt; offen_ = 0; }
    bool Fragen(unsigned long jetzt) const { return jetzt - gehoert_ >= 2000 && jetzt - gefragt_ >= 2000; }
    void Gefragt(unsigned long jetzt) { gefragt_ = jetzt; ++offen_; }
    // Zwei Fragen ohne Antwort: Die Saturn ist aus.
    bool Weg(unsigned long jetzt) const { return offen_ >= 2 && jetzt - gefragt_ >= 1000; }
private:
    unsigned long gehoert_, gefragt_;
    int offen_ = 0;
};

// Nimmt die Eingabeaufforderungen am Anfang einer Textzeile weg.
std::string OhnePrompt(std::string zeile);

// Haelt das Senden an, solange auf der Gegenseite ein Empfang haengt. Dort
// beendet jedes Byte 0x04 oder 0x18 den Empfang, und die Firmware schreibt die
// halbe Datei auf die Karte. Zu erkennen ist es daran, dass nur NAK kommen.
class EmpfangsWaechter {
public:
    explicit EmpfangsWaechter(unsigned long jetzt) : start_(jetzt) {}
    void Gelesen(const uint8_t* daten, size_t anzahl);
    void Festhalten() { haengt_ = true; }
    // Nach dem Verbinden wird erst zugehoert: Der Empfang kann von einem
    // frueheren Lauf haengen, NAK kommt dann jede Sekunde.
    bool DarfSenden(unsigned long jetzt) const {
        return !haengt_ && (gehoert_ || (naks_ == 0 && jetzt - start_ >= 2500));
    }

private:
    unsigned long start_;
    int naks_ = 0;
    bool haengt_ = false;
    bool gehoert_ = false;
};

}  // namespace core
