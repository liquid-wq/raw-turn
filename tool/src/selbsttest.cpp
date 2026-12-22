// Selbsttest der Kernschicht. Konsolenprogramm, kein Fenster.
//
// Prueft das, was ohne Geraet und ohne RA-Zugang pruefbar ist: Drahtformat,
// Spielerkennung und das Lesen echter Disc-Abbilder.
//
// Wichtigster Punkt: Wird ein Abbild uebergeben, rechnet der Test die
// RA-Pruefsumme zweimal -- einmal aus der Datei, einmal aus denselben 512 Byte,
// nachdem sie als GAME_INFO-Frames ueber die Leitung gegangen sind. Genau so
// meldet die SAROO das laufende Spiel. Beide muessen gleich sein.
//
// Aufruf:  selbsttest.exe [Pfad zu einem Disc-Abbild] ...

#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include "rc_runtime.h"
}
#include "core/bps.h"
#include "core/buchungen.h"
#include "core/firmware.h"
#include "core/game_index.h"
#include "core/geheim.h"
#include "core/i18n.h"
#include "core/mailbox.h"
#include "core/protocol.h"
#include "core/ra.h"
#include "core/saroo_shell.h"
#include "core/serial.h"
#include "core/setup.h"
#include "erzeugt_patches.h"
#include "nachricht.h"

namespace {

int fehler = 0;

void Pruefe(const char* name, bool bedingung, const std::string& detail = {}) {
    if (bedingung) {
        std::printf("  OK   %s\n", name);
    } else {
        std::printf("  FEHL %s%s%s\n", name, detail.empty() ? "" : "  --  ",
                    detail.c_str());
        ++fehler;
    }
}

void TestProtokoll() {
    std::printf("Drahtformat:\n");

    std::vector<core::WatchEntry> rein{
        {0x00200000u, 4, 0x12345678u},
        {0x0607C6CCu, 4, 0x00000001u},
    };
    const std::vector<uint8_t> rahmen = core::BaueWatchReport(rein, 26218, 7);

    core::FrameParser p;
    std::vector<core::Frame> raus = p.Fuettern(rahmen.data(), rahmen.size());
    Pruefe("ein Frame erkannt", raus.size() == 1, std::to_string(raus.size()));
    if (raus.empty()) return;

    uint32_t zaehler = 0;
    std::vector<core::WatchEntry> zurueck;
    Pruefe("WATCH_REPORT lesbar", raus[0].LiesWatchReport(&zaehler, &zurueck));
    Pruefe("Bildzaehler stimmt", zaehler == 26218, std::to_string(zaehler));
    Pruefe("zwei Eintraege", zurueck.size() == 2);
    if (zurueck.size() == 2) {
        Pruefe("Adresse stimmt", zurueck[0].addr == 0x00200000u);
        Pruefe("Wert stimmt", zurueck[0].value == 0x12345678u);
    }
    Pruefe("Sequenz stimmt", raus[0].seq == 7);

    // Stoerbytes davor muessen uebersprungen werden.
    core::FrameParser p2;
    std::vector<uint8_t> schmutz{0x00, 0xFF, 0xA5, 0x13, 0x42};
    schmutz.insert(schmutz.end(), rahmen.begin(), rahmen.end());
    Pruefe("Resync nach Stoerbytes",
           p2.Fuettern(schmutz.data(), schmutz.size()).size() == 1);
    Pruefe("Resync wurde gezaehlt", p2.resyncs > 0);

    // Verbogene Pruefsumme muss verworfen werden.
    core::FrameParser p3;
    std::vector<uint8_t> kaputt = rahmen;
    kaputt.back() ^= 0xFF;
    Pruefe("CRC-Fehler wird verworfen",
           p3.Fuettern(kaputt.data(), kaputt.size()).empty());
    Pruefe("CRC-Fehler wurde gezaehlt", p3.frames_crc_fehler > 0);

    // Goldblitz: Folge wie in MEGA-RAW, endet mit 0, kommt als 2-Byte-Wort an.
    const std::vector<uint16_t> folge = core::GoldblitzFolge();
    Pruefe("Goldblitz hat 24 Stufen", folge.size() == 24, std::to_string(folge.size()));
    Pruefe("Goldblitz endet mit 0", !folge.empty() && folge.back() == 0);
    bool alle_an = true;
    for (size_t i = 0; i + 1 < folge.size(); ++i)
        if ((folge[i] & 0xF000) != 0xA000) alle_an = false;
    Pruefe("Goldblitz-Stufen tragen die Kennung A", alle_an);
    const std::vector<uint8_t> blitz = core::BaueTvBlitz(0xA0AE, 5);
    core::FrameParser p4;
    const std::vector<core::Frame> bf = p4.Fuettern(blitz.data(), blitz.size());
    Pruefe("Goldblitz-Frame kommt an", bf.size() == 1 && bf[0].type == core::kTypeTvBlitz &&
           bf[0].payload.size() == 2 && bf[0].payload[0] == 0xA0 && bf[0].payload[1] == 0xAE);

    // Dateitransfer: Ein Transfer wird so nachgestellt, wie der Lese-Thread ihn
    // sendet, und am anderen Ende wieder zusammengesetzt. Geprueft wird, was
    // die Firmware prueft: Folgenummern ohne Luecke, Gesamtlaenge, Bytesumme.
    std::printf("Datei auf die Karte uebertragen:\n");
    {
        // Etwas mehr als zwei Bloecke, damit ein kuerzerer Rest entsteht.
        std::vector<uint8_t> inhalt;
        for (int i = 0; i < 8600; ++i) inhalt.push_back((uint8_t)(i * 7 + (i >> 5)));
        const std::string pfad = "/SAROO/ssfirm.bin";

        uint32_t summe = 0;
        for (uint8_t b : inhalt) summe += b;

        std::vector<std::vector<uint8_t>> raus;
        uint8_t seq = 0;
        raus.push_back(core::BaueFileBegin(pfad, (uint32_t)inhalt.size(), seq++));
        size_t ab = 0;
        while (ab < inhalt.size()) {
            int n = (int)(inhalt.size() - ab);
            if (n > core::kFileRahmenNutz) n = core::kFileRahmenNutz;
            raus.push_back(core::BaueFileData(&inhalt[ab], n, seq++));
            ab += (size_t)n;
        }
        raus.push_back(core::BaueFileEnd((uint32_t)inhalt.size(), summe, seq++));

        core::FrameParser pf;
        std::vector<uint8_t> empfangen;
        std::string pfad_an;
        uint32_t soll = 0, end_len = 0, end_summe = 0;
        bool folge_ok = true;
        int erwartet = 0;
        int begin = 0, ende = 0, daten = 0;

        for (const std::vector<uint8_t>& r : raus) {
            for (const core::Frame& f : pf.Fuettern(r.data(), r.size())) {
                if (f.seq != (uint8_t)erwartet) folge_ok = false;
                ++erwartet;
                if (f.type == core::kTypeFileBegin) {
                    ++begin;
                    soll = ((uint32_t)f.payload[0] << 24) | ((uint32_t)f.payload[1] << 16) |
                           ((uint32_t)f.payload[2] << 8) | f.payload[3];
                    pfad_an.assign(f.payload.begin() + 4, f.payload.end());
                } else if (f.type == core::kTypeFileData) {
                    ++daten;
                    empfangen.insert(empfangen.end(), f.payload.begin(), f.payload.end());
                } else if (f.type == core::kTypeFileEnd) {
                    ++ende;
                    end_len = ((uint32_t)f.payload[0] << 24) | ((uint32_t)f.payload[1] << 16) |
                              ((uint32_t)f.payload[2] << 8) | f.payload[3];
                    end_summe = ((uint32_t)f.payload[4] << 24) | ((uint32_t)f.payload[5] << 16) |
                                ((uint32_t)f.payload[6] << 8) | f.payload[7];
                }
            }
        }

        uint32_t summe_an = 0;
        for (uint8_t b : empfangen) summe_an += b;

        Pruefe("genau ein BEGIN", begin == 1);
        Pruefe("genau ein END", ende == 1);
        Pruefe("Folgenummern ohne Luecke", folge_ok);
        Pruefe("Zielpfad kommt unveraendert an", pfad_an == pfad, pfad_an);
        Pruefe("angekuendigte Laenge stimmt", soll == inhalt.size());
        Pruefe("Inhalt kommt vollstaendig an", empfangen == inhalt,
               std::to_string(empfangen.size()) + " von " + std::to_string(inhalt.size()));
        Pruefe("Laenge im Abschluss stimmt", end_len == inhalt.size());
        Pruefe("Bytesumme stimmt", end_summe == summe && summe_an == summe);
        // Kein Rahmen darf mehr Nutzdaten tragen, als der Geraetepuffer je
        // Rahmen annimmt.
        bool klein_genug = true;
        for (const std::vector<uint8_t>& r : raus)
            if ((int)r.size() > core::kFileRahmenNutz + 7) klein_genug = false;
        Pruefe("kein Rahmen ist zu gross", klein_genug);
        // Ein zu langer Pfad wird gekappt, statt im Geraet ins Leere zu laufen.
        const std::vector<uint8_t> lang =
            core::BaueFileBegin(std::string(200, 'x'), 1, 0);
        Pruefe("langer Pfad wird gekappt", lang.size() <= (size_t)(4 + 63 + 7),
               std::to_string(lang.size()));
    }
}

// Den Weg nachstellen, den die Firmware geht: 512 Byte Disc-Kopf in vier
// GAME_INFO-Frames, durch den Empfaenger, wieder zusammengesetzt.
bool DurchDieLeitung(const unsigned char* kopf, core::DiscKopf* dk,
                     std::string* md5) {
    core::FrameParser parser;
    core::DiscKopfSammler sammler;
    for (const std::vector<uint8_t>& rahmen : core::BaueGameInfo(kopf, 3)) {
        for (const core::Frame& f : parser.Fuettern(rahmen.data(), rahmen.size())) {
            if (f.type != core::kTypeGameInfo) continue;
            int off = 0;
            std::vector<uint8_t> d;
            if (f.LiesGameInfo(&off, &d)) sammler.Fuettern(off, d);
        }
    }
    if (!sammler.Vollstaendig()) return false;
    if (!core::DeuteDiscKopf(sammler.Bytes(), dk)) return false;
    if (md5) *md5 = core::HashAusKopf(sammler.Bytes());
    return true;
}

void TestSpielerkennung() {
    std::printf("Spielerkennung ueber GAME_INFO:\n");

    Pruefe("vier Frames fuer 512 Byte", core::BaueGameInfo((const unsigned char*)
           "                                                                ", 0)
           .size() == 4);

    unsigned char kopf[512];
    std::memset(kopf, ' ', sizeof(kopf));
    std::memcpy(kopf + 0x00, "SEGA SEGASATURN ", 16);
    std::memcpy(kopf + 0x20, "GS-9079   V0.001", 16);
    std::memcpy(kopf + 0x40, "E", 1);
    std::memcpy(kopf + 0x60, "TESTSPIEL", 9);

    core::DiscKopf dk;
    std::string md5;
    Pruefe("Kopf kommt durch die Leitung", DurchDieLeitung(kopf, &dk, &md5));
    Pruefe("Kennung stimmt", dk.kennung == "GS-9079   V0.001", "'" + dk.kennung + "'");
    Pruefe("Titel stimmt", dk.titel == "TESTSPIEL", "'" + dk.titel + "'");
    Pruefe("Gebiet stimmt", dk.gebiete == "Europa", "'" + dk.gebiete + "'");
    Pruefe("Pruefsumme ist 32 Zeichen", md5.size() == 32, md5);

    // Ohne Pruefstein darf NICHTS behauptet werden.
    std::memcpy(kopf, "XXXX", 4);
    Pruefe("falscher Pruefstein wird abgelehnt", !DurchDieLeitung(kopf, &dk, &md5));

    // Ein fehlender Teil macht die Pruefsumme falsch -- also gar nichts melden.
    std::memcpy(kopf, "SEGA SEGASATURN ", 16);
    core::DiscKopfSammler halb;
    const std::vector<std::vector<uint8_t>> rahmen = core::BaueGameInfo(kopf, 0);
    core::FrameParser p;
    for (size_t i = 0; i + 1 < rahmen.size(); ++i)
        for (const core::Frame& f : p.Fuettern(rahmen[i].data(), rahmen[i].size())) {
            int off = 0; std::vector<uint8_t> d;
            if (f.LiesGameInfo(&off, &d)) halb.Fuettern(off, d);
        }
    Pruefe("unvollstaendiger Kopf gilt nicht", !halb.Vollstaendig());

    std::string f;
    Pruefe("Ueberlauf der Watch-Liste wird abgefangen",
           core::WatchZeilen(std::vector<uint32_t>(400, 0x00200000u),
                             core::kMailboxBasis, &f).empty());
    Pruefe("Ueberlauf wird begruendet", !f.empty());
    // 157 Adressen (Croc): eine Zeile je Eintrag plus Zaehler.
    const std::vector<std::string> croc =
        core::WatchZeilen(std::vector<uint32_t>(157, 0x06001000u), core::kMailboxBasis, &f);
    Pruefe("157 Adressen passen, eine Zeile je Eintrag", croc.size() == 158);
}
// Der Abschnittsname entscheidet, ob ein nachgetragener Hook ueberhaupt
// gelesen wird: Die Firmware nimmt nur den ERSTEN passenden Abschnitt.
void TestKennungsvergleich() {
    std::printf("Abschnittsnamen wie die Firmware vergleichen:\n");
    Pruefe("gleiche Kennung, andere Leerzeichen",
           core::KennungGleich("T-11304H  V3.08 ", "T-11304H   V3.08"));
    Pruefe("getrimmt gegen roh",
           core::KennungGleich("T-11304H  V3.08", "T-11304H  V3.08  "));
    Pruefe("andere Version zaehlt nicht als gleich",
           !core::KennungGleich("T-11304H  V3.08", "T-11304H  V1.000"));
    Pruefe("andere Nummer zaehlt nicht als gleich",
           !core::KennungGleich("T-11304H  V3.08", "T-10001G  V3.08"));
    Pruefe("Kennung aus dem Disc-Kopf passt auf den Abschnitt",
           core::KennungGleich("GS-9079   V0.001", "GS-9079 V0.001"));
}
// Der Hook-Satz geht jetzt ueber die Leitung, weil die SD-Karte beim Spielen
// in der SAROO steckt. Hier wird geprueft, dass er dabei unveraendert und
// vollstaendig ankommt -- Rahmen bauen, durch den Empfaenger schicken, wieder
// zusammensetzen, mit dem Original vergleichen.
void TestHookUebertragung() {
    std::printf("Hook-Satz zum Geraet uebertragen:\n");

    std::string inhalt;
    for (int i = 0; i < 200; ++i) {
        char z[32];
        std::snprintf(z, sizeof(z), "M_%08x=%08x\n", 0x023f0010u + i * 4, i * 7 + 1);
        inhalt += z;
    }
    const std::string kennung = "T-10001G  V1.000";

    const std::vector<std::vector<uint8_t>> rahmen =
        core::BaueHookUebertragung(kennung, inhalt);
    Pruefe("Uebertragung wird erzeugt", !rahmen.empty());
    if (rahmen.empty()) return;

    // Durch den Empfaenger schicken, alle Rahmen hintereinander wie am Draht.
    core::FrameParser p;
    std::vector<uint8_t> draht;
    for (const std::vector<uint8_t>& r : rahmen) draht.insert(draht.end(), r.begin(), r.end());

    std::string name;
    int soll = -1;
    std::vector<char> puffer(core::kHookMaxBytes, 0);
    int belegt = 0;
    int begin = 0, data = 0, ende = 0;

    for (const core::Frame& f : p.Fuettern(draht.data(), draht.size())) {
        if (f.type == core::kTypeHookBegin) {
            ++begin;
            name.assign((const char*)f.payload.data(), 16);
            soll = ((int)f.payload[16] << 8) | f.payload[17];
        } else if (f.type == core::kTypeHookData) {
            ++data;
            const int off = ((int)f.payload[0] << 8) | f.payload[1];
            for (size_t i = 2; i < f.payload.size(); ++i)
                puffer[(size_t)off + i - 2] = (char)f.payload[i];
            const int bis = off + (int)f.payload.size() - 2;
            if (bis > belegt) belegt = bis;
        } else if (f.type == core::kTypeHookEnd) {
            ++ende;
            uint32_t summe = 0;
            for (int i = 0; i < belegt; ++i) summe += (unsigned char)puffer[(size_t)i];
            const int laenge = ((int)f.payload[0] << 8) | f.payload[1];
            const uint32_t erwartet = ((uint32_t)f.payload[2] << 24) |
                                      ((uint32_t)f.payload[3] << 16) |
                                      ((uint32_t)f.payload[4] << 8) | f.payload[5];
            Pruefe("Laenge stimmt ueberein", laenge == belegt && laenge == soll);
            Pruefe("Bytesumme stimmt ueberein", summe == erwartet);
        }
    }

    Pruefe("genau ein BEGIN", begin == 1, std::to_string(begin));
    Pruefe("genau ein END", ende == 1, std::to_string(ende));
    Pruefe("mehrere DATA-Teile", data > 1, std::to_string(data));
    Pruefe("Kennung kommt unveraendert an", name == kennung, "'" + name + "'");
    Pruefe("Inhalt kommt unveraendert an",
           belegt == (int)inhalt.size() &&
           std::memcmp(puffer.data(), inhalt.data(), inhalt.size()) == 0);

    // Zu grosse Saetze muessen abgelehnt werden, statt am Geraet aufzulaufen.
    Pruefe("zu grosser Satz wird abgelehnt",
           core::BaueHookUebertragung(kennung,
               std::string(core::kHookMaxBytes + 1, 'x')).empty());

    // Titelzeile der Hook-Datei: erste Zeile, gekuerzt, UTF-8 heil.
    core::SetupErgebnis e;
    e.zeilen = {"M_023F0000=5241"};
    e.name = "Powerslave\r\n";
    Pruefe("Titelzeile vor den M_-Zeilen",
           core::HookDateiInhalt(e) == "; Powerslave\nM_023F0000=5241\n",
           core::HookDateiInhalt(e));
    e.name = std::string(59, 'a') + "\xC3\xA4" + "b";   // ä liegt auf Byte 60/61
    const std::string lang = core::HookDateiInhalt(e);
    Pruefe("langer Titel ohne halbes UTF-8-Zeichen",
           lang.substr(0, lang.find('\n')) == "; " + std::string(59, 'a'), lang);
    e.name.clear();
    Pruefe("ohne Titel keine Kommentarzeile",
           core::HookDateiInhalt(e) == "M_023F0000=5241\n");
}

void TestAbbild(const std::string& pfad) {
    std::printf("Disc-Abbild: %s\n", pfad.c_str());
    core::DiscKopf kopf;
    std::string f, roh;
    if (!core::LiesDiscKopf(pfad, &kopf, &f, &roh)) {
        std::printf("  FEHL Kopf nicht lesbar  --  %s\n", f.c_str());
        ++fehler;
        return;
    }
    std::printf("    Kennung : [%s]\n", kopf.kennung.c_str());
    std::printf("    Titel   : %s\n", kopf.titel.c_str());
    std::printf("    Gebiet  : %s\n", kopf.gebiete.c_str());
    std::printf("    Datum   : %s\n", kopf.datum.c_str());
    const std::string md5 = core::SaturnHash(pfad);
    std::printf("    MD5     : %s\n", md5.c_str());
    Pruefe("Kennung ist 16 Byte lang", kopf.kennung.size() == 16);
    Pruefe("Titel ist nicht leer", !kopf.titel.empty());
    Pruefe("Pruefsumme ist 32 Zeichen", md5.size() == 32, md5);

    // Der entscheidende Vergleich. Links: was rcheevos aus der DATEI rechnet.
    // Rechts: was entsteht, wenn dieselben 512 Byte den Weg der Firmware
    // nehmen, also als GAME_INFO-Frames ueber die Leitung. Sind beide gleich,
    // braucht der Betrieb keine Datei und keine Einrichtung.
    core::DiscKopf dk;
    std::string md5_konsole;
    Pruefe("Kopf kommt durch die Leitung",
           DurchDieLeitung((const unsigned char*)roh.data(), &dk, &md5_konsole));
    Pruefe("Kennung stimmt mit der Datei ueberein", dk.kennung == kopf.kennung,
           "'" + dk.kennung + "' gegen '" + kopf.kennung + "'");
    Pruefe("Titel stimmt mit der Datei ueberein", dk.titel == kopf.titel,
           "'" + dk.titel + "' gegen '" + kopf.titel + "'");
    Pruefe("Pruefsumme von der SAROO ist die der Datei", md5_konsole == md5,
           md5_konsole + " gegen " + md5);

    // Einrichtung ohne RA-Zugang: Sie ist nur noch fuer Achievements da. Ohne
    // Set gibt es keine Watch-Adressen und damit auch nichts zu installieren --
    // die Erkennung laeuft trotzdem, weil sie daran nicht haengt.
    core::RaClient ohne_zugang;
    const core::SetupErgebnis e = core::VerarbeiteAbbild(pfad, ohne_zugang, false);
    std::printf("    M_-Zeilen: %d\n", e.paare);
    Pruefe("Hook ist installierbar", e.installierbar, e.status + " " + e.hinweis);
}

// BPS: ein kleiner Patch von Hand, dazu die eingebetteten Firmware-Patches.
void TestBps() {
    std::printf("BPS-Patches:\n");
    const std::vector<uint8_t> quelle = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
    const std::vector<uint8_t> soll = {'A', 'B', 'C', 'D', 'x', 'y', 'G', 'H'};
    std::vector<uint8_t> p = {'B', 'P', 'S', '1', 0x88, 0x88, 0x80,
                              0x8C,              // 4 Byte aus dem Original
                              0x85, 'x', 'y',    // 2 neue Byte
                              0x84};             // 2 Byte aus dem Original
    auto le32 = [&p](uint32_t v) { for (int i = 0; i < 4; ++i) p.push_back((uint8_t)(v >> (8 * i))); };
    le32(core::Crc32(quelle.data(), quelle.size()));
    le32(core::Crc32(soll.data(), soll.size()));
    le32(core::Crc32(p.data(), p.size()));
    std::vector<uint8_t> ziel;
    std::string f;
    Pruefe("Handpatch angewendet", core::BpsAnwenden(p.data(), p.size(), quelle, &ziel, &f), f);
    Pruefe("Handpatch ergibt das Ziel", ziel == soll);
    std::vector<uint8_t> falsch = quelle;
    falsch[0] = 'Z';
    Pruefe("falsches Original abgelehnt", !core::BpsAnwenden(p.data(), p.size(), falsch, &ziel, &f));

    const struct { const char* name; const unsigned char* d; size_t n; } eingebettet[] = {
        {"mcuapp.bps", patches::kMcuapp, sizeof(patches::kMcuapp)},
        {"ssfirm.bps", patches::kSsfirm, sizeof(patches::kSsfirm)},
    };
    for (const auto& e : eingebettet) {
        uint32_t a = 0, b = 0;
        const bool kopf = core::BpsPruefsummen(e.d, e.n, &a, &b);
        const bool ganz = kopf && core::Crc32(e.d, e.n - 4) ==
            ((uint32_t)e.d[e.n - 4] | ((uint32_t)e.d[e.n - 3] << 8) |
             ((uint32_t)e.d[e.n - 2] << 16) | ((uint32_t)e.d[e.n - 1] << 24));
        Pruefe((std::string(e.name) + " eingebettet und unversehrt").c_str(), ganz);
    }
}

// Mit "--v09 <Ordner>": die eingebetteten Patches auf die offizielle v0.9
// anwenden, die dort im Aufbau des Pakets liegt (SAROO\...).
void TestFirmware(const std::string& ordner) {
    std::vector<std::string> quellen;
    std::printf("Firmware-Patches auf v0.9:\n");
    const struct { const char* datei; const unsigned char* d; size_t n; } teile[] = {
        {"\\SAROO\\mcuapp.bin", patches::kMcuapp, sizeof(patches::kMcuapp)},
        {"\\SAROO\\ssfirm.bin", patches::kSsfirm, sizeof(patches::kSsfirm)},
    };
    for (const auto& t : teile) {
        std::vector<uint8_t> quelle;
        FILE* fp = std::fopen((ordner + t.datei).c_str(), "rb");
        if (fp) {
            int c;
            while ((c = std::fgetc(fp)) != EOF) quelle.push_back((uint8_t)c);
            std::fclose(fp);
        }
        if (std::strstr(t.datei, "mcuapp")) {
            bool ok = true;
            for (const core::ShellProbe& p : core::kShellV09) {
                uint32_t v = 0;
                if (p.adresse + 4 <= quelle.size()) std::memcpy(&v, &quelle[p.adresse], 4);
                ok = ok && v == p.wert;
            }
            Pruefe("Erkennungsstellen passen zur offiziellen v0.9", ok);
        }
        quellen.emplace_back(quelle.begin(), quelle.end());
        std::vector<uint8_t> ziel;
        std::string f;
        Pruefe((std::string(t.datei) + " gepatcht").c_str(),
               core::BpsAnwenden(t.d, t.n, quelle, &ziel, &f), f);
        if (std::strstr(t.datei, "mcuapp"))
            Pruefe("Baudatum der mcuapp stimmt mit kFwBau",
                   std::string(ziel.begin(), ziel.end()).find(std::string("ra: mcuapp ") + core::kFwBau) !=
                       std::string::npos);
    }
    std::string dateien[core::kFwTeile], f;
    std::vector<std::string> log;
    Pruefe("Dateien fuer USB erzeugt", core::FirmwareErzeugen(dateien, &log, &f), f);
    for (const std::string& d : dateien) std::printf("    %s\n", d.c_str());
    // Rueckweg: genau die Dateien des offiziellen Pakets, im eigenen Ordner.
    std::string original[core::kFwTeile];
    Pruefe("Original fuer USB erzeugt", core::FirmwareErzeugen(original, &log, &f, true), f);
    auto Inhalt = [](const std::string& pfad) {
        std::ifstream d(pfad, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(d), std::istreambuf_iterator<char>());
    };
    int gleich = 0;
    for (int i = 0; i < core::kFwTeile; ++i) {
        const std::string o = Inhalt(original[i]);
        for (const std::string& q : quellen) gleich += !o.empty() && o == q;
        gleich -= o == Inhalt(dateien[i]);
    }
    Pruefe("Original ist die offizielle v0.9, unveraendert", gleich == core::kFwTeile);
}

// Mit "--karte <Ordner>": den ganzen Ablauf an einer Karte oder ihrer Kopie.
// Patchen, Stand pruefen, zurueckstellen, Stand pruefen. Laedt bei Bedarf
// das offizielle Paket.
void TestKarte(const std::string& wurzel) {
    std::printf("Firmware auf der Karte %s:\n", wurzel.c_str());
    std::vector<std::string> log;
    std::string f;
    Pruefe("gepatcht", core::FirmwarePatchen(wurzel, &log, &f), f);
    for (const std::string& z : log) std::printf("    %s\n", z.c_str());
    core::FwStand st = core::FirmwarePruefen(wurzel);
    for (const core::FwTeilStand& t : st.teile)
        Pruefe((std::string(t.name) + " ist gepatcht").c_str(), t.lage == core::FwLage::RawTurn);
    for (const char* n : {"mcuapp.bin", "ssfirm.bin"}) {
        FILE* fp = std::fopen((wurzel + "\\SAROO\\" + n).c_str(), "ab");
        if (!fp) continue;
        std::fseek(fp, 0, SEEK_END);
        while (std::ftell(fp) % 128) std::fputc(0, fp);
        std::fclose(fp);
    }
    st = core::FirmwarePruefen(wurzel);
    for (const core::FwTeilStand& t : st.teile)
        Pruefe((std::string(t.name) + " aufgefuellt gilt als gepatcht").c_str(), t.lage == core::FwLage::RawTurn);
    log.clear();
    Pruefe("zurueckgestellt", core::FirmwareZurueck(wurzel, &log, &f), f);
    for (const std::string& z : log) std::printf("    %s\n", z.c_str());
    st = core::FirmwarePruefen(wurzel);
    for (const core::FwTeilStand& t : st.teile)
        Pruefe((std::string(t.name) + " ist wieder Original").c_str(),
               t.lage == core::FwLage::Original);
}

void TestShellEcho() {
    std::printf("\nAntwort der SAROO ohne RAW-TURN-Firmware:\n");
    // Echo eines gesendeten Rahmens, wie es die Shell der SAROO zurueckgibt.
    const uint8_t echo[] = {0xA5,0x5A,0x7B,0x31,0x61,0x7D,0x7B,0x30,0x30,0x7D,0x7B,0x30,0x37,0x7D,
                            0x20,0x26,0x2C,0x22,0x7B,0x31,0x34,0x7D,0x7B,0x30,0x35,0x7D,0x7B,0x31,0x35,0x7D,0x2D};
    std::string rest;
    // Zurueckgeschriebener eigener Rahmen: kein Uebertragungsfehler.
    {
        std::vector<uint8_t> strom(echo, echo + sizeof(echo));
        const std::string prompt = "\r\r\nstm32> ";
        while (strom.size() < 200) strom.insert(strom.end(), prompt.begin(), prompt.end());
        core::FrameParser p;
        p.Fuettern(strom.data(), strom.size());
        Pruefe("Echo zaehlt nicht als CRC-Fehler",
               p.frames_crc_fehler == 0 && !p.crc_proben.empty());
    }
    Pruefe("Echo am Stueck erkannt", core::ShellEcho(&rest, echo, sizeof(echo)));
    rest.clear();
    int treffer = 0;
    for (uint8_t b : echo) treffer += core::ShellEcho(&rest, &b, 1) ? 1 : 0;
    Pruefe("Echo in Einzelbytes genau einmal", treffer == 1);
    rest.clear();
    const std::vector<uint8_t> roh = core::BaueUhrJetzt();
    Pruefe("unveraenderter Rahmen ist kein Shell-Echo", !core::ShellEcho(&rest, roh.data(), roh.size()));
}

void TestPortwahl() {
    std::printf("\nAnschluss waehlen:\n");
    using core::Sicherheit;
    const auto P = [](const char* n, const char* a) { core::PortInfo p; p.geraet = n; p.adapter = a; return p; };
    const std::vector<core::PortInfo> beide{P("COM11", "CH340"), P("COM8", "")};
    const core::PortInfo* e = core::EinzigerAdapter(beide);
    Pruefe("CH340 neben ESP-Board: der CH340", e && e->geraet == "COM11");
    Pruefe("zwei Adapter: nicht eindeutig", !core::EinzigerAdapter({P("COM3", "CH340"), P("COM4", "CP210x")}));
    Pruefe("kein bekannter Adapter", !core::EinzigerAdapter({P("COM8", "")}));
    Pruefe("SAROO still, ESP-Board redet: trotzdem die SAROO",
           core::WaehlePort(beide, {Sicherheit::Nichts, Sicherheit::Bytes}) == 0);
    Pruefe("SAROO am unbekannten Adapter gehoert: dieser",
           core::WaehlePort(beide, {Sicherheit::Bytes, Sicherheit::Text}) == 1);
    Pruefe("Frames schlagen Text", core::WaehlePort(beide, {Sicherheit::Text, Sicherheit::Frames}) == 1);
    Pruefe("leere Liste", core::WaehlePort({}, {}) == -1);
}

// Meldungen an RetroAchievements mit nachgestelltem Netz. Eine "Sekunde"
// dauert hier 4 ms.
void TestBuchungen() {
    std::printf("\nFreischaltungen melden:\n");
    using core::BuchungErgebnis;
    const std::string datei = "selbsttest_buchungen.txt";
    const auto Warte = [](const std::function<bool()>& f) {
        for (int i = 0; i < 1000 && !f(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return f();
    };
    const auto Da = [&] { FILE* f = std::fopen(datei.c_str(), "rb"); if (f) std::fclose(f); return f != nullptr; };
    const auto Neu = [](uint32_t id) {
        core::Buchung b;
        b.benutzer = "test";
        b.achievement_id = id;
        b.hash = "abc";
        b.titel = "Titel mit\tTabulator";
        return b;
    };
    std::remove(datei.c_str());
    std::atomic<int> gesendet{0}, gebucht{0}, verworfen{0}, wiederholt{0}, pulse{0}, alter{-1};
    std::atomic<int> netz{0};     // 0 weg, 1 da, 2 lehnt ab
    const auto Senden = [&](const core::Buchung&, uint32_t her, std::string* f) {
        ++gesendet;
        alter = (int)her;
        if (netz == 0) { *f = "kein Netz"; return BuchungErgebnis::NichtErreicht; }
        return netz == 1 ? BuchungErgebnis::Angenommen : BuchungErgebnis::Abgelehnt;
    };
    const auto Bericht = [&](const core::Buchung&, int z, int, const std::string&) {
        if (z == 0) ++gebucht; else if (z == 2) ++verworfen; else ++wiederholt;
    };
    {
        core::Buchungen b(datei, Senden, Bericht, [&] { ++pulse; }, 4);
        b.Hinzu(Neu(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        Pruefe("ohne Anmeldung wird nichts gesendet", gesendet == 0);
        b.Benutzer("test");
        Pruefe("Netz weg: wird wiederholt", Warte([&] { return gesendet >= 3; }));
        Pruefe("Netz weg: Eintrag bleibt, auch auf der Platte", b.Anzahl() == 1 && Da());
        b.Hinzu(Neu(1));
        Pruefe("derselbe Eintrag nicht doppelt", b.Anzahl() == 1);
        Pruefe("offen bekannt", b.Offen("test", 1, false) && !b.Offen("test", 1, true) && !b.Offen("wer", 1, false));
        netz = 1;
        Pruefe("Netz wieder da: Freischaltung kommt an", Warte([&] { return gebucht == 1; }));
        Pruefe("Liste leer, Datei weg", b.Anzahl() == 0 && !Da());
        netz = 0;
        core::Buchung alt = Neu(2);
        alt.zeit = (long long)std::time(nullptr) - 100;
        b.Hinzu(alt);
        Warte([&] { return wiederholt >= 4; });
    }
    Pruefe("Programm beendet: Eintrag liegt auf der Platte", Da());
    {
        core::Buchungen b(datei, Senden, Bericht, [&] { ++pulse; }, 4);
        Pruefe("nach dem Neustart wieder da", b.Offen("test", 2, false));
        netz = 1;
        b.Benutzer("jemand anders");
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        Pruefe("fremdes Konto meldet ihn nicht", b.Anzahl() == 1 && gebucht == 1);
        b.Benutzer("test");
        Pruefe("nach dem Neustart gemeldet", Warte([&] { return gebucht == 2; }));
        Pruefe("mit dem richtigen Alter", alter >= 100 && alter < 130, std::to_string(alter.load()));
        netz = 2;
        const int vorher = gesendet;
        b.Hinzu(Neu(3));
        Pruefe("abgelehnt: nach drei Antworten Schluss", Warte([&] { return verworfen == 1; }) && gesendet - vorher == 3);
        pulse = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        Pruefe("Sitzung nur mit Spiel wachgehalten", pulse == 0);
        b.PulsAn(true);
        Pruefe("Sitzung wird wachgehalten", Warte([&] { return pulse >= 1; }));
    }
    std::remove(datei.c_str());
}

void TestAutomatik() {
    std::printf("\nAutomatisch verbinden und anmelden:\n");
    const auto P = [](const char* n, const char* a, uint16_t v, uint16_t p) {
        core::PortInfo i; i.geraet = n; i.adapter = a; i.vid = v; i.pid = p; return i; };
    const core::PortInfo ch = P("COM11", "CH340", 0x1A86, 0x7523);
    const core::PortInfo esp = P("COM8", "", 0x1A86, 0x55D3);
    const core::PortInfo cp = P("COM4", "CP210x", 0x10C4, 0xEA60);
    Pruefe("Merkmal aus Name und USB-Kennung", core::PortMerkmal(ch) == "COM11 1A86:7523");
    Pruefe("einziger Adapter neben ESP-Board", core::AutoPort({ch, esp}, "") == "COM11");
    Pruefe("nur ESP-Board: nichts von selbst oeffnen", core::AutoPort({esp}, "").empty());
    Pruefe("zwei Adapter: nicht raten", core::AutoPort({ch, cp}, "").empty());
    Pruefe("zwei Adapter, SAROO bekannt", core::AutoPort({cp, ch}, "COM11 1A86:7523") == "COM11");
    Pruefe("gleiche COM-Nummer, anderes Geraet", core::AutoPort(
        {P("COM11", "", 0x1A86, 0x55D3), cp, P("COM5", "CH340", 0x1A86, 0x7523)}, "COM11 1A86:7523").empty());
    Pruefe("kein Anschluss", core::AutoPort({}, "COM11 1A86:7523").empty());

    const std::string geheim = "Zugang-Probe-123";
    const std::string zu = core::GeheimVerschluesseln(geheim);
    Pruefe("Zugangsschluessel verschluesselt", !zu.empty() && zu.find(geheim) == std::string::npos);
    Pruefe("und wieder lesbar", core::GeheimEntschluesseln(zu) == geheim);
    std::string kaputt = zu;
    if (kaputt.size() > 60) kaputt[60] = kaputt[60] == '0' ? '1' : '0';
    Pruefe("veraenderter Eintrag wird verworfen", core::GeheimEntschluesseln(kaputt).empty());
    Pruefe("Unsinn wird verworfen", core::GeheimEntschluesseln("xyz").empty());

    const std::string datei = "selbsttest_einstellungen.txt";
    core::Einstellungen a;
    a.benutzer = "probe"; a.token = zu; a.port = "COM11 1A86:7523"; a.merken = "0"; a.einrichtung = "1";
    Pruefe("Einstellungen geschrieben", a.Speichern(datei));
    core::Einstellungen b;
    b.Laden(datei);
    Pruefe("Einstellungen gelesen", b.benutzer == a.benutzer && b.token == zu && b.port == a.port &&
                                    b.merken == "0" && b.einrichtung == "1");
    std::remove(datei.c_str());
}

}  // namespace

// Platzhalter und Umbrueche eines Textes, in ihrer Reihenfolge.
std::string Geruest(const char* s) {
    std::string r;
    for (; *s; ++s) {
        if (*s == '\n') r += '\n';
        if (*s != '%') continue;
        do r += *s++; while (*s && !std::isalpha((unsigned char)*s) && *s != '%');
        while (*s == 'l' || *s == 'h') r += *s++;
        if (!*s) break;
        r += *s;
    }
    return r;
}

void TestSprachen() {
    std::printf("\nSprachen:\n");
    int offen = 0, falsch = 0, namen = 0, n = 0;
    for (const char* de : i18n::AlleSchluessel()) {
        ++n;
        if (!i18n::Vollstaendig(de)) { ++offen; std::printf("    unvollstaendig: %s\n", de); }
        for (int s = 1; s < i18n::kSprachAnzahl; ++s) {
            const char* text = i18n::TIn((i18n::Sprache)s, de);
            // Eigennamen duerfen beim Uebersetzen nicht verloren gehen.
            for (const char* name : {"RetroAchievements", "RAW-TURN", "RAW-BEAM", "SAROO", "OSSC", "saroocfg.txt"})
                if (std::strstr(de, name) && !std::strstr(text, name)) {
                    ++namen;
                    std::printf("    %s fehlt (%s): %s\n", name, i18n::Kennung((i18n::Sprache)s), de);
                }
            if (Geruest(de) == Geruest(text)) continue;
            ++falsch;
            std::printf("    Platzhalter (%s): %s\n", i18n::Kennung((i18n::Sprache)s), de);
        }
    }
    Pruefe("alle Texte in allen Sprachen", offen == 0 && n > 300);
    Pruefe("Platzhalter und Umbrueche gleich", falsch == 0);
    Pruefe("Eigennamen erhalten", namen == 0);
    bool rund = true;
    for (int s = 0; s < i18n::kSprachAnzahl; ++s)
        rund = rund && i18n::AusKennung(i18n::Kennung((i18n::Sprache)s)) == (i18n::Sprache)s;
    Pruefe("Kennungen hin und zurueck", rund);
}

// Nachbildung der Befehlszeile der offiziellen v0.9 nach ihrem Quelltext
// (shell.c, tiny_xm.c): Echo, rd, wd, upmcu, upss.
struct SarooNachbau {
    std::map<uint32_t, uint32_t> speicher;
    std::map<std::string, std::vector<uint8_t>> karte;
    std::string zeile, raus;
    int modus = 0;                 // 0 = Befehlszeile, 1 = XMODEM
    std::vector<uint8_t> paket, empfang;
    std::string ziel;
    uint8_t naechste = 1;
    bool ohne_pause = false;       // Empfang begann, ohne dass die Pause gesetzt war
    int echo_fehler = 0, paket_fehler = 0, tot_ab = -1;   // Stoerungen
    int kopf_verloren = -1;        // Kopfbyte dieses Pakets kommt nicht an
    int pakete = 0;

    std::vector<std::string> spiele;    // Disc-Koepfe, leer = nicht lesbar
    int geladen = -1, leer = 0;
    bool spielstand_angelegt = false, musik_lief = false;
    void Kopf(const std::string& k, int teile) {
        const auto r = core::BaueGameInfo((const uint8_t*)k.data());
        for (int i = 0; i < teile; ++i) raus.append(r[(size_t)i].begin(), r[(size_t)i].end());
    }
    static std::string DiscKopf(int nr, char scheibe) {
        std::string k(512, ' ');
        char id[17];
        std::snprintf(id, sizeof(id), "T-%05dG  V1.000", nr);
        k.replace(0, 16, "SEGA SEGASATURN ");
        k.replace(0x20, 16, id);
        k[0x38] = scheibe;
        k.replace(0x60, 6, "SPIEL ");
        for (size_t i = 0x100; i < 512; ++i) k[i] = (char)(i * 7 + (size_t)nr * 3);
        return k;
    }

    SarooNachbau() { for (const core::ShellProbe& p : core::kShellV09) speicher[p.adresse] = p.wert; }

    void Ausfuehren() {
        char t[96];
        unsigned a = 0, b = 0;
        if (std::sscanf(zeile.c_str(), "wd %x %x", &a, &b) == 2) {
            std::snprintf(t, sizeof(t), "%08x= %08x\r\n", a, b);
            raus += t;
            speicher[a] = b;
            // Der Disc-Thread haelt die Musik an, aber nur solange er laeuft.
            if (a == 0x200028D0u && b == 1 && speicher[0x200003F8u] == 0) {
                speicher[0x200028BCu] = 0;
                speicher[a] = 0;
            }
        } else if (std::sscanf(zeile.c_str(), "rd %x", &a) == 1) {
            std::snprintf(t, sizeof(t), "%08x: %08x\r\n", a, (unsigned)speicher[a]);
            raus += t;
        } else if (std::sscanf(zeile.c_str(), "lscue %x", &a) == 1) {
            if (speicher[0x200003F8u] != 1) ohne_pause = true;
            speicher[0x20000228u] = a;
            raus += "Total discs: " + std::to_string(spiele.size()) + "\r\n";
            for (size_t i = 0; i < spiele.size(); ++i) raus += "  " + std::to_string(i) + ":  Spiel " + std::to_string(i) + "\r\n";
        } else if (std::sscanf(zeile.c_str(), "load %x", &a) == 1 && a < spiele.size()) {
            if (speicher[0x200003F8u] != 1) ohne_pause = true;
            if (speicher[0x20000254u] != 0) spielstand_angelegt = true;
            if (speicher[0x200028BCu] != 0) musik_lief = true;
            raus += "Load disc: {x.cue}\r\n";
            if (spiele[a].empty()) {
                raus += "  retv=-1\r\n";
            } else {
                // Erst ein Rest des vorigen Spiels, dann das neue; bei jedem
                // dritten kommt der Kopf erst mit der Wiederholung.
                if (geladen >= 0) Kopf(spiele[(size_t)geladen], 2);
                geladen = (int)a;
                if (a % 3) Kopf(spiele[a], 4);
                raus += "Load config [/SAROO/saroocfg.txt] for [" + spiele[a].substr(0x20, 16) + "]\r\n";
            }
        } else if (zeile == "upmcu" || zeile == "upss") {
            ziel = zeile == "upmcu" ? "/SAROO/mcuapp.bin" : "/SAROO/ssfirm.bin";
            if (speicher[0x20002740u] != 1) ohne_pause = true;
            modus = 1; naechste = 1; paket.clear(); empfang.clear();
            raus += '\x15';
            return;
        }
        raus += "stm32> ";
    }
    void Ende() {
        raus += '\x06';
        modus = 0;
        if (!empfang.empty()) {
            karte[ziel] = empfang;
            raus += "Write " + ziel + ": " + std::to_string(empfang.size()) + " bytes\r\n";
        }
        speicher[0x20002740u] = 0;
        raus += "stm32> ";
    }
    void Byte(uint8_t c) {
        if (modus == 0) {
            if (c == 0x0d || c == 0x0a) { raus += "\r\n"; Ausfuehren(); zeile.clear(); }
            else if (c == 0x08) { if (!zeile.empty()) { zeile.pop_back(); raus += "\b \b"; } }
            else if (c >= 0x20) {
                if (echo_fehler > 0 && zeile.size() == 3) { --echo_fehler; return; }   // Zeichen verloren
                zeile += (char)c; raus += (char)c;
            }
            return;
        }
        if (paket.empty()) {
            if (c == 0x04 || c == 0x18) { Ende(); return; }
            if (c != 0x01 && c != 0x02) { raus += '\x15'; return; }
            if (pakete == kopf_verloren) { kopf_verloren = -1; return; }
        }
        paket.push_back(c);
        const size_t n = paket[0] == 0x02 ? 1024 : 128;
        if (paket.size() < n + 4) return;
        uint8_t s = 0;
        for (size_t i = 0; i < n; ++i) s = (uint8_t)(s + paket[3 + i]);
        bool ok = paket[1] + paket[2] == 0xFF && paket[1] == naechste && s == paket[n + 3];
        if (tot_ab >= 0 && pakete >= tot_ab) { paket.clear(); return; }
        if (ok && paket_fehler > 0 && pakete % 7 == 3) { --paket_fehler; ok = false; }
        if (ok) { empfang.insert(empfang.end(), paket.begin() + 3, paket.begin() + 3 + (long)n); ++naechste; }
        ++pakete;
        raus += ok ? '\x06' : '\x15';
        paket.clear();
    }
    core::ShellLeitung Leitung() {
        core::ShellLeitung l;
        l.lesen = [this](uint8_t* p, int n, int) {
            if (raus.empty() && geladen >= 0 && modus == 0 && ++leer % 40 == 0) Kopf(spiele[(size_t)geladen], 4);
            const int k = std::min(n, (int)raus.size());
            std::memcpy(p, raus.data(), (size_t)k);
            raus.erase(0, (size_t)k);
            return k;
        };
        l.schreiben = [this](const uint8_t* p, int n) { for (int i = 0; i < n; ++i) Byte(p[i]); return true; };
        l.warten = [](int) {};
        return l;
    }
};

void TestLebenszeichen() {
    std::printf("\nLebenszeichen und Firmware-Erkennung (Nachbildung):\n");
    SarooNachbau g;
    g.zeile = "\xA5\x5A muell";
    Pruefe("offizielle v0.9 erkannt", core::ShellErkennen(g.Leitung()) == core::ShellFirmware::Offiziell);
    for (const core::ShellProbe& p : core::kShellV09) g.speicher[p.adresse] = 0;
    Pruefe("unbekannte Firmware bleibt unbekannt", core::ShellErkennen(g.Leitung()) == core::ShellFirmware::Andere);
    for (const core::ShellProbe& p : core::kShellEigen) g.speicher[p.adresse] = p.wert;
    const auto vorher = g.speicher;
    Pruefe("RAW-TURN-Firmware erkannt", core::ShellErkennen(g.Leitung()) == core::ShellFirmware::RawTurn);
    Pruefe("beim Erkennen nichts geschrieben", g.speicher == vorher && g.karte.empty());
    Pruefe("Eingabeaufforderungen entfernt", core::OhnePrompt("stm32> stm32> SSMaster start! 1") == "SSMaster start! 1" &&
           core::OhnePrompt("stm32> ").empty() && core::OhnePrompt("ra: x") == "ra: x");

    // Ablauf wie im Lese-Thread, 100 ms je Schritt; ab `aus` antwortet nichts.
    const auto weg_nach = [](unsigned long aus, unsigned long bis) -> long {
        core::Lebenszeichen p(0);
        for (unsigned long t = 100; t <= bis; t += 100) {
            if (p.Weg(t)) return (long)(t - aus);
            if (p.Fragen(t)) { p.Gefragt(t); if (t < aus) p.Gelesen(t + 5); }
        }
        return -1;
    };
    Pruefe("laufende Konsole gilt nie als aus", weg_nach(1000000, 600000) == -1);
    const long w = weg_nach(20000, 60000);
    Pruefe("Ausschalten nach spaetestens 7 Sekunden bemerkt", w > 0 && w <= 7000, std::to_string(w) + " ms");
}

void TestShellAufspielen() {
    std::printf("\nAufspielen ueber die offizielle Firmware (Nachbildung):\n");
    std::vector<uint8_t> ss(484246), mcu(60984);
    for (size_t i = 0; i < ss.size(); ++i) ss[i] = (uint8_t)(i * 31 + (i >> 9));
    for (size_t i = 0; i < mcu.size(); ++i) mcu[i] = (uint8_t)(i * 17 + (i >> 7));
    const auto passt = [](const std::vector<uint8_t>& ist, const std::vector<uint8_t>& soll) {
        return ist.size() >= soll.size() && ist.size() - soll.size() < 128 &&
               std::equal(soll.begin(), soll.end(), ist.begin()) &&
               std::all_of(ist.begin() + (long)soll.size(), ist.end(), [](uint8_t b) { return b == 0; });
    };
    std::string f;
    {
        SarooNachbau g;
        g.zeile = "\xA5\x5A muell";
        Pruefe("beide Dateien liegen auf der Karte", core::ShellAufspielen(g.Leitung(), ss, mcu, &f) &&
               passt(g.karte["/SAROO/ssfirm.bin"], ss) && passt(g.karte["/SAROO/mcuapp.bin"], mcu), f);
        Pruefe("Disc-Thread war beide Male angehalten", !g.ohne_pause);
    }
    {
        SarooNachbau g;
        g.echo_fehler = 3; g.paket_fehler = 9;
        Pruefe("verlorene Zeichen und kaputte Pakete ueberstanden",
               core::ShellAufspielen(g.Leitung(), ss, mcu, &f) &&
               passt(g.karte["/SAROO/ssfirm.bin"], ss) && passt(g.karte["/SAROO/mcuapp.bin"], mcu), f);
        bool fremd = false;
        for (const auto& s : g.speicher) {
            bool bekannt = s.first == 0x20002740u;
            for (const core::ShellProbe& p : core::kShellV09) bekannt = bekannt || p.adresse == s.first;
            fremd = fremd || !bekannt;
        }
        Pruefe("nie an eine falsche Adresse geschrieben", !fremd);
    }
    {
        SarooNachbau g;
        g.tot_ab = 200;
        Pruefe("Abriss wird gemeldet", !core::ShellAufspielen(g.Leitung(), ss, mcu, &f));
        Pruefe("nach Abriss keine halbe Datei", g.karte.empty());
        // Das wartende Geraet nimmt jedes 0x04 oder 0x18 als Ende und schreibt.
        SarooNachbau h = g;
        h.Byte(0x18);
        const auto fuettern = [](core::EmpfangsWaechter& w, const std::string& s) {
            w.Gelesen((const uint8_t*)s.data(), s.size());
        };
        core::EmpfangsWaechter w(0);
        Pruefe("nach dem Verbinden erst zuhoeren", !w.DarfSenden(1000));
        Pruefe("stille Leitung: danach senden", w.DarfSenden(3000));
        fuettern(w, "\x15");
        fuettern(w, "\x15");
        Pruefe("haengender Empfang: nichts senden", !w.DarfSenden(60000));
        fuettern(w, "SSMaster start!");
        Pruefe("nach dem Einschalten wieder senden", w.DarfSenden(60001));
        w.Festhalten();
        fuettern(w, "\x15");
        Pruefe("nach Fehlschlag gesperrt", !w.DarfSenden(90000));
        Pruefe("Gegenprobe: ein Uhr-Rahmen mit 0x18 schriebe eine halbe Datei", !h.karte.empty());
    }
    {
        SarooNachbau g;
        g.kopf_verloren = 50;
        Pruefe("verlorenes Kopfbyte: am Ende liegt die ganze Datei",
               core::ShellAufspielen(g.Leitung(), ss, mcu, &f) &&
               passt(g.karte["/SAROO/ssfirm.bin"], ss) && passt(g.karte["/SAROO/mcuapp.bin"], mcu), f);
    }
    {
        SarooNachbau g;
        g.speicher[core::kShellV09[2].adresse] ^= 1;
        Pruefe("andere Firmware wird abgelehnt", !core::ShellAufspielen(g.Leitung(), ss, mcu, &f) &&
               g.karte.empty() && g.speicher.count(0x20002740u) == 0);
    }
}

void TestBibliothek() {
    std::printf("\nAlle Spiele ueber USB lesen (Nachbildung):\n");
    const auto neu = [] {
        SarooNachbau g;
        for (const core::ShellProbe& p : core::kShellEigen) g.speicher[p.adresse] = p.wert;
        for (int i = 0; i < 40; ++i) g.spiele.push_back(SarooNachbau::DiscKopf(i / 2, i % 2 ? '2' : '1'));
        g.spiele[7].clear();
        g.speicher[0x20000254u] = 5;     // Spielstaende an
        g.speicher[0x200028BCu] = 1;     // Menuemusik laeuft
        return g;
    };
    std::vector<core::ShellSpiel> s;
    std::vector<std::string> unlesbar;
    int letzter = 0;
    std::string f;
    {
        SarooNachbau g = neu();
        g.echo_fehler = 2;
        const bool ok = core::ShellBibliothek(g.Leitung(), &s, &unlesbar,
            [&](int i, int) { letzter = i; return true; }, &f);
        bool gleich = s.size() == 39;
        for (size_t i = 0, j = 0; gleich && i < 40; ++i) {
            if (g.spiele[i].empty()) continue;
            gleich = s[j].md5 == core::HashAusKopf((const uint8_t*)g.spiele[i].data());
            ++j;
        }
        Pruefe("alle Spiele mit der richtigen Pruefsumme", ok && gleich, f);
        Pruefe("unlesbares Spiel gezaehlt, Fortschritt bis zum Ende", unlesbar.size() == 1 && letzter == 40);
        Pruefe("unlesbares Spiel mit Namen genannt", unlesbar.size() == 1 && unlesbar[0] == "Spiel 7" &&
               !s.empty() && s[0].ordner == "Spiel 0", unlesbar.empty() ? "" : unlesbar[0]);
        Pruefe("Disc-Thread angehalten und wieder freigegeben",
               !g.ohne_pause && g.speicher[0x200003F8u] == 0);
        Pruefe("keine Spielstaende angelegt, danach wieder an",
               !g.spielstand_angelegt && g.speicher[0x20000254u] == 5);
        Pruefe("Menuemusik vorher angehalten", !g.musik_lief);
    }
    {
        SarooNachbau g = neu();
        g.speicher[0x610A300Cu] = 0xAB120002u;   // zwei Kategorien, Saturn zeigt die zweite
        g.speicher[0x20000228u] = 1;
        s.clear();
        Pruefe("Kategorien: alle gelesen, Liste der Saturn wiederhergestellt",
               core::ShellBibliothek(g.Leitung(), &s, &unlesbar, nullptr, &f) && s.size() == 78 &&
               g.speicher[0x20000228u] == 1, f);
    }
    {
        SarooNachbau g = neu();
        s.clear();
        const bool ok = core::ShellBibliothek(g.Leitung(), &s, &unlesbar,
            [](int i, int) { return i < 5; }, &f);
        Pruefe("Abbruch gibt den Disc-Thread frei", !ok && g.speicher[0x200003F8u] == 0);
    }
    {
        SarooNachbau g = neu();
        g.speicher[core::kShellEigen[1].adresse] ^= 1;
        s.clear();
        Pruefe("andere Firmware wird abgelehnt", !core::ShellBibliothek(g.Leitung(), &s, &unlesbar,
               nullptr, &f) && g.speicher.count(0x200003F8u) == 0 && g.geladen < 0);
    }
}

void TestPraesenz() {
    std::printf("\nRich Presence:\n");
    const std::string skript =
        "Format:Zahl\nFormatType=VALUE\n\nDisplay:\n?0xH001000=1?Titelbild\nStufe @Zahl(0xH101006)\n";
    const std::vector<uint32_t> w = core::PraesenzAdressen(skript);
    Pruefe("Adressen aus Bedingung und Text",
           w.size() == 2 && w[0] == 0x00201000u && w[1] == 0x06001004u);
    Pruefe("Zeiger werden abgelehnt",
           core::PraesenzAdressen("Display:\nStufe @Zahl(I:0xX001000_M:0xH000004=1)\n").empty());
    const auto satz = [](int n) {
        std::vector<core::RaAchievement> v;
        for (int i = 0; i < n; ++i) {
            core::RaAchievement a;
            char t[32];
            std::snprintf(t, sizeof(t), "0xH%06x=1", 0x2000 + i * 4);
            a.id = (uint32_t)i + 1;
            a.definition = t;
            v.push_back(a);
        }
        return v;
    };
    const core::SetupErgebnis ohne = core::HookFuerSpiel("T-1", "x", "", 1, satz(10), false);
    const core::SetupErgebnis mit = core::HookFuerSpiel("T-1", "x", "", 1, satz(10), false, skript);
    Pruefe("Adressen stehen im Hook-Satz",
           mit.installierbar && mit.praesenz && !ohne.praesenz && mit.paare == ohne.paare + 2);
    const core::SetupErgebnis voll = core::HookFuerSpiel("T-1", "x", "", 1, satz(298), false, skript);
    Pruefe("voller Satz: Achievements gehen vor", voll.installierbar && !voll.praesenz);

    static uint8_t speicher[0x200000];
    speicher[0x101006] = 7;
    const rc_runtime_peek_t lesen = [](uint32_t a, uint32_t n, void*) {
        uint32_t v = 0;
        for (uint32_t i = 0; i < n; ++i) v |= (uint32_t)speicher[a + i] << (8 * i);
        return v;
    };
    rc_runtime_t rt;
    rc_runtime_init(&rt);
    rc_runtime_activate_richpresence(&rt, skript.c_str(), nullptr, 0);
    rc_runtime_activate_achievement(&rt, 5, "M:0xH101006>=20", nullptr, 0);
    char t[64] = "", m[32] = "";
    const auto bild = [&] {
        rc_runtime_do_frame(&rt, [](const rc_runtime_event_t*) {}, lesen, nullptr, nullptr);
        rc_runtime_get_richpresence(&rt, t, sizeof(t), lesen, nullptr, nullptr);
    };
    bild();
    Pruefe("Text aus dem Speicher", std::string(t) == "Stufe 7", t);
    rc_runtime_format_achievement_measured(&rt, 5, m, sizeof(m));
    Pruefe("Fortschritt eines Achievements", std::string(m) == "7/20", m);
    speicher[0x1000] = 1;
    bild();
    Pruefe("Text folgt dem Spiel", std::string(t) == "Titelbild", t);
    rc_runtime_destroy(&rt);
}

void TestNachricht() {
    using namespace nachricht;
    const std::string j = "{\"id\": 4, \"de\": \"Hallo\", \"en\": \"Hello\", \"pl\": \"Witaj\", "
                          "\"link\": \"https://raw-tools.de/\", \"ab_build\": 144, \"bis_build\": 150}";
    const Nachricht n = Lesen(j, 144, 3);
    Pruefe("Nachricht gelesen", n.id == 4 && n.link == "https://raw-tools.de/");
    Pruefe("Nachricht in eigener Sprache", Text(n, "de") == "Hallo" && Text(n, "pl") == "Witaj");
    Pruefe("Nachricht sonst englisch", Text(n, "fr") == "Hello");
    Pruefe("Nachricht nur einmal", Lesen(j, 144, 4).id == 0);
    Pruefe("Nachricht nur fuer passende Builds", Lesen(j, 143, 0).id == 0 && Lesen(j, 151, 0).id == 0);
    Pruefe("Nachricht mit Stueckliste", Lesen("\xEF\xBB\xBF" + j, 144, 0).id == 4);
    Pruefe("Kaputte Nachricht bleibt still", Lesen("{\"id\": 5, \"de\": ", 144, 0).id == 0 &&
           Lesen("<html>404</html>", 144, 0).id == 0 && Lesen("{\"id\": 5}", 144, 0).id == 0);
    Pruefe("Nachricht: nur https als Link",
           Lesen("{\"id\": 5, \"en\": \"x\", \"link\": \"http://a.de\"}", 144, 0).link.empty());
    size_t l = 0;
    Pruefe("Adresse mit Punkt am Ende", Adresse("raw-tools.de.", &l) == "https://raw-tools.de" && l == 12);
    Pruefe("Adresse https", Adresse("https://github.com/a/b", &l) == "https://github.com/a/b");
    Pruefe("Keine fremde Adresse", Adresse("raw-tools.de.evil.com", &l).empty() && Adresse("http://a.de", &l).empty() &&
           Adresse("file:///c:/x.exe", &l).empty() && Adresse("Hallo.", &l).empty());
}

int main(int argc, char** argv) {
    TestPraesenz();
    TestNachricht();
    TestShellAufspielen();
    TestLebenszeichen();
    TestBibliothek();
    TestSprachen();
    TestAutomatik();
    TestShellEcho();
    TestPortwahl();
    TestBuchungen();
    TestProtokoll();
    TestSpielerkennung();
    TestKennungsvergleich();
    TestHookUebertragung();
    TestBps();
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--v09") == 0 && i + 1 < argc) TestFirmware(argv[++i]);
        else if (std::strcmp(argv[i], "--karte") == 0 && i + 1 < argc) TestKarte(argv[++i]);
        else TestAbbild(argv[i]);
    }

    std::printf("\n");
    if (fehler) { std::printf("FEHLGESCHLAGEN: %d\n", fehler); return 1; }
    std::printf("Alle Selbsttests der Kernschicht erfolgreich.\n");
    return 0;
}
