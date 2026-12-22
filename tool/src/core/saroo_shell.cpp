#include "core/saroo_shell.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/i18n.h"
#include "core/protocol.h"
#include "core/setup.h"

namespace core {

const ShellProbe kShellV09[kShellProben] = {
    {0x0000E2ECu, 0xF2420500u},
    {0x0000E2F4u, 0xF2C24500u},
    {0x0000E2FCu, 0x46284604u},
    {0x0000E300u, 0x1000F8C9u},
    {0x0000E304u, 0x8110F3EFu},
};

const ShellProbe kShellEigen[kShellProben] = {
    {0x0000DCB0u, 0x43F0E92Du},
    {0x0000DD1Cu, 0x200003F8u},
    {0x00007740u, 0x20000248u},
    {0x00007524u, 0x20000900u},
    {0x000074F8u, 0x20000220u},
};

namespace {

// do_firm_update der offiziellen v0.9. Solange der Wert 1 ist, fasst ihr
// Disc-Thread weder Karte noch Puffer an. "upmcu" und "upss" setzen ihn zwar
// selbst, aber erst beim Start: Ein gerade laufender Lesevorgang (etwa die
// Hintergrundmusik des Menues) schriebe danach noch in den Empfangspuffer.
constexpr uint32_t kPause = 0x20002740u;
constexpr uint32_t kPauseEigen = 0x200003F8u;    // dieselbe Variable in der RAW-TURN-Firmware
constexpr uint32_t kSpielstand = 0x20000254u;    // ss_index, 0 = SS_SAVE.BIN nicht anfassen
constexpr uint32_t kKategorie  = 0x20000228u;    // category_current
constexpr uint32_t kAbspielen  = 0x200028BCu;    // cdb.play_type, Menuemusik
constexpr uint32_t kAnhalten   = 0x200028D0u;    // cdb.pause_request
constexpr uint32_t kKategorien = 0x610A300Cu;    // Zahl der Kategorien aus saroocfg.txt

constexpr uint8_t kSoh = 0x01, kStx = 0x02, kEot = 0x04, kAck = 0x06, kNak = 0x15;
const char kPrompt[] = "stm32> ";

class Shell {
public:
    // Mit `rahmen` werden Rahmen der RAW-TURN-Firmware aus dem Text gehalten
    // und die Disc-Koepfe darin gesammelt.
    explicit Shell(const ShellLeitung& l, bool rahmen = false) : l_(l), rahmen_(rahmen) {}
    std::vector<std::string> namen_;         // aus der letzten Liste

    // Liest, bis `marke` erscheint.
    bool Bis(const std::string& marke, int ms, std::string* text = nullptr) {
        std::string t;
        for (int rest = ms; rest > 0;) {
            uint8_t p[256];
            const int n = Lesen(p, sizeof(p), 50);
            if (n < 0) return false;
            if (n == 0) { rest -= 50; continue; }
            Text(p, n, &t);
            if (t.find(marke) != std::string::npos) {
                if (text) *text = t;
                return true;
            }
        }
        return false;
    }

    // Eine Zeile eingeben und erst abschicken, wenn sie fehlerfrei
    // zurueckkam: Eine verstuemmelte Zeile wuerde sonst ausgefuehrt.
    bool Befehl(const std::string& zeile) {
        for (int versuch = 0; versuch < 4; ++versuch) {
            for (char c : zeile) {
                if (!Zeichen((uint8_t)c)) return false;
                l_.warten(15);
            }
            std::string echo;
            if (Bis(zeile, 600, &echo)) return Zeichen('\r');
            for (size_t i = 0; i < zeile.size() + 4; ++i) {
                if (!Zeichen(0x08)) return false;
                l_.warten(15);
            }
            Leeren();
        }
        return false;
    }

    bool Bereit() {
        for (int versuch = 0; versuch < 3; ++versuch) {
            if (!Zeichen('\r')) return false;
            l_.warten(30);
            if (!Zeichen('\r')) return false;
            if (Bis(kPrompt, 1500)) { Leeren(); return true; }
        }
        return false;
    }

    bool Lies(uint32_t adresse, uint32_t* wert) {
        char b[32];
        std::snprintf(b, sizeof(b), "rd %x", (unsigned)adresse);
        std::string t;
        if (!Befehl(b) || !Bis(kPrompt, 1500, &t)) return false;
        std::snprintf(b, sizeof(b), "%08x: ", (unsigned)adresse);
        const size_t p = t.find(b);
        if (p == std::string::npos || t.size() < p + 18) return false;
        *wert = (uint32_t)std::strtoul(t.substr(p + 10, 8).c_str(), nullptr, 16);
        return true;
    }

    bool Pausieren(uint32_t adresse = kPause) {
        char b[32];
        std::snprintf(b, sizeof(b), "wd %x 1", (unsigned)adresse);
        uint32_t v = 0;
        if (!Befehl(b) || !Bis(kPrompt, 1500) || !Lies(adresse, &v) || v != 1) return false;
        l_.warten(500);   // laufenden Lesevorgang auslaufen lassen
        return true;
    }

    // Schreiben und zuruecklesen.
    bool Setze(uint32_t adresse, uint32_t wert) {
        char b[40];
        std::snprintf(b, sizeof(b), "wd %x %x", (unsigned)adresse, (unsigned)wert);
        uint32_t v = 0;
        for (int versuch = 0; versuch < 3; ++versuch)
            if (Bereit() && Befehl(b) && Bis(kPrompt, 1500) && Lies(adresse, &v) && v == wert)
                return true;
        return false;
    }

    // Die Menuemusik so anhalten, wie es die Firmware vor dem Laden eines
    // Spiels selbst tut. Sonst spielte sie danach aus dem geladenen Spiel weiter.
    bool MusikAus() {
        char b[32];
        std::snprintf(b, sizeof(b), "wd %x 1", (unsigned)kAnhalten);
        if (!Befehl(b) || !Bis(kPrompt, 1500)) return false;
        for (int i = 0; i < 20; ++i) {
            uint32_t an = 1, spielt = 1;
            if (Lies(kAnhalten, &an) && Lies(kAbspielen, &spielt) && an == 0 && spielt == 0)
                return true;
            l_.warten(50);
        }
        return false;
    }

    // Namen der Spiele einer Kategorie. Danach gilt deren Zaehlung fuer Laden().
    bool Liste(int kategorie, int* anzahl) {
        char b[32];
        std::snprintf(b, sizeof(b), "lscue %x", (unsigned)kategorie);
        std::string t;
        if (!Befehl(b) || !Bis(kPrompt, 30000, &t)) return false;
        const char marke[] = "Total discs: ";
        const size_t p = t.find(marke);
        if (p == std::string::npos) return false;
        *anzahl = std::atoi(t.c_str() + p + sizeof(marke) - 1);
        // Danach je Spiel eine Zeile: " 7:  Ordnername".
        namen_.assign((size_t)std::max(*anzahl, 0), std::string());
        for (size_t z = t.find('\n', p); z != std::string::npos; z = t.find('\n', z + 1)) {
            char* ende = nullptr;
            const long nr = std::strtol(t.c_str() + z + 1, &ende, 10);
            if (!ende || std::strncmp(ende, ":  ", 3) != 0 || nr < 0 || nr >= (long)namen_.size()) continue;
            const char* a = ende + 3;
            namen_[(size_t)nr].assign(a, std::strcspn(a, "\r\n"));
        }
        return true;
    }

    std::string Name(int nummer) const {
        const std::string n = nummer >= 0 && nummer < (int)namen_.size() ? namen_[(size_t)nummer] : std::string();
        return n.empty() ? "#" + std::to_string(nummer + 1) : n;
    }

    // false: keine Antwort. Laesst sich das Spiel nicht lesen, bleibt `spiel` leer.
    bool Laden(int nummer, ShellSpiel* spiel) {
        char b[32];
        std::snprintf(b, sizeof(b), "load %x", (unsigned)nummer);
        std::string t;
        kopf_.clear();
        fertig_.clear();
        if (!Befehl(b) || !Bis(kPrompt, 20000, &t)) return false;
        // Die Firmware nennt die Kennung auch im Text. Ein Disc-Kopf zaehlt nur,
        // wenn er dazu passt: Der des vorigen Spiels kann noch unterwegs sein.
        const size_t c = t.find("Load config");
        const size_t a = c == std::string::npos ? c : t.find("for [", c);
        if (a == std::string::npos || t.size() < a + 21) return true;
        const std::string soll = t.substr(a + 5, 16);
        if (soll == vorige_) { kopf_.clear(); fertig_.clear(); }
        vorige_ = soll;
        for (int rest = 6000; rest > 0;) {
            if (fertig_.size() == kDiscKopfLaenge && fertig_.compare(0x20, 16, soll) == 0) {
                DiscKopf k;
                const uint8_t* roh = (const uint8_t*)fertig_.data();
                if (!DeuteDiscKopf(roh, &k)) return true;
                spiel->kennung = k.kennung;
                spiel->titel = k.titel;
                spiel->md5 = HashAusKopf(roh);
                return true;
            }
            uint8_t p[256];
            const int n = Lesen(p, sizeof(p), 50);
            if (n < 0) return false;
            if (n == 0) rest -= 50;
            else Text(p, n, nullptr);
        }
        return true;
    }

    // XMODEM mit Bytesumme. Bei einem Fehler wird nur aufgehoert, nie CAN oder
    // vorzeitig EOT gesendet: Beides beendet den Empfang regulaer, und die
    // Firmware schriebe die halbe Datei. Ohne Ende wartet sie bis zum
    // Ausschalten, die Datei auf der Karte bleibt unveraendert.
    bool Xmodem(const std::vector<uint8_t>& daten, int von, int bis) {
        if (!Antwort(kNak, 12000)) return false;
        size_t ab = 0;
        uint8_t nummer = 1;
        while (ab < daten.size()) {
            const size_t rest = daten.size() - ab;
            const size_t laenge = rest >= 1024 ? 1024 : 128;
            std::vector<uint8_t> p(laenge + 4, 0);
            p[0] = laenge == 1024 ? kStx : kSoh;
            p[1] = nummer;
            p[2] = (uint8_t)(0xFF - nummer);
            std::memcpy(&p[3], &daten[ab], std::min(rest, laenge));
            uint8_t summe = 0;
            for (size_t i = 0; i < laenge; ++i) summe = (uint8_t)(summe + p[3 + i]);
            p[laenge + 3] = summe;
            bool ok = false;
            for (int versuch = 0; versuch < 8 && !ok; ++versuch) {
                if (!l_.schreiben(p.data(), (int)p.size())) return false;
                const int a = AckOderNak(3000);
                if (a < 0) return false;
                ok = a == kAck;
                // Ging das Kopfbyte verloren, kommt je Datenbyte ein NAK. Erst
                // danach wiederholen. Kommt Text, ist der Empfang zu Ende.
                if (!ok && !NurNak()) return false;
            }
            if (!ok) return false;
            ab += std::min(rest, laenge);
            ++nummer;
            if (l_.fortschritt)
                l_.fortschritt(von + (int)((bis - von) * (double)ab / (double)daten.size()));
        }
        return Zeichen(kEot) && Antwort(kAck, 3000);
    }

    enum class Ausgang { Ok, Unveraendert, Unvollstaendig };

    // Eine Datei mit `befehl` schicken; das Geraet meldet am Ende die Zahl der
    // geschriebenen Bytes. Kommt nach einem Fehlschlag wieder die Befehlszeile,
    // hat das Geraet womoeglich eine halbe Datei geschrieben: noch einmal.
    Ausgang Datei(const char* befehl, const char* pfad, const std::vector<uint8_t>& daten,
               int von, int bis) {
        const size_t voll = daten.size() / 1024 * 1024;
        const size_t gesamt = voll + (daten.size() - voll + 127) / 128 * 128;
        char soll[96];
        std::snprintf(soll, sizeof(soll), "Write %s: %u bytes", pfad, (unsigned)gesamt);
        bool begonnen = false, halb = false;
        for (int versuch = 0; versuch < 4; ++versuch) {
            if (!Bereit()) break;
            halb = halb || begonnen;
            if (versuch == 3 || !Pausieren() || !Befehl(befehl)) break;
            begonnen = true;
            std::string t;
            if (Xmodem(daten, von, bis) && Bis(kPrompt, 40000, &t) &&
                t.find(soll) != std::string::npos)
                return Ausgang::Ok;
        }
        return halb ? Ausgang::Unvollstaendig : Ausgang::Unveraendert;
    }

private:
    bool Zeichen(uint8_t c) { return l_.schreiben(&c, 1); }
    int Lesen(uint8_t* p, int n, int ms) {
        if (l_.abbruch && l_.abbruch()) return -1;
        return l_.lesen(p, n, ms);
    }
    void Leeren() {
        uint8_t p[256];
        for (int i = 0, n; i < 200 && (n = Lesen(p, sizeof(p), 60)) > 0; ++i) Text(p, n, nullptr);
    }
    void Text(const uint8_t* p, int n, std::string* t) {
        if (!rahmen_) {
            if (t) t->append((const char*)p, (size_t)n);
            return;
        }
        for (const Frame& f : parser_.Fuettern(p, (size_t)n)) {
            int ab = 0;
            std::vector<uint8_t> d;
            if (f.type != kTypeGameInfo || !f.LiesGameInfo(&ab, &d)) continue;
            // Nur lueckenlos von vorn: Teile zweier Spiele nie mischen.
            if (ab == 0) kopf_.clear();
            if ((size_t)ab != kopf_.size()) { kopf_.clear(); continue; }
            kopf_.append((const char*)d.data(), d.size());
            if (kopf_.size() == kDiscKopfLaenge) { fertig_ = kopf_; kopf_.clear(); }
        }
        if (t) t->append(parser_.klartext);
        parser_.klartext.clear();
        parser_.crc_proben.clear();
    }
    bool Antwort(uint8_t soll, int ms) {
        for (int rest = ms; rest > 0;) {
            uint8_t c;
            const int n = Lesen(&c, 1, 50);
            if (n < 0) return false;
            if (n == 0) rest -= 50;
            else if (c == soll) return true;
        }
        return false;
    }
    int AckOderNak(int ms) {
        for (int rest = ms; rest > 0;) {
            uint8_t c;
            const int n = Lesen(&c, 1, 50);
            if (n < 0) return -1;
            if (n == 0) rest -= 50;
            else return c == kAck || c == kNak ? c : -1;
        }
        return 0;
    }
    bool NurNak() {
        uint8_t p[256];
        for (int n; (n = Lesen(p, sizeof(p), 60)) != 0;) {
            if (n < 0) return false;
            for (int i = 0; i < n; ++i)
                if (p[i] != kNak) return false;
        }
        return true;
    }

    const ShellLeitung& l_;
    const bool rahmen_;
    FrameParser parser_;
    std::string kopf_, fertig_, vorige_;
};

}  // namespace

bool ShellAufspielen(const ShellLeitung& l, const std::vector<uint8_t>& ssfirm,
                     const std::vector<uint8_t>& mcuapp, std::string* fehler) {
    Shell s(l);
    if (!s.Bereit()) {
        *fehler = T("Die SAROO antwortet nicht auf Befehle. Schalte die Saturn aus und wieder ein und versuche es noch einmal.");
        return false;
    }
    for (const ShellProbe& p : kShellV09) {
        uint32_t v = 0;
        if (!s.Lies(p.adresse, &v) || v != p.wert) {
            *fehler = T("Auf der SAROO läuft nicht die offizielle Firmware v0.9. Spiele die Firmware mit der SD-Karte im PC auf.");
            return false;
        }
    }
    // Erst die Saturn-Seite, dann die STM32: Die zweite traegt den Empfang, mit
    // dem sich beide spaeter erneuern lassen.
    Shell::Ausgang a = s.Datei("upss", "/SAROO/ssfirm.bin", ssfirm, 0, 88);
    if (a == Shell::Ausgang::Ok) a = s.Datei("upmcu", "/SAROO/mcuapp.bin", mcuapp, 88, 100);
    if (a == Shell::Ausgang::Unvollstaendig)
        *fehler = T("Die Firmware auf der SD-Karte ist unvollständig. Schalte die Saturn nicht aus und versuche es noch einmal. Hilft das nicht, spiele die Firmware mit der SD-Karte im PC auf.");
    else if (a == Shell::Ausgang::Unveraendert)
        *fehler = T("Die Übertragung wurde unterbrochen. Schalte die Saturn aus und wieder ein und versuche es noch einmal.");
    return a == Shell::Ausgang::Ok;
}

ShellFirmware ShellErkennen(const ShellLeitung& l) {
    Shell s(l);
    if (!s.Bereit()) return ShellFirmware::Keine;
    const auto passt = [&](const ShellProbe* proben) {
        for (int i = 0; i < kShellProben; ++i) {
            uint32_t v = 0;
            if (!s.Lies(proben[i].adresse, &v) || v != proben[i].wert) return false;
        }
        return true;
    };
    if (passt(kShellEigen)) return ShellFirmware::RawTurn;
    if (passt(kShellV09)) return ShellFirmware::Offiziell;
    return ShellFirmware::Andere;
}

std::string OhnePrompt(std::string zeile) {
    while (zeile.compare(0, sizeof(kPrompt) - 1, kPrompt) == 0) zeile.erase(0, sizeof(kPrompt) - 1);
    return zeile;
}

bool ShellBibliothek(const ShellLeitung& l, std::vector<ShellSpiel>* spiele,
                     std::vector<std::string>* unlesbar,
                     const std::function<bool(int, int)>& stand, std::string* fehler) {
    Shell s(l, true);
    unlesbar->clear();
    *fehler = T("Die Spiele ließen sich nicht lesen. Stelle die Saturn ins SAROO-Menü und versuche es noch einmal.");
    if (!s.Bereit()) return false;
    for (const ShellProbe& p : kShellEigen) {
        uint32_t v = 0;
        if (!s.Lies(p.adresse, &v) || v != p.wert) return false;
    }
    uint32_t kategorien = 0;
    if (!s.Lies(kKategorien, &kategorien)) return false;
    // Die Zahl steht im ersten Byte des Wortes, little-endian also unten.
    kategorien &= 0xFF;
    if (kategorien > 12) return false;
    uint32_t spielstand = 0, kategorie = 0;
    if (!s.Lies(kSpielstand, &spielstand) || !s.Lies(kKategorie, &kategorie)) return false;
    if (kategorie >= (kategorien ? kategorien : 1)) return false;
    if (!s.MusikAus()) return false;
    if (!s.Pausieren(kPauseEigen)) {
        s.Setze(kPauseEigen, 0);
        return false;
    }

    bool ok = s.Setze(kSpielstand, 0);
    const int listen = kategorien ? (int)kategorien : 1;
    std::vector<int> zahl((size_t)listen, 0);
    int gesamt = 0, fertig = 0;
    for (int k = 0; ok && k < listen; ++k) {
        ok = s.Liste(k, &zahl[(size_t)k]) || (s.Bereit() && s.Liste(k, &zahl[(size_t)k]));
        gesamt += zahl[(size_t)k];
    }
    for (int k = 0; ok && k < listen; ++k) {
        int n = 0;
        if (listen > 1) ok = s.Liste(k, &n);
        for (int i = 0; ok && i < zahl[(size_t)k]; ++i) {
            ShellSpiel spiel;
            // Keine Antwort: Zeile neu beginnen und dieses Spiel noch einmal.
            ok = s.Laden(i, &spiel) || (s.Bereit() && s.Laden(i, &spiel));
            if (!ok) break;
            spiel.ordner = s.Name(i);
            if (spiel.kennung.empty() || spiel.md5.empty()) unlesbar->push_back(spiel.ordner);
            else spiele->push_back(spiel);
            if (stand && !stand(++fertig, gesamt)) ok = false;
        }
    }
    // Alles zurueckstellen: Die Saturn zeigt noch dieselbe Liste wie vorher.
    // Freigegeben wird zuletzt und nur, wenn die Spielstaende wieder an sind.
    int n = 0;
    bool frei = s.Bereit();
    if (listen > 1) frei = frei && s.Liste((int)kategorie, &n);
    frei = frei && s.Setze(kSpielstand, spielstand) && s.Setze(kPauseEigen, 0);
    if (!frei)
        *fehler = T("Das Lesen der Spiele wurde unterbrochen. Schalte die Saturn einmal aus und wieder ein und versuche es noch einmal.");
    if (ok && frei && gesamt > 0) fehler->clear();
    return ok && frei && gesamt > 0;
}

void EmpfangsWaechter::Gelesen(const uint8_t* daten, size_t anzahl) {
    for (size_t i = 0; i < anzahl; ++i) {
        if (daten[i] == kNak) {
            if (++naks_ >= 2) haengt_ = true;
        } else if (daten[i] != kAck) {
            naks_ = 0;
            haengt_ = false;
            gehoert_ = true;
        }
    }
}

}  // namespace core
