#include "core/buchungen.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace core {
namespace {

// Wartezeit nach dem n-ten Fehlschlag in Sekunden, danach immer die letzte.
constexpr int kWarten[] = {5, 15, 30, 60};
constexpr int kPulsSekunden = 120;
// So oft muss der Server hintereinander ablehnen, bis ein Eintrag wegfaellt.
constexpr int kAblehnungen = 3;

std::string OhneTrenner(std::string s) {
    for (char& c : s) if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    return s;
}

}  // namespace

Buchungen::Buchungen(std::string datei, Senden senden, Bericht bericht, Puls puls, int sekunde_ms)
    : datei_(std::move(datei)), senden_(std::move(senden)), bericht_(std::move(bericht)),
      puls_(std::move(puls)), sekunde_ms_(sekunde_ms) {
    Laden();
    thread_ = std::thread([this] { Laeufer(); });
}

Buchungen::~Buchungen() { Beenden(); }

void Buchungen::Beenden() {
    {
        std::lock_guard<std::mutex> g(sperre_);
        ende_ = true;
    }
    weck_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Buchungen::Benutzer(const std::string& name) {
    {
        std::lock_guard<std::mutex> g(sperre_);
        benutzer_ = name;
        neu_ = true;
    }
    weck_.notify_all();
}

void Buchungen::Hinzu(Buchung b) {
    {
        std::lock_guard<std::mutex> g(sperre_);
        for (const Buchung& o : offen_)
            if (o.benutzer == b.benutzer && o.achievement_id == b.achievement_id && o.hardcore == b.hardcore) return;
        if (!b.zeit) b.zeit = (long long)std::time(nullptr);
        offen_.push_back(std::move(b));
        Sichern();
        neu_ = true;
    }
    weck_.notify_all();
}

bool Buchungen::Offen(const std::string& benutzer, uint32_t id, bool hardcore) const {
    std::lock_guard<std::mutex> g(sperre_);
    return std::any_of(offen_.begin(), offen_.end(), [&](const Buchung& b) {
        return b.benutzer == benutzer && b.achievement_id == id && b.hardcore == hardcore;
    });
}

int Buchungen::Anzahl() const {
    std::lock_guard<std::mutex> g(sperre_);
    return (int)offen_.size();
}

void Buchungen::PulsAn(bool an) {
    std::lock_guard<std::mutex> g(sperre_);
    puls_an_ = an;
}

void Buchungen::Laeufer() {
    using Uhr = std::chrono::steady_clock;
    const auto Spanne = [this](int s) { return std::chrono::milliseconds((long long)s * sekunde_ms_); };
    int versuche = 0;
    Uhr::time_point naechster = Uhr::now(), naechster_puls = Uhr::now() + Spanne(kPulsSekunden);

    std::unique_lock<std::mutex> g(sperre_);
    while (!ende_) {
        const auto it = std::find_if(offen_.begin(), offen_.end(), [this](const Buchung& b) {
            return !benutzer_.empty() && b.benutzer == benutzer_;
        });
        // Neue Eintraege und eine frische Anmeldung sofort versuchen.
        if (neu_) { neu_ = false; naechster = Uhr::now(); }

        if (it != offen_.end() && Uhr::now() >= naechster) {
            const Buchung b = *it;
            const long long her = std::max(0LL, (long long)std::time(nullptr) - b.zeit);
            g.unlock();
            std::string fehler;
            const BuchungErgebnis e = senden_(b, (uint32_t)her, &fehler);
            g.lock();
            // Waehrend des Sendens koennen Eintraege dazugekommen sein.
            const auto dort = std::find_if(offen_.begin(), offen_.end(), [&](const Buchung& o) {
                return o.benutzer == b.benutzer && o.achievement_id == b.achievement_id && o.hardcore == b.hardcore;
            });
            int zustand = 1;
            if (e == BuchungErgebnis::Angenommen) zustand = 0;
            else if (e == BuchungErgebnis::Abgelehnt && dort != offen_.end() && ++dort->ablehnungen >= kAblehnungen) zustand = 2;
            else if (e == BuchungErgebnis::NichtErreicht && dort != offen_.end()) dort->ablehnungen = 0;
            ++versuche;
            const int gemeldet = versuche;
            if (zustand != 1) {
                if (dort != offen_.end()) offen_.erase(dort);
                Sichern();
                versuche = 0;
                naechster = Uhr::now();
            } else {
                const int stufen = (int)(sizeof(kWarten) / sizeof(kWarten[0]));
                naechster = Uhr::now() + Spanne(kWarten[std::min(versuche, stufen) - 1]);
            }
            g.unlock();
            bericht_(b, zustand, gemeldet, fehler);
            g.lock();
            continue;
        }

        if (Uhr::now() >= naechster_puls) {
            naechster_puls = Uhr::now() + Spanne(kPulsSekunden);
            if (puls_an_ && !benutzer_.empty() && puls_) {
                g.unlock();
                puls_();
                g.lock();
                continue;
            }
        }
        const Uhr::time_point bis = it != offen_.end() ? std::min(naechster, naechster_puls) : naechster_puls;
        weck_.wait_until(g, bis, [this] { return ende_ || neu_; });
    }
}

void Buchungen::Laden() {
    std::ifstream f(datei_, std::ios::binary);
    std::string zeile;
    while (std::getline(f, zeile)) {
        std::istringstream s(zeile);
        std::string id, hc, zeit;
        Buchung b;
        if (!std::getline(s, b.benutzer, '\t') || !std::getline(s, id, '\t') || !std::getline(s, hc, '\t') ||
            !std::getline(s, zeit, '\t') || !std::getline(s, b.hash, '\t')) continue;
        std::getline(s, b.titel, '\t');
        b.achievement_id = (uint32_t)std::strtoul(id.c_str(), nullptr, 10);
        b.hardcore = hc == "1";
        b.zeit = std::strtoll(zeit.c_str(), nullptr, 10);
        if (b.benutzer.empty() || !b.achievement_id) continue;
        offen_.push_back(std::move(b));
    }
}

void Buchungen::Sichern() const {
    if (datei_.empty()) return;
    if (offen_.empty()) { std::remove(datei_.c_str()); return; }
    std::ofstream f(datei_, std::ios::binary | std::ios::trunc);
    for (const Buchung& b : offen_)
        f << OhneTrenner(b.benutzer) << '\t' << b.achievement_id << '\t' << (b.hardcore ? 1 : 0) << '\t' << b.zeit
          << '\t' << OhneTrenner(b.hash) << '\t' << OhneTrenner(b.titel) << '\n';
}

}  // namespace core
