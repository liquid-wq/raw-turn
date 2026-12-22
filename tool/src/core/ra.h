// RetroAchievements-Anbindung.
//
// Nutzt die Anfrage- und Antwortfunktionen von rcheevos (rc_api_*). Damit
// entfallen URL-Bau und JSON-Parser vollstaendig, und das Verhalten bleibt
// automatisch mit dem gleich, was RetroAchievements selbst pflegt.
#pragma once

#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace core {

struct RaAchievement {
    uint32_t id = 0;
    std::string titel;
    std::string beschreibung;
    std::string definition;    // MemAddr, wird an die Laufzeit gegeben
    std::string badge;         // Bildname, https://media.retroachievements.org/Badge/<badge>.png
    int punkte = 0;
    int art = 0;               // RC_ACHIEVEMENT_TYPE_...
    bool freigeschaltet = false;
};

struct RaSpiel {
    uint32_t id = 0;
    std::string titel;
    std::string hash;
    std::string praesenz;      // Rich-Presence-Skript
    std::vector<RaAchievement> achievements;
    // Wie viele RetroAchievements insgesamt geliefert hat, und wie viele davon
    // nicht im Kernsatz stehen. Ohne diese beiden Zahlen sieht ein Spiel ohne
    // Achievements genauso aus wie eines, dessen Satz nur inoffiziell ist.
    int geliefert = 0;
    int inoffiziell = 0;
};

class RaClient {
public:
    bool Anmelden(const std::string& benutzer, const std::string& passwort,
                  std::string* fehler);
    // Anmelden mit dem Zugangsschluessel einer frueheren Anmeldung. `ungueltig`:
    // RetroAchievements hat ihn verworfen; sonst lohnt ein neuer Versuch.
    bool AnmeldenMitToken(const std::string& benutzer, const std::string& token,
                          std::string* fehler, bool* ungueltig);
    void Abmelden() { benutzer_.clear(); token_.clear(); punkte_ = std::make_shared<Punkte>(); }
    // Punktestand des Kontos, aus der Anmeldung und jeder Buchung. -1 = unbekannt.
    int PunkteHardcore() const { return punkte_->hardcore.load(); }
    int PunkteSoftcore() const { return punkte_->softcore.load(); }
    bool Angemeldet() const { return !token_.empty(); }
    const std::string& Benutzer() const { return benutzer_; }
    const std::string& Token() const { return token_; }

    // MD5 -> Spielkennung. 0 und kein Fehler heisst: RA kennt den Abzug nicht.
    bool SpielAusHash(const std::string& md5, uint32_t* spielkennung,
                      std::string* fehler);

    bool SpielLaden(uint32_t spielkennung, const std::string& hash,
                    RaSpiel* aus, std::string* fehler);

    // Markiert in `spiel` die bereits freigeschalteten Achievements.
    bool SitzungStarten(RaSpiel* spiel, bool hardcore, std::string* fehler);

    // `sekunden_her`: Alter der Freischaltung bei einer spaeten Meldung.
    // `abgelehnt`: Der Server hat geantwortet und die Freischaltung verworfen;
    // bei false und Rueckgabe false lohnt ein neuer Versuch.
    bool Freischalten(uint32_t achievement_id, const std::string& hash,
                      bool hardcore, std::string* fehler, uint32_t sekunden_her = 0,
                      bool* abgelehnt = nullptr);

    // `praesenz`: was gerade im Spiel geschieht, leer = nichts mitsenden.
    bool Ping(uint32_t spielkennung, const std::string& hash, bool hardcore,
              const std::string& praesenz = {});

private:
    bool AnmeldungAbsetzen(const std::string& benutzer, const char* passwort,
                           const char* token, std::string* fehler, bool* ungueltig);

    std::string benutzer_;
    std::string token_;
    // Von allen Kopien geteilt: Gebucht wird im Hintergrund mit einer Kopie.
    struct Punkte { std::atomic<int> hardcore{-1}, softcore{-1}; };
    std::shared_ptr<Punkte> punkte_ = std::make_shared<Punkte>();
};

// MD5 eines Disc-Abbilds nach den Regeln von RetroAchievements, berechnet von
// rcheevos selbst. Leerer String bei Fehler.
std::string SaturnHash(const std::string& pfad);

}  // namespace core
