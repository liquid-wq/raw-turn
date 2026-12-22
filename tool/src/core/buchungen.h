// Freischaltungen an RetroAchievements melden, bis sie angenommen sind.
//
// Ein Netzausfall darf keine Freischaltung kosten: Jede steht in einer Liste,
// auch auf der Platte, und verlaesst sie erst mit der Antwort des Servers. Nach
// einem Programmneustart geht es dort weiter, sobald derselbe Benutzer
// angemeldet ist. Nebenbei haelt der Laeufer die Sitzung bei RetroAchievements
// wach, solange ein Spiel laeuft.
//
// Kennt weder Netz noch Oberflaeche; beides kommt als Rueckruf herein.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace core {

struct Buchung {
    std::string benutzer;
    uint32_t achievement_id = 0;
    std::string hash;
    bool hardcore = false;
    long long zeit = 0;         // Unixzeit der Freischaltung
    std::string titel;
    int ablehnungen = 0;        // aufeinanderfolgende Ablehnungen des Servers
};

enum class BuchungErgebnis { Angenommen, Abgelehnt, NichtErreicht };

class Buchungen {
public:
    using Senden = std::function<BuchungErgebnis(const Buchung&, uint32_t sekunden_her, std::string* fehler)>;
    // zustand: 0 gebucht, 1 wird wiederholt, 2 endgueltig abgelehnt
    using Bericht = std::function<void(const Buchung&, int zustand, int versuche, const std::string& fehler)>;
    using Puls = std::function<void()>;

    // `sekunde_ms`: Laenge einer Sekunde, fuer die Pruefung verkuerzbar.
    Buchungen(std::string datei, Senden senden, Bericht bericht, Puls puls, int sekunde_ms = 1000);
    ~Buchungen();

    void Benutzer(const std::string& name);     // leer = abgemeldet, nichts senden
    void Hinzu(Buchung b);                      // doppelte werden uebergangen
    bool Offen(const std::string& benutzer, uint32_t achievement_id, bool hardcore) const;
    int Anzahl() const;
    void PulsAn(bool an);                       // Sitzung wach halten
    void Beenden();

private:
    void Laeufer();
    void Laden();
    void Sichern() const;                       // sperre_ gehalten

    const std::string datei_;
    const Senden senden_;
    const Bericht bericht_;
    const Puls puls_;
    const int sekunde_ms_;

    mutable std::mutex sperre_;
    std::condition_variable weck_;
    std::vector<Buchung> offen_;
    std::string benutzer_;
    bool neu_ = false, puls_an_ = false, ende_ = false;
    std::thread thread_;
};

}  // namespace core
