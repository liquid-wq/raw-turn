// Fenster "SAROO einrichten".
//
// Oben die Firmware der SAROO: patchen und zurueckstellen, siehe
// core/firmware.h. Darunter die Spiele in zwei Schritten: Pruefen liest nur
// und fuellt die Tabelle, Schreiben traegt ein und legt vorher eine Sicherung
// an.
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app_state.h"
#include "connection.h"
#include "core/firmware.h"
#include "core/game_index.h"
#include "core/ra.h"
#include "core/setup.h"

class SetupWindow {
public:
    ~SetupWindow();

    void Oeffnen(const std::string& rom_ordner_vorschlag);
    bool Offen() const { return offen_; }
    // Schreibt oder liest gerade auf der Karte.
    bool Arbeitet() const { return arbeitet_; }

    // Nur der Firmware-Teil, fuer den Einrichtungsassistenten. Eine eingesteckte
    // SAROO-Karte wird dabei von selbst gefunden.
    void FirmwareTeil(float dpi);
    // Rueckweg zur offiziellen Firmware, fuer die Optionen.
    void OriginalTeil(float dpi);
    // Beide Firmware-Dateien auf der gewaehlten Karte sind gepatcht.
    bool FirmwareGepatcht();

    // Einmal je Bild: Zustand der angeschlossenen SAROO uebernehmen und eine
    // laufende USB-Uebertragung weiterfuehren.
    void UsbPflegen(const app::State& state, Connection& verbindung);
    // Auf der angeschlossenen SAROO laeuft schon die RAW-TURN-Firmware. Nur
    // dann nimmt sie Dateien ueber die serielle Leitung an.
    bool UsbBereit() const { return usb_da_; }
    bool UsbErledigt() const { return usb_da_ && usb_aktuell_; }
    // Die offizielle Firmware antwortet auf der Leitung.
    bool UsbOffiziell() const { return usb_offiziell_; }
    bool UsbFertig() const { return usb_ == Usb::Fertig; }
    bool UsbLaeuft() const { return usb_ == Usb::Erzeugen || usb_ == Usb::Shell || usb_ == Usb::Ssfirm || usb_ == Usb::Mcuapp; }

    // Einmal je Bild. Zeichnet und uebertraegt Meldungen in den Zustand.
    void Zeichnen(app::State& state, core::RaClient& client,
                  core::GameIndex& index, float dpi);

    // Alle Spiele der Karte ueber USB vorbereiten: lesen, Achievements holen,
    // Hook-Saetze zur SAROO schicken.
    void BibPflegen(Connection& verbindung, const core::RaClient& client, bool sperre);
    void BibZeichnen(float dpi, bool angemeldet);
    bool BibFertig() const { return bib_ == Bib::Fertig && !bib_stopp_ && bib_gut_ > 0; }
    bool BibLaeuft() const { return bib_ == Bib::Start || bib_ == Bib::Lesen || bib_ == Bib::Fragen || bib_ == Bib::Senden; }
    void Beenden();

private:
    enum class Bib { Aus, Start, Lesen, Fragen, Senden, Fertig, Fehler };
    struct BibSatz { std::string kennung, inhalt, name; };
    Bib bib_ = Bib::Aus;
    bool bib_stopp_ = false;
    std::vector<BibSatz> bib_saetze_;       // ab Senden nur noch im Zeichen-Thread
    std::atomic<bool> bib_gefragt_{false};
    std::atomic<bool> bib_halt_{false};
    std::atomic<int> bib_ohne_{0}, bib_fehlt_{0};
    size_t bib_nr_ = 0;
    int bib_versuch_ = 0, bib_gespeichert_ = 0, bib_gut_ = 0, bib_abgelehnt_ = 0;
    float bib_anteil_ = 0.0f;               // ein Balken fuer alle Abschnitte
    int bib_i_ = 0, bib_n_ = 0;
    unsigned long bib_seit_ = 0;
    std::string bib_text_;
    std::vector<std::string> bib_grund_;    // "Spiel: Grund"; im Fragen-Thread, sonst Zeichen-Thread

    void PruefenStarten(core::RaClient& client);
    void SchreibenStarten(core::GameIndex& index);
    void FirmwareZeichnen(float dpi);
    void KarteSuchen();
    void FirmwareStarten(bool zurueck);
    void KarteZeichnen(float dpi);
    void UsbZeichnen(float dpi);
    void UsbStarten(bool original = false);

    enum class Usb { Aus, Erzeugen, Ssfirm, Mcuapp, Fertig, Fehler, Shell };
    Usb usb_ = Usb::Aus;
    bool usb_da_ = false;
    bool usb_aktuell_ = false;
    bool usb_offiziell_ = false;
    bool usb_verbunden_ = false;
    std::string usb_meldung_;     // Grund eines Fehlschlags
    int usb_starts_ = 0;               // Starts des Geraets beim Ende der Uebertragung
    bool usb_zurueck_ = false;         // die laufende Uebertragung spielt das Original auf
    bool usb_original_da_ = false;     // Original aufgespielt, neu gestartet und laeuft
    bool usb_neu_ = false;             // uebertragen, neu gestartet und laeuft
    bool usb_war_offiziell_ = false;   // letzte Uebertragung lief ueber die Befehlszeile
    bool usb_im_spiel_ = false;
    bool bib_im_spiel_ = false;
    int usb_prozent_ = 0;
    std::string usb_dateien_[core::kFwTeile];   // unter sperre_
    int usb_erzeugt_ = 0;                       // unter sperre_: 1 = gut, -1 = Fehler

    bool offen_ = false;
    unsigned long karte_gesucht_ = 0;   // GetTickCount
    char karte_[512] = "";
    core::FwStand fw_;
    bool fw_fertig_ = false;      // Patchen erfolgreich, Hinweis zum Firmware Update zeigen
    char rom_ordner_[512] = "";
    char cfg_pfad_[512] = "";
    bool rekursiv_ = true;
    bool nur_mit_set_ = false;

    std::thread thread_;
    std::atomic<bool> arbeitet_{false};
    std::atomic<int> fortschritt_{0};
    std::atomic<int> gesamt_{0};
    std::atomic<unsigned long> begonnen_{0};   // GetTickCount beim Start, fuer die Restzeit

    std::mutex sperre_;
    std::vector<core::SetupErgebnis> ergebnisse_;
    std::vector<app::Logzeile> ausgabe_;
    std::string status_;    // leer: Grundhinweis, beim Zeichnen übersetzt
    int ausgewaehlt_ = -1;
    bool geschrieben_ = false;
};
