// Serieller Anschluss und automatische Portsuche.
//
// Anders als bei einem EverDrive ist erfolgreiches Oeffnen kein Filter: An J2
// der SAROO haengt ein gewoehnlicher USB-TTL-Adapter, der laesst sich
// immer oeffnen. Deshalb zwei Stufen: nach USB-Kennung einordnen, dann kurz
// hineinhoeren.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace core {

constexpr int kStandardBaud = 1000000;

struct PortInfo {
    std::string geraet;        // "COM3"
    std::string beschreibung;  // Klartext aus dem Geraetemanager
    std::string adapter;       // "CH340" usw., leer wenn unbekannt
    uint16_t vid = 0;
    uint16_t pid = 0;
    int punkte = 0;            // hoeher = wahrscheinlicher
};

// Alle seriellen Anschluesse, wahrscheinlichster zuerst.
std::vector<PortInfo> OrdnePorts(const std::string& bevorzugt = "");

enum class Sicherheit {
    Nichts,      // still
    Bytes,       // irgendetwas kam an, nicht zuordenbar
    Text,        // SAROO-Klartext erkannt
    Frames,      // gueltige Frames -- sicherster Beleg
    Vermutung,   // nichts gehoert, nur nach USB-Kennung geraten
};

struct Suchergebnis {
    bool gefunden = false;
    PortInfo port;
    Sicherheit sicherheit = Sicherheit::Nichts;
    std::string erlaeuterung;
    std::vector<PortInfo> alle;
};

// Auswahl aus dem Gehoerten, `ports` nach Wahrscheinlichkeit geordnet,
// `gehoert` gleich lang. Nur Frames oder SAROO-Text belegen die SAROO.
// Unbekannte Bytes zaehlen nicht: Die schickt auch ein anderes Geraet, etwa
// ein ESP32-Board. Dann gilt die USB-Kennung. -1 bei leerer Liste.
int WaehlePort(const std::vector<PortInfo>& ports, const std::vector<Sicherheit>& gehoert);

// Der einzige bekannte USB-Seriell-Adapter der Liste, sonst nullptr.
const PortInfo* EinzigerAdapter(const std::vector<PortInfo>& ports);

// Erkennungstext eines Adapters, "COM11 1A86:7523". Name UND USB-Kennung:
// Windows vergibt COM-Nummern neu, die Nummer allein waere irrefuehrend.
std::string PortMerkmal(const PortInfo& p);

// Anschluss fuer das automatische Verbinden: der Adapter, an dem die SAROO
// zuletzt geantwortet hat, sonst der einzige bekannte Adapter. Leer, wenn es
// nicht eindeutig ist.
std::string AutoPort(const std::vector<PortInfo>& ports, const std::string& gemerkt);

// Kurz an jedem Anschluss mithoeren. Mit `nur_adapter` bleiben Anschluesse
// ohne bekannten USB-Seriell-Adapter unberuehrt. `fortschritt` wird je geprueftem Port
// aufgerufen, darf null sein.
Suchergebnis SuchePort(const std::string& bevorzugt = "",
                       int baud = kStandardBaud,
                       int millisekunden_je_port = 1500,
                       void (*fortschritt)(const char*, void*) = nullptr,
                       void* benutzerdaten = nullptr,
                       bool nur_adapter = false);

const char* SicherheitText(Sicherheit s);

// Offener Anschluss. Nicht kopierbar.
class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort();
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    bool Oeffnen(const std::string& geraet, int baud, std::string* fehler = nullptr);
    void Schliessen();
    bool Offen() const { return handle_ != nullptr; }

    // Liest, was da ist. Blockiert hoechstens `timeout_ms`.
    // Rueckgabe: gelesene Bytes, oder -1 bei Fehler.
    int Lesen(uint8_t* puffer, int max_bytes, int timeout_ms = 100);

    // Alles oder nichts: true erst, wenn alle Bytes draussen sind.
    bool Schreiben(const uint8_t* daten, int anzahl);

    // Solange gesetzt, sendet Schreiben nichts und meldet false.
    bool gesperrt = false;

private:
    void* handle_ = nullptr;   // HANDLE, ohne windows.h im Kopf
};

}  // namespace core
