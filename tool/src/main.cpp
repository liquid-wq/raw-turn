// RAW-TURN, das PC-Werkzeug.
//
// Gliederung: vier Gruppen untereinander
// (Anmeldung, Verbindung, Spiel, SAROO einrichten), darunter zweigeteilt
// Achievements links, Live-Werte und Protokoll rechts.
//
// Die Oberflaeche zeigt nur, was in app::State steht. Protokoll, Mailbox,
// Hook-Installation und RA-Auswertung liegen in core/ und den Klassen daneben.
//
// Fenster und Zeichnung: Win32 + OpenGL2, beides gehoert zu Windows. Dadurch
// braucht das fertige Programm keine einzige mitgelieferte DLL. OpenGL2 und
// nicht OpenGL3, weil Windows ohne Grafiktreiber nur "OpenGL 1.1.0 / GDI
// Generic" liefert.

#include <windows.h>
#include <shellapi.h>   // ShellExecuteW fuer Ko-fi und Support
#include <gl/gl.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl2.h"

#include <atomic>
#include <algorithm>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "app_state.h"
#include "badges.h"
#include "buildinfo.h"
#include "connection.h"
#include "direktupdate.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/mailbox.h"
#include "nachricht.h"
#include "erzeugt_katze.h"
#include "erzeugt_logo.h"
#include "core/dialoge.h"
#include "core/geheim.h"
#include "core/serial.h"
#include "ra_session.h"
#include "setup_window.h"
#include "theme.h"
#include "unlock_popup.h"
#include "ossc.h"

extern "C" {
#include "rc_version.h"
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

HDC   g_dc = nullptr;
HGLRC g_rc = nullptr;
float g_dpi = 1.0f;
app::State g_state;
Connection g_verbindung;
RaSession g_sitzung;
SetupWindow g_einrichtung;
uint32_t g_zuletzt_ausgewertet = 0;
bool g_je_ausgewertet = false;
// Seit wann steht die Lage „Spiel erkannt, Set geladen, aber kein Hook"?
// 0 heisst: steht gerade nicht. Siehe das automatische Nachtragen in DrawUi.
unsigned g_hook_wartet_seit = 0;
// Wann zuletzt nachgesehen wurde, ob die SD-Karte wieder am PC steckt.
unsigned g_karte_geprueft = 0;

// Hardcore zaehlt nur, wenn die Saturn-Firmware gesperrte Speicherstaende
// bestaetigt und seit dem Spielstart keiner geladen wurde. Die Bestaetigung
// kommt als Statuswort ueber die Mailbox, siehe core/mailbox.h. So wie in
// mega-raw: Ist das Menue mit Speicherstaenden offen, laeuft die Sitzung als
// Softcore.
enum class HardcoreLage { Aus, Wirksam, NichtBestaetigt, StandGeladen };

bool SaturnMeldetSperre(const app::State& s) {
    return s.saturn_status_da &&
           (s.saturn_status & core::kStatusKennMaske) == core::kStatusKenn &&
           (s.saturn_status & core::kStatusGesperrt) != 0;
}

HardcoreLage HardcoreLageBestimmen(const app::State& s) {
    if (!s.hardcore) return HardcoreLage::Aus;
    if (!SaturnMeldetSperre(s)) return HardcoreLage::NichtBestaetigt;
    if (s.saturn_status & core::kStatusGeladen) return HardcoreLage::StandGeladen;
    return HardcoreLage::Wirksam;
}

// Katzen-Portrait als OpenGL-Textur, einmal beim Start hochgeladen.
GLuint g_logo = 0;

// Adressen wie in mega-raw.
const wchar_t* const kKofiUrl    = L"https://ko-fi.com/liqui69747";
const wchar_t* const kBlasterUrl = L"https://liquid-wq.github.io/raw-beam/setup.html#blaster";
const wchar_t* const kSupportUrl = L"https://liquid-wq.github.io/data/";
// Fehlerliste bei GitHub.
const wchar_t* const kIssuesUrl  = L"https://github.com/liquid-wq/raw-turn/issues";
const wchar_t* const kReleaseUrl = L"https://github.com/liquid-wq/raw-turn/releases/latest";

// Update-Hinweis wie in mega-raw: Die Seite nennt in einer Textdatei die
// Build-Nummer der aktuellen Veroeffentlichung. Ist sie hoeher als die eigene,
// erscheint einmal ein Hinweis. Ohne Netz bleibt es still.
const char* const kVersionHost = "raw-tools.de";
const char* const kVersionPfad = "/data/version_rawturn.txt";
std::atomic<int> g_neuer_build{0};

// Nachricht an die Nutzer, siehe nachricht.h.
const char* const kNachrichtPfad = "/data/nachricht_rawturn.json";
nachricht::Nachricht g_nachricht;
std::atomic<bool> g_nachricht_da{false};

void NachrichtHolen() {
    core::Einstellungen e;
    e.Laden();
    const long long gelesen = std::atoll(e.nachricht.c_str());
    std::thread([gelesen]() {
        ::Sleep(2500);
        const core::HttpAntwort a = core::HttpGet(kVersionHost, kNachrichtPfad, 8000);
        if (!a.ok) return;
        g_nachricht = nachricht::Lesen(a.koerper, buildinfo::kBuild, gelesen);
        if (g_nachricht.id > 0) g_nachricht_da = true;   // erst jetzt liest die Oberflaeche
    }).detach();
}

// Update per Klick, siehe direktupdate.h. Das Fenster bleibt
// waehrend des Ladens offen, damit nebenher nichts anderes gestartet wird.
enum class UpdateArt { Keine, Neu, OhnePaket, Gescheitert };
enum class UpdateStand { Fragt, Laeuft, Fertig, Fehler };
UpdateArt g_update_art = UpdateArt::Keine;
std::atomic<UpdateStand> g_update_stand{UpdateStand::Fragt};
direktupdate::Paket g_neues_paket;

void VersionWechseln(std::function<void()> vorbereiten) {
    g_update_stand = UpdateStand::Laeuft;
    std::thread([vorbereiten]() {
        try {
            vorbereiten();
            g_update_stand = UpdateStand::Fertig;
        } catch (...) {
            g_update_stand = UpdateStand::Fehler;
        }
    }).detach();
}

void UpdatePruefen() {
    // Losgeloest: Die Abfrage soll das Beenden nie aufhalten.
    std::thread([]() {
        ::Sleep(2000);
        const core::HttpAntwort a = core::HttpGet(kVersionHost, kVersionPfad, 8000);
        if (!a.ok) return;
        const int n = std::atoi(a.koerper.c_str());
        if (n <= buildinfo::kBuild) return;
        try { g_neues_paket = direktupdate::Neueste(); } catch (...) {}
        g_neuer_build = n;   // erst jetzt darf die Oberflaeche das Paket lesen
    }).detach();
}

// Portsuche laeuft nebenher, damit das Fenster waehrenddessen bedienbar bleibt.
std::thread g_suchthread;
std::atomic<bool> g_sucht{false};
std::mutex g_suchsperre;
core::Suchergebnis g_suchergebnis;
bool g_suchergebnis_neu = false;

// Automatisches Verbinden. Aus, sobald jemand selbst trennt.
bool g_auto_aus = false;
bool g_such_auto = false;           // laufende Suche kam von selbst, nicht vom Knopf
bool g_port_belegt = false;         // SAROO an diesem Anschluss nachgewiesen und gemerkt
std::string g_port_gemerkt;         // siehe core::PortMerkmal

// Automatisches Anmelden.
std::string g_token;                // Zugangsschluessel aus den Einstellungen
unsigned long g_token_wieder = 0;   // GetTickCount fuer den naechsten Versuch, 0 = keiner
bool g_token_gemeldet = false;

int g_assistent = -1;               // Schritt des Einrichtungsassistenten, -1 = zu

// ---------------------------------------------------------------------------
// Startprotokoll.
//
// Ein Fensterprogramm, das beim Start abbricht, hinterlaesst sonst nichts --
// es geht einfach wieder zu. Deshalb schreibt jeder Schritt eine Zeile nach
// %TEMP%\saturn_ra_monitor.log.
// ---------------------------------------------------------------------------
FILE* g_log = nullptr;

void LogOeffnen() {
    char pfad[MAX_PATH] = {};
    if (::GetTempPathA(MAX_PATH, pfad) == 0) return;
    std::strncat(pfad, "saturn_ra_monitor.log", MAX_PATH - std::strlen(pfad) - 1);
    g_log = std::fopen(pfad, "w");
}

void Log(const char* was) {
    if (!g_log) return;
    std::fprintf(g_log, "%s\n", was);
    std::fflush(g_log);   // sofort schreiben, sonst ist es nach einem Absturz weg
}

void LogSchliessen() {
    if (g_log) { std::fclose(g_log); g_log = nullptr; }
}

LONG WINAPI AufAbsturz(EXCEPTION_POINTERS* e) {
    char text[128];
    std::snprintf(text, sizeof(text), "ABSTURZ code=0x%08lX",
                  e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionCode : 0);
    Log(text);
    LogSchliessen();
    if (direktupdate::StartPruefung()) return EXCEPTION_EXECUTE_HANDLER;
    ::MessageBoxA(nullptr,
                  T("Das Programm ist abgestuerzt.\n\n"
                    "Einzelheiten stehen in %TEMP%\\saturn_ra_monitor.log"),
                  "RAW-TURN", MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

// ---------------------------------------------------------------------------

bool CreateGlContext(HWND hwnd) {
    g_dc = ::GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int pf = ::ChoosePixelFormat(g_dc, &pfd);
    if (pf == 0) return false;
    if (!::SetPixelFormat(g_dc, pf, &pfd)) return false;
    g_rc = ::wglCreateContext(g_dc);
    if (!g_rc) return false;
    return ::wglMakeCurrent(g_dc, g_rc) != FALSE;
}

void DestroyGlContext(HWND hwnd) {
    ::wglMakeCurrent(nullptr, nullptr);
    if (g_rc) { ::wglDeleteContext(g_rc); g_rc = nullptr; }
    if (g_dc) { ::ReleaseDC(hwnd, g_dc); g_dc = nullptr; }
}

LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) ::glViewport(0, 0, LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_SYSCOMMAND:
            if ((wp & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// --- kleine Helfer ------------------------------------------------------

void Luft(float y) { ImGui::Dummy(ImVec2(0.0f, y * g_dpi)); }
void Trenner()     { ImGui::SameLine(0.0f, 14.0f * g_dpi); }

// Zwei Darstellungen, je nach Farbschema: Im Schema „Heute" sind die Gruppen
// nur durch Haarlinien getrennt, die anderen legen jede Gruppe auf eine leicht
// abgesetzte Flaeche.
bool g_in_karte = false;

// `knopf`: optionaler Knopf rechtsbuendig in der Titelzeile der Gruppe.
// Rueckgabe: ob er angeklickt wurde.
//
// In der Titelzeile gibt es keinen Umbruch, und die Beschreibung bekommt die
// volle Breite.
bool GruppeBeginn(const char* marke, const char* knopf = nullptr) {
    Luft(4.0f);
    if (theme::kKarte) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::kKarte));
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::kKartenrand));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * g_dpi, 7.0f * g_dpi));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f * g_dpi);
        ImGui::BeginChild(marke, ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                          ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        g_in_karte = true;
    }
    bool geklickt = false;
    if (knopf) {
        ImGui::AlignTextToFramePadding();
        theme::Marke(marke);
        const float breite = ImGui::CalcTextSize(knopf).x +
                             ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - breite);
        geklickt = ImGui::Button(knopf);
    } else {
        theme::Marke(marke);
    }
    Luft(1.0f);
    return geklickt;
}

void GruppeEnde(bool letzte = false) {
    if (g_in_karte) {
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        g_in_karte = false;
        Luft(2.0f);
        return;
    }
    Luft(4.0f);
    if (!letzte) theme::Haarlinie();
}

void Beschriftung(const char* t) {
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kLeise));
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
}

void Gedaempft(const char* t) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
}

// --- Anschluesse --------------------------------------------------------

void VerbindenMit(const std::string& anschluss);

void SuchergebnisAbholen() {
    std::lock_guard<std::mutex> g(g_suchsperre);
    if (!g_suchergebnis_neu) return;
    g_suchergebnis_neu = false;

    // Von selbst nur verbinden, wenn die SAROO wirklich zu hoeren war.
    if (g_such_auto && g_suchergebnis.sicherheit != core::Sicherheit::Frames &&
        g_suchergebnis.sicherheit != core::Sicherheit::Text)
        return;

    g_state.gefundene_ports.clear();
    for (const core::PortInfo& p : g_suchergebnis.alle)
        g_state.gefundene_ports.push_back(p.geraet);

    if (!g_suchergebnis.gefunden) {
        g_state.Protokoll(T("Kein serieller Anschluss gefunden."), app::Rang::Warnung);
        return;
    }
    std::snprintf(g_state.port, sizeof(g_state.port), "%s",
                  g_suchergebnis.port.geraet.c_str());

    const std::string adapter = g_suchergebnis.port.adapter.empty()
                                    ? std::string()
                                    : " (" + g_suchergebnis.port.adapter + ")";
    char t[320];
    std::snprintf(t, sizeof(t), "%s%s — %s", g_suchergebnis.port.geraet.c_str(),
                  adapter.c_str(), g_suchergebnis.erlaeuterung.c_str());
    g_state.Protokoll(t, g_suchergebnis.sicherheit == core::Sicherheit::Frames
                             ? app::Rang::Gut : app::Rang::Normal);

    if (g_suchergebnis.sicherheit == core::Sicherheit::Vermutung)
        g_state.Protokoll(T("Kein Gerät hat geantwortet. Der Anschluss ist nur nach "
                            "USB-Kennung geraten."), app::Rang::Warnung);

    // Direkt verbinden: gedrueckt wurde "Verbinden", nicht "Suchen".
    VerbindenMit(g_suchergebnis.port.geraet);
}

void VerbindenMit(const std::string& anschluss) {
    const int baud = std::atoi(g_state.baud);
    if (baud <= 0) {
        g_state.Protokoll(T("Baudrate muss eine Zahl sein."), app::Rang::Warnung);
        return;
    }
    std::string fehler;
    if (!g_verbindung.Starten(anschluss, baud, &fehler))
        g_state.Protokoll(fehler, app::Rang::Warnung);
}

// Ein Knopf statt Auswahlliste: Das Werkzeug sucht die SAROO selbst.
void VerbindungUmschalten() {
    if (g_verbindung.Laeuft()) { g_auto_aus = true; g_verbindung.Beenden(); return; }
    if (g_sucht.load()) return;
    g_auto_aus = false;
    g_such_auto = false;

    // Bei jedem Klick neu: Seit dem Programmstart kann ein anderer Anschluss
    // dazugekommen oder verschwunden sein. Steckt genau ein bekannter Adapter,
    // ist er es; sonst an allen mithoeren.
    const std::string ziel = core::AutoPort(core::OrdnePorts(), g_port_gemerkt);
    if (!ziel.empty()) {
        std::snprintf(g_state.port, sizeof(g_state.port), "%s", ziel.c_str());
        VerbindenMit(ziel);
        return;
    }

    g_sucht = true;
    g_state.Protokoll(T("Suche die SAROO…"));
    const int baud = std::atoi(g_state.baud) > 0 ? std::atoi(g_state.baud)
                                                 : core::kStandardBaud;
    if (g_suchthread.joinable()) g_suchthread.join();
    g_suchthread = std::thread([baud]() {
        core::Suchergebnis e = core::SuchePort("", baud, 1500);
        {
            std::lock_guard<std::mutex> g(g_suchsperre);
            g_suchergebnis = std::move(e);
            g_suchergebnis_neu = true;
        }
        g_sucht = false;
    });
}

// Alle zwei Sekunden: verbinden, wenn der Adapter der SAROO steckt, und trennen,
// wenn er abgezogen wurde. Mehrere Adapter ohne bekannte SAROO: kurz mithoeren,
// hoechstens dreimal je Zusammenstellung, damit andere Geraete ihre Anschluesse
// behalten.
void AutoVerbinden() {
    static unsigned long zuletzt = 0, gesucht = 0;
    static std::string gemeldet, gruppe;
    static int versuche = 0;
    if (g_update_stand.load() == UpdateStand::Laeuft ||
        g_update_stand.load() == UpdateStand::Fertig) return;
    const unsigned long jetzt = ::GetTickCount();
    if (zuletzt != 0 && jetzt - zuletzt < 2000) return;
    zuletzt = jetzt | 1u;
    if (g_sucht.load()) return;

    if (g_verbindung.Laeuft()) {
        gemeldet.clear();
        const std::vector<core::PortInfo> ports = core::OrdnePorts();
        const core::PortInfo* mein = nullptr;
        for (const core::PortInfo& p : ports) if (p.geraet == g_state.port) mein = &p;
        if (!mein) {
            g_state.Protokoll(T("Der USB-Adapter wurde abgezogen."), app::Rang::Warnung);
            g_verbindung.Beenden();
            return;
        }
        const bool nachgewiesen = g_state.spiel_erkannt ||
            g_state.geraet == app::State::Geraet::SarooErkannt ||
            g_state.geraet == app::State::Geraet::HookLaeuft ||
            g_state.geraet == app::State::Geraet::HookSteht;
        if (nachgewiesen && !g_port_belegt) {
            g_port_belegt = true;
            const std::string merkmal = core::PortMerkmal(*mein);
            if (merkmal != g_port_gemerkt) {
                g_port_gemerkt = merkmal;
                core::Einstellungen e;
                e.Laden();
                e.port = merkmal;
                e.Speichern();
            }
        }
        return;
    }
    g_port_belegt = false;
    if (g_auto_aus) return;

    const std::vector<core::PortInfo> ports = core::OrdnePorts();
    const std::string ziel = core::AutoPort(ports, g_port_gemerkt);
    if (!ziel.empty()) {
        std::snprintf(g_state.port, sizeof(g_state.port), "%s", ziel.c_str());
        std::string fehler;
        const int baud = std::atoi(g_state.baud) > 0 ? std::atoi(g_state.baud)
                                                     : core::kStandardBaud;
        // Belegt etwa ein anderes Programm den Anschluss, einmal melden und
        // still weiter versuchen.
        if (!g_verbindung.Starten(ziel, baud, &fehler) && fehler != gemeldet) {
            gemeldet = fehler;
            g_state.Protokoll(fehler, app::Rang::Warnung);
        }
        return;
    }

    std::string neu;
    for (const core::PortInfo& p : ports) if (!p.adapter.empty()) neu += core::PortMerkmal(p) + ";";
    if (neu != gruppe) { gruppe = neu; versuche = 0; }
    if (neu.empty() || versuche >= 3 || (gesucht != 0 && jetzt - gesucht < 6000)) return;
    ++versuche;
    gesucht = jetzt | 1u;
    g_such_auto = true;
    g_sucht = true;
    if (g_suchthread.joinable()) g_suchthread.join();
    g_suchthread = std::thread([]() {
        core::Suchergebnis e = core::SuchePort("", core::kStandardBaud, 1500, nullptr, nullptr, true);
        {
            std::lock_guard<std::mutex> g(g_suchsperre);
            g_suchergebnis = std::move(e);
            g_suchergebnis_neu = true;
        }
        g_sucht = false;
    });
}

// Anmeldung merken und beim naechsten Start wieder benutzen. Gespeichert wird
// nur der Zugangsschluessel von RetroAchievements, verschluesselt.
void AnmeldungLaden() {
    core::Einstellungen e;
    e.Laden();
    g_state.zugangsdaten_speichern = e.merken != "0";
    std::snprintf(g_state.benutzer, sizeof(g_state.benutzer), "%s", e.benutzer.c_str());
    g_token = core::GeheimEntschluesseln(e.token);
    g_port_gemerkt = e.port;
    if (e.einrichtung != "1") g_assistent = 0;
    if (!g_token.empty() && g_state.benutzer[0] != '\0')
        g_sitzung.AnmeldenMitTokenStarten(g_state.benutzer, g_token);
}

void AnmeldungMerken(const std::string& benutzer, const std::string& token) {
    g_token = token;
    core::Einstellungen e;
    e.Laden();
    e.merken = g_state.zugangsdaten_speichern ? "" : "0";
    e.benutzer = benutzer;
    e.token = core::GeheimVerschluesseln(token);
    e.Speichern();
}

void AnmeldungPflegen() {
    static bool war_angemeldet = false;
    if (g_state.angemeldet && !war_angemeldet) {
        ::SecureZeroMemory(g_state.passwort, sizeof(g_state.passwort));
        g_token_wieder = 0;
        g_token_gemeldet = false;
        if (g_state.zugangsdaten_speichern)
            AnmeldungMerken(g_state.anmeldename, g_sitzung.Client().Token());
        else
            AnmeldungMerken("", "");
    }
    war_angemeldet = g_state.angemeldet;

    switch (g_sitzung.TokenAusgangAbholen()) {
        case RaSession::TokenAusgang::Ungueltig:
            AnmeldungMerken(g_state.benutzer, "");
            g_state.Protokoll(T("Die gespeicherte Anmeldung gilt nicht mehr. Bitte neu anmelden."),
                              app::Rang::Warnung);
            break;
        case RaSession::TokenAusgang::KeineVerbindung:
            g_token_wieder = (::GetTickCount() + 30000) | 1u;
            if (!g_token_gemeldet) {
                g_token_gemeldet = true;
                g_state.Protokoll(T("RetroAchievements ist nicht erreichbar. Die Anmeldung wird "
                                    "wiederholt."), app::Rang::Warnung);
            }
            break;
        default: break;
    }
    if (g_token_wieder != 0 && !g_state.angemeldet && !g_token.empty() &&
        !g_sitzung.Beschaeftigt() && (long)(::GetTickCount() - g_token_wieder) >= 0) {
        g_token_wieder = 0;
        g_sitzung.AnmeldenMitTokenStarten(g_state.benutzer, g_token);
    }
}

// Das ganze Protokoll in die Zwischenablage, mit den Angaben, die bei einer
// Fehlermeldung gebraucht werden.
void LogKopieren() {
    std::string t = std::string("RAW-TURN ") + buildinfo::kVersion + ", " + buildinfo::string() + "\r\n";
    if (!g_state.firmware.stm32_bau.empty()) t += "STM32 " + g_state.firmware.stm32_bau + "\r\n";
    if (!g_state.firmware.ra_bau.empty())    t += "RA " + g_state.firmware.ra_bau + "\r\n";
    if (g_state.spiel_erkannt)
        t += g_state.spiel_name + " [" + g_state.spiel_kennung + "] MD5 " + g_state.spiel_md5 + "\r\n";
    t += "\r\n";
    for (const app::Logzeile& z : g_state.log) t += z.text + "\r\n";
    ImGui::SetClipboardText(t.c_str());
}

// ---------------------------------------------------------------------------

// --- Kopfbereich, Menue und Dialoge: nach dem Vorbild von mega-raw ----------
//
// mega-raw (mainwindow.cpp): Menueleiste mit „Optionen" und „Ko-fi" als direkte
// Eintraege, darunter das Katzen-Portrait zentriert auf 53 Pixel Hoehe,
// darunter zentriert und grau der Copyright-Hinweis. Ko-fi fragt erst nach und
// verweist auf „ueber die Katze"; die Seite oeffnet sich erst mit OK.

void LogoHochladen() {
    ::glGenTextures(1, &g_logo);
    ::glBindTexture(GL_TEXTURE_2D, g_logo);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    ::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Kantenlaenge ist eine Zweierpotenz: OpenGL 1.1 (die Software-Fassung von
    // Windows) kennt nichts anderes. Angezeigt wird nur der belegte Ausschnitt.
    ::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kLogoTexturKante, kLogoTexturKante, 0,
                   GL_RGBA, GL_UNSIGNED_BYTE, kLogoPixel);
}

void OeffneSeite(const wchar_t* url) {
    ::ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

// Zeilenweise zentriert, wie das zentrierte Label in mega-raw. Zu lange Zeilen
// werden zwischen den Woertern umbrochen.
void Zentriert(const char* text, ImFont* schrift = nullptr, ImU32 farbe = 0) {
    if (schrift) ImGui::PushFont(schrift, 0.0f);
    if (farbe) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(farbe));
    const float verfuegbar = ImGui::GetContentRegionAvail().x;
    const float start = ImGui::GetCursorPosX();
    const char* anfang = text;
    for (;;) {
        const char* ende = std::strchr(anfang, '\n');
        const char* stop = ende ? ende : anfang + std::strlen(anfang);
        if (ImGui::CalcTextSize(anfang, stop).x > verfuegbar) {
            const char* passt = nullptr;
            for (const char* p = anfang; p < stop; ++p) {
                if (*p != ' ') continue;
                if (ImGui::CalcTextSize(anfang, p).x > verfuegbar) break;
                passt = p;
            }
            if (passt) ende = stop = passt;
        }
        const float b = ImGui::CalcTextSize(anfang, stop).x;
        ImGui::SetCursorPosX(start + (verfuegbar - b) * 0.5f);
        ImGui::TextUnformatted(anfang, stop);
        if (!ende) break;
        anfang = ende + 1;
    }
    if (farbe) ImGui::PopStyleColor();
    if (schrift) ImGui::PopFont();
}

// Zwei gleich breite Knoepfe mittig nebeneinander. Rueckgabe: 1 links, 2 rechts.
int KnopfPaar(const char* links, const char* rechts) {
    const float b = 100.0f * g_dpi, luecke = 10.0f * g_dpi;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         (ImGui::GetContentRegionAvail().x - (2.0f * b + luecke)) * 0.5f);
    int geklickt = 0;
    if (ImGui::Button(links, ImVec2(b, 0.0f))) geklickt = 1;
    ImGui::SameLine(0.0f, luecke);
    if (ImGui::Button(rechts, ImVec2(b, 0.0f))) geklickt = 2;
    return geklickt;
}

// Uebersetzt ueber T(); hier nur der deutsche Schluessel.
const char* const kKatzeHinweis =
    TK("aber falls du darüber nachdenkst,\nlies bitte zuerst 'über die Katze'");

// Titel mit fester Kennung hinter "###". Dear ImGui erkennt Dialoge an ihrem
// Titel; ohne feste Kennung wuerde ein offener Dialog beim Sprachwechsel
// zuklappen, weil sich sein Titel aendert.
std::string DialogTitel(const char* de, const char* kennung) {
    return std::string(T(de)) + "###" + kennung;
}

// Freischaltung im Werkzeugfenster, wenn in den Optionen gewaehlt. Sonst
// erscheint sie am Bildschirmrand (unlock_popup). Die Karte liegt unten im
// Werkzeugfenster, sechs Sekunden, mehrere nacheinander.
struct FensterKarte {
    std::string titel, beschreibung;
    int punkte = 0;
    DWORD start = 0;          // 0 = noch nicht angezeigt
};
std::vector<FensterKarte> g_fenster_karten;
constexpr DWORD kKarteMs = 6000;
// Freier Streifen unter dem Werkzeug, in logischen Punkten. Dort faehrt die
// Karte heraus, ohne etwas vom Werkzeug zu verdecken.
constexpr float kStreifen = 130.0f;
// Wahl in den Optionen: false = Einblendung am Bildschirmrand, kein Streifen;
// true = Karte im Werkzeugfenster, dafuer der schwarze Streifen unten.
bool g_karte_im_werkzeug = false;
// Freischaltungen und Achievement-Liste zusaetzlich im Bild eines OSSC (RAW-BEAM).
bool g_popup_ossc = false;
HWND g_fenster = nullptr;

// Fenster mitwachsen lassen, wenn Inhalt dazukommt (Spiel erkannt,
// Speicherstaende, Achievement-Liste). `bedarf` ist die noetige Hoehe der
// Innenflaeche in Pixeln. Gewachsen wird nur, wenn der Bedarf steigt; wer das
// Fenster danach selbst kleiner zieht, behaelt es so.
void FensterWachsen(float bedarf) {
    static float zuletzt = 0.0f;
    if (bedarf < zuletzt - 1.0f) { zuletzt = bedarf; return; }
    if (bedarf <= zuletzt + 1.0f) return;
    zuletzt = bedarf;
    if (!g_fenster || ::IsZoomed(g_fenster) || ::IsIconic(g_fenster)) return;
    RECT c, r;
    if (!::GetClientRect(g_fenster, &c) || !::GetWindowRect(g_fenster, &r)) return;
    const int fehlt = (int)bedarf - (c.bottom - c.top);
    if (fehlt <= 0) return;
    int h = (r.bottom - r.top) + fehlt;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!::GetMonitorInfoW(::MonitorFromWindow(g_fenster, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT& a = mi.rcWork;
    if (h > a.bottom - a.top) h = a.bottom - a.top;
    int y = r.top;
    if (y + h > a.bottom) y = a.bottom - h;
    ::SetWindowPos(g_fenster, nullptr, r.left, y, r.right - r.left, h,
                   SWP_NOZORDER | SWP_NOACTIVATE);
}

// Fensterhoehe um den Streifen aendern, wenn die Wahl umgestellt wird. Das
// Werkzeug selbst behaelt so seine Hoehe; hoechstens bis zum Arbeitsbereich.
void StreifenHoeheAnpassen(bool mit_streifen) {
    if (!g_fenster || ::IsZoomed(g_fenster)) return;
    RECT r;
    if (!::GetWindowRect(g_fenster, &r)) return;
    const int d = (int)(kStreifen * g_dpi);
    int h = (r.bottom - r.top) + (mit_streifen ? d : -d);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(::MonitorFromWindow(g_fenster, MONITOR_DEFAULTTONEAREST), &mi)) {
        const RECT& a = mi.rcWork;
        if (h > a.bottom - a.top) h = a.bottom - a.top;
        int y = r.top;
        if (y + h > a.bottom) y = a.bottom - h;
        ::SetWindowPos(g_fenster, nullptr, r.left, y, r.right - r.left, h,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// Achievements mit Einzelheiten am linken Rand, ueber die ganze Hoehe. Beim Ausklappen
// wird das Fenster um ihre Breite groesser, beim Einklappen wieder kleiner.
constexpr float kListeBreite = 400.0f;
constexpr float kGriffBreite = 18.0f;
bool g_liste_offen = false;
int g_liste_gewachsen = 0;      // Pixel, die das Fenster dafuer breiter wurde

void ListeUmschalten() {
    g_liste_offen = !g_liste_offen;
    core::Einstellungen e;
    e.Laden();
    e.liste = g_liste_offen ? "1" : "0";
    e.Speichern();
    if (!g_fenster || ::IsZoomed(g_fenster)) { g_liste_gewachsen = 0; return; }
    RECT r;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!::GetWindowRect(g_fenster, &r) ||
        !::GetMonitorInfoW(::MonitorFromWindow(g_fenster, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT& a = mi.rcWork;
    const int alt = r.right - r.left;
    int b = g_liste_offen ? std::min(alt + (int)(kListeBreite * g_dpi), (int)(a.right - a.left))
                          : std::max(alt - g_liste_gewachsen, (int)(480.0f * g_dpi));
    if (b < alt && g_liste_offen) b = alt;
    g_liste_gewachsen = g_liste_offen ? b - alt : 0;
    // Nach links, damit der uebrige Inhalt stehen bleibt.
    int x = r.right - b;
    if (x < a.left) x = std::min((int)a.left, (int)r.left);
    ::SetWindowPos(g_fenster, nullptr, x, r.top, b, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void FensterKarteZeigen(const app::Freischaltung& f) {
    FensterKarte k;
    k.titel = f.titel;
    k.beschreibung = f.beschreibung;
    k.punkte = f.punkte;
    g_fenster_karten.push_back(k);
}

// Sprachvorschlag beim ersten Start: die Sprache von Windows, sonst Englisch.
i18n::Sprache WindowsSprache() {
    switch (PRIMARYLANGID(::GetUserDefaultUILanguage())) {
        case LANG_GERMAN:     return i18n::Sprache::De;
        case LANG_SPANISH:    return i18n::Sprache::Es;
        case LANG_PORTUGUESE: return i18n::Sprache::Pt;
        case LANG_FRENCH:     return i18n::Sprache::Fr;
        case LANG_ITALIAN:    return i18n::Sprache::It;
        case LANG_POLISH:     return i18n::Sprache::Pl;
        default:              return i18n::Sprache::En;
    }
}

// Eine Freischaltung anzeigen, je nach Wahl im Werkzeug oder am Bildschirmrand.
void FreischaltungZeigen(const app::Freischaltung& f) {
    if (g_karte_im_werkzeug) FensterKarteZeigen(f);
    else popup::Zeigen(f, T("ACHIEVEMENT FREIGESCHALTET!"), T("Pkt"), g_dpi);
}

// Kurzer Text zum Zustand der OSSC-Verbindung (Optionen und Protokoll).
const char* OsscText(ossc::Ergebnis e) {
    switch (e) {
        case ossc::Ergebnis::Gesendet:
        case ossc::Ergebnis::Bereit:          return T("OSSC: verbunden");
        case ossc::Ergebnis::KeinBlaster:     return T("OSSC: kein USB-Blaster angesteckt");
        case ossc::Ergebnis::FalscherTreiber: return T("OSSC: USB-Blaster mit falschem Treiber (libusb-win32 nötig, z. B. mit Zadig)");
        case ossc::Ergebnis::Belegt:          return T("OSSC: USB-Blaster von einem anderen Programm belegt");
        case ossc::Ergebnis::KeinOssc:        return T("OSSC: keine Antwort - ist das OSSC eingeschaltet?");
        case ossc::Ergebnis::KeineFirmware:   return T("OSSC: ohne RAW-BEAM-Firmware");
        case ossc::Ergebnis::Unbekannt:       return T("OSSC: wird gesucht...");
        default:                              return T("OSSC: Übertragung fehlgeschlagen.");
    }
}

// Zustand der OSSC-Verbindung als Zeile mit farbigem Punkt.
void OsscZeile() {
    const ossc::Ergebnis e = ossc::zustand();
    theme::Zustand(e == ossc::Ergebnis::Bereit ? theme::kSalbei
                   : e == ossc::Ergebnis::Unbekannt ? theme::kSehrLeise : theme::kRost, OsscText(e));
}

// Haken fuer das Popup ueber das OSSC (Optionen und Einrichtungsassistent).
void OsscSchalter() {
    if (ImGui::Checkbox(T("Popup über OSSC aktivieren (RAW-BEAM)"), &g_popup_ossc)) {
        core::Einstellungen e;
        e.Laden();
        e.popup_ossc = g_popup_ossc ? "1" : "";
        e.Speichern();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Braucht ein OSSC mit RAW-BEAM-Firmware und einen USB-Blaster."));
}

// Je Bild: Liste und Statusfenster des OSSC nachfuehren, Rueckmeldungen ins
// Protokoll. Ins Protokoll kommt ein Zustand nur, wenn er sich aendert.
void OsscPflegen() {
    if (!ossc::verfuegbar()) return;
    ossc::aktiv(g_popup_ossc);

    // Laufendes Spiel mit Set. Ohne Verbindung zaehlt keins: Die
    // Fernbedienung wird dann nicht abgefragt.
    const bool spiel = g_popup_ossc && g_state.verbunden && g_state.spiel_erkannt &&
                       !g_state.achievements.empty();
    static std::string liste_zuletzt, spiel_zuletzt;
    const std::string kennung = !spiel ? std::string()
        : g_state.spiel_name + "|" + std::to_string(g_state.achievements.front().id) + "|" +
          std::to_string(g_state.achievements.size()) + "|" + std::to_string(g_state.freigeschaltet());
    if (kennung != liste_zuletzt) {
        liste_zuletzt = kennung;
        std::vector<ossc::Eintrag> ev;
        if (spiel)
            for (const app::Achievement& a : g_state.achievements)
                ev.push_back({a.titel, a.punkte, a.freigeschaltet, a.beschreibung});
        ossc::liste(spiel ? g_state.spiel_name : std::string(), ev);
    }

    // Statusfenster: SAROO da, danach das erkannte Spiel.
    const std::string name = spiel ? g_state.spiel_name : std::string();
    if (name != spiel_zuletzt) {
        spiel_zuletzt = name;
        if (spiel)
            ossc::status(name, std::to_string(g_state.achievements.size()) + " achievements, " +
                                   std::to_string(g_state.freigeschaltet()) + " unlocked");
    }
    static bool saroo_zuletzt = false;
    const bool saroo = g_popup_ossc && (g_state.geraet == app::State::Geraet::SarooErkannt ||
                                        g_state.geraet == app::State::Geraet::HookLaeuft);
    if (saroo != saroo_zuletzt) {
        saroo_zuletzt = saroo;
        if (saroo && !g_state.spiel_erkannt) ossc::status("SAROO connected", "Waiting for a game", true);
    }

    static int gemeldet = -1;
    const auto melden = [](ossc::Ergebnis e) {
        const int z = (int)(e == ossc::Ergebnis::Gesendet ? ossc::Ergebnis::Bereit : e);
        if (z == gemeldet) return;
        gemeldet = z;
        g_state.Protokoll(OsscText(e), z == (int)ossc::Ergebnis::Bereit ? app::Rang::Gut : app::Rang::Warnung);
    };
    for (ossc::Ergebnis e : ossc::abholen()) {
        melden(e);
        if (e == ossc::Ergebnis::Gesendet) g_state.Protokoll(T("OSSC: Einblendung gesendet."));
        else if (e == ossc::Ergebnis::Bereit) g_state.Protokoll(T("OSSC: Verbindung in Ordnung, Probe-Einblendung gesendet."));
    }
    if (g_popup_ossc && ossc::zustand() != ossc::Ergebnis::Unbekannt) melden(ossc::zustand());
    else gemeldet = -1;
}

void ZeichneFensterKarte() {
    if (g_fenster_karten.empty()) return;
    FensterKarte& k = g_fenster_karten.front();
    const DWORD jetzt = ::GetTickCount();
    if (k.start == 0) k.start = jetzt;
    const DWORD lauf = jetzt - k.start;
    if (lauf >= kKarteMs) {
        g_fenster_karten.erase(g_fenster_karten.begin());
        return;
    }
    // Faehrt unten aus dem Fensterrand herauf (400 ms, mit Nachfedern) und am
    // Ende wieder hinunter (300 ms).
    float raus = 1.0f;                       // 1 = ganz draussen, 0 = versenkt
    if (lauf < 400) {
        const float t = lauf / 400.0f - 1.0f;
        raus = 1.0f + 2.7f * t * t * t + 1.7f * t * t;   // aus mit Nachfedern
    } else if (lauf > kKarteMs - 300) {
        raus = (kKarteMs - lauf) / 300.0f;
    }
    const int ai = 255;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float s = g_dpi;
    const float breite = std::min(vp->Size.x - 24.0f * s, 460.0f * s);
    const float hoehe = 96.0f * s;
    // Faehrt am Fensterrand aus dem Streifen unter dem Werkzeug herauf und
    // steht dann mittig darin. Der Streifen schneidet ab, was noch versenkt ist.
    const float unten = vp->Pos.y + vp->Size.y;
    const float oben = unten - kStreifen * s;
    const ImVec2 p0(vp->Pos.x + (vp->Size.x - breite) * 0.5f,
                    unten - raus * (hoehe + (kStreifen * s - hoehe) * 0.5f));
    ImGui::GetForegroundDrawList()->PushClipRect(ImVec2(vp->Pos.x, oben),
                                                 ImVec2(vp->Pos.x + vp->Size.x, unten));
    struct ClipEnde { ~ClipEnde() { ImGui::GetForegroundDrawList()->PopClipRect(); } } clip_ende;
    const ImVec2 p1(p0.x + breite, p0.y + hoehe);

    ImDrawList* d = ImGui::GetForegroundDrawList();
    const ImU32 gold = IM_COL32(0xf5, 0xc2, 0x42, ai);
    d->AddRectFilled(p0, p1, IM_COL32(0x16, 0x16, 0x1c, 245), 10.0f * s);
    d->AddRect(p0, p1, gold, 10.0f * s, 0, 2.5f * s);

    const float x = p0.x + 16.0f * s;
    float y = p0.y + 10.0f * s;
    ImFont* f = ImGui::GetFont();
    const float gr = ImGui::GetFontSize();
    d->AddText(f, gr * 0.95f, ImVec2(x, y), gold,
               T("ACHIEVEMENT FREIGESCHALTET!"));
    char pkt[32];
    std::snprintf(pkt, sizeof(pkt), "%d %s", k.punkte, T("Pkt"));
    const float pw = f->CalcTextSizeA(gr * 0.95f, FLT_MAX, 0.0f, pkt).x;
    d->AddText(f, gr * 0.95f, ImVec2(p1.x - 16.0f * s - pw, y), gold, pkt);
    y += gr * 1.25f;
    d->AddText(f, gr * 1.25f, ImVec2(x, y), IM_COL32(255, 255, 255, ai), k.titel.c_str());
    y += gr * 1.5f;
    d->AddText(f, gr * 0.9f, ImVec2(x, y), IM_COL32(0xc8, 0xc8, 0xd0, ai),
               k.beschreibung.c_str(), nullptr, breite - 32.0f * s);
}

void ZeichneMenue(bool* optionen, bool* kofi) {
    if (!ImGui::BeginMenuBar()) return;
    if (ImGui::MenuItem(T("Optionen"))) *optionen = true;
    if (ImGui::MenuItem("Ko-fi"))    *kofi = true;

    // Build-Nummer rechts in derselben Leiste. Sie muss auf jedem
    // Bildschirmfoto stehen, damit klar ist, welcher Stand laeuft.
    // Ist das Fenster zu schmal, faellt erst die rcheevos-Fassung weg, dann
    // bleibt die Build-Angabe allein stehen.
    char rechts[128];
    std::snprintf(rechts, sizeof(rechts), "%s  \xC2\xB7  rcheevos %s",
                  buildinfo::string(), rc_version_string());
    if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
    const float platz = ImGui::GetContentRegionAvail().x - 8.0f * g_dpi;
    if (ImGui::CalcTextSize(rechts).x > platz)
        std::snprintf(rechts, sizeof(rechts), "%s", buildinfo::string());
    float breite = ImGui::CalcTextSize(rechts).x;
    if (breite > platz) breite = platz;
    // In der Menueleiste reicht der Inhaltsbereich bis unter den rechten
    // Fensterrand; ohne den Innenabstand abzuziehen, ragt der Text hinaus.
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x -
                    breite - 4.0f * g_dpi);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
    ImGui::TextUnformatted(rechts);
    ImGui::PopStyleColor();
    if (theme::mono) ImGui::PopFont();

    ImGui::EndMenuBar();
}

void ZeichneKatzeDialog(bool oeffnen) {
    const std::string titel_text = DialogTitel("über die Katze", "katze");
    const char* titel = titel_text.c_str();
    if (oeffnen) ImGui::OpenPopup("###katze");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520.0f * g_dpi, 560.0f * g_dpi), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * g_dpi, 12.0f * g_dpi));
    if (ImGui::BeginPopupModal(titel, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        const float unten = ImGui::GetFrameHeight() + 12.0f * g_dpi;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * g_dpi, 8.0f * g_dpi));
        if (ImGui::BeginChild("katzentext",
                              ImVec2(0.0f, ImGui::GetContentRegionAvail().y - unten),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(i18n::AktuelleSprache() == i18n::Sprache::De
                                       ? kKatzeText : kKatzeTextEn);
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        Luft(6.0f);
        if (ImGui::Button("OK", ImVec2(-FLT_MIN, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// Wirkt sofort und wird gleich gespeichert.
void SpracheWaehlen(i18n::Sprache s) {
    if (s == i18n::AktuelleSprache()) return;
    i18n::SpracheSetzen(s);
    core::Einstellungen e;
    e.Laden();
    e.sprache = i18n::Kennung(s);
    e.Speichern();
}

void ZeichneOptionen(bool oeffnen) {
    if (oeffnen) ImGui::OpenPopup("###optionen");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(360.0f * g_dpi, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 16.0f * g_dpi));
    const std::string titel = DialogTitel("Optionen", "optionen");
    static bool fehler_hinweis = false;
    // Mit Zeiger zeigt ImGui oben rechts ein X zum Schliessen, damit niemand
    // bis zum Knopf „Schließen" ganz unten scrollen muss.
    bool offen = true;
    if (oeffnen) fehler_hinweis = false;
    if (ImGui::BeginPopupModal(titel.c_str(), &offen,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoSavedSettings)) {
        // Sprache. Wie das Farbschema: wirkt sofort, wird gleich gespeichert.
        // Nur schon geschriebene Protokollzeilen bleiben in ihrer Sprache.
        theme::Marke("Sprache / Language");
        Luft(2.0f);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##sprache", i18n::Name(i18n::AktuelleSprache()))) {
            for (int i = 0; i < i18n::kSprachAnzahl; ++i) {
                const i18n::Sprache s = (i18n::Sprache)i;
                if (ImGui::Selectable(i18n::Name(s), s == i18n::AktuelleSprache())) SpracheWaehlen(s);
            }
            ImGui::EndCombo();
        }
        Luft(10.0f);

        // Farbschema. Wirkt sofort und wird gleich gespeichert -- man sieht die
        // Wirkung hinter dem Dialog, ohne erst bestaetigen zu muessen.
        theme::Marke(T("Farbschema"));
        Luft(2.0f);
        for (int i = 0; i < theme::kStilAnzahl; ++i) {
            const theme::Stil s = (theme::Stil)i;
            if (ImGui::RadioButton(T(theme::StilName(s)), theme::AktuellerStil() == s) &&
                theme::AktuellerStil() != s) {
                theme::StilSetzen(s);
                core::Einstellungen e;
                e.Laden();
                e.stil = theme::StilKennung(s);
                e.Speichern();
            }
        }
        Luft(10.0f);

        theme::Marke(T("SAROO einrichten"));
        Luft(2.0f);
        if (ImGui::Button(T("Einrichtungsassistent…"), ImVec2(-FLT_MIN, 0.0f))) {
            g_assistent = 0;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::Button(T("Firmware und Spiele…"), ImVec2(-FLT_MIN, 0.0f))) {
            g_einrichtung.Oeffnen(g_state.rom_ordner);
            ImGui::CloseCurrentPopup();
        }
        Luft(10.0f);

        // Fehler melden: oeffnet die Fehlerliste bei GitHub, siehe kIssuesUrl.
        if (ImGui::Button(T("Fehler melden"), ImVec2(-FLT_MIN, 0.0f))) {
            if (kIssuesUrl[0] != L'\0') OeffneSeite(kIssuesUrl);
            else fehler_hinweis = true;
        }
        if (fehler_hinweis && kIssuesUrl[0] == L'\0') {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(T("Der Link zur Fehlerliste folgt, sobald das Projekt "
                                     "auf GitHub liegt."));
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }

        // Wo eine Freischaltung erscheint. Im Werkzeug braucht sie den
        // Streifen unten.
        Luft(10.0f);
        theme::Marke(T("Freischalt-Anzeige"));
        Luft(2.0f);
        {
            bool neu = g_karte_im_werkzeug;
            if (ImGui::RadioButton(T("am Bildschirmrand"), !neu)) neu = false;
            if (ImGui::RadioButton(T("im Werkzeug"), neu)) neu = true;
            if (neu != g_karte_im_werkzeug) {
                g_karte_im_werkzeug = neu;
                StreifenHoeheAnpassen(neu);
                core::Einstellungen e;
                e.Laden();
                e.anzeige = neu ? "werkzeug" : "";
                e.Speichern();
            }
        }

        // Die Freischalt-Einblendung ansehen, ohne erst ein Achievement holen zu
        // muessen. Ausdruecklich als Probe beschriftet.
        Luft(4.0f);
        if (ImGui::Button(T("Freischalt-Anzeige testen"), ImVec2(-FLT_MIN, 0.0f))) {
            app::Freischaltung probe;
            probe.titel = T("Probe-Anzeige");
            probe.beschreibung = T("So sieht eine Freischaltung aus.");
            probe.punkte = 10;
            FreischaltungZeigen(probe);
        }
        Luft(10.0f);

        // Zusaetzlich im Bild eines OSSC (nur in Bauten mit dem OSSC-Teil).
        if (ossc::verfuegbar()) {
            theme::Marke("RAW-BEAM (OSSC)");
            Luft(2.0f);
            OsscSchalter();
            if (g_popup_ossc) {
                ImGui::TextWrapped("%s", OsscText(ossc::zustand()));
                Luft(2.0f);
                if (ImGui::Button(T("Einblendung im OSSC testen"), ImVec2(-FLT_MIN, 0.0f))) ossc::testen();
            }
            Luft(10.0f);
        }

        // Dateien auf die Karte, während sie im Gerät steckt. Erspart das
        // Herausnehmen bei jedem Firmware-Stand. Geschrieben wird gerätseitig
        // erst in eine Zwischendatei, das Ziel wird nur bei stimmender
        // Prüfsumme ersetzt.
        theme::Marke(T("Dateien auf die SAROO-Karte"));
        Luft(2.0f);
        g_einrichtung.OriginalTeil(g_dpi);
        Luft(4.0f);
        if (g_einrichtung.UsbLaeuft()) {
            // Fortschritt steht schon oben.
        } else if (g_verbindung.DateiSendeLaeuft()) {
            char t[64];
            std::snprintf(t, sizeof(t), "%d%%", g_verbindung.DateiFortschritt());
            ImGui::ProgressBar(g_verbindung.DateiFortschritt() / 100.0f,
                               ImVec2(-FLT_MIN, 0.0f), t);
            Luft(2.0f);
            if (ImGui::Button(T("Übertragung abbrechen"), ImVec2(-FLT_MIN, 0.0f)))
                g_verbindung.DateiAbbrechen();
        } else {
            struct Ziel { const char* knopf; const char* filter; const char* pfad; };
            static const Ziel ziele[] = {
                {"Saturn-Firmware (ssfirm.bin) übertragen",
                 "ssfirm.bin\0ssfirm*.bin\0Alle Dateien\0*.*\0", "/SAROO/ssfirm.bin"},
                {"STM32-Firmware (mcuapp.bin) übertragen",
                 "mcuapp.bin\0mcuapp*.bin\0Alle Dateien\0*.*\0", "/SAROO/mcuapp.bin"},
            };
            for (const Ziel& z : ziele) {
                if (!ImGui::Button(T(z.knopf), ImVec2(-FLT_MIN, 0.0f))) continue;
                if (!g_verbindung.Laeuft()) {
                    g_state.Protokoll(T("Erst mit der SAROO verbinden."),
                                      app::Rang::Warnung);
                    continue;
                }
                const std::string quelle =
                    core::DateiWaehlen(T("Datei für die SAROO-Karte"), z.filter, "");
                if (quelle.empty()) continue;
                std::string fehler;
                if (!g_verbindung.DateiSenden(quelle, z.pfad, &fehler))
                    g_state.Protokoll(fehler, app::Rang::Warnung);
            }
            Luft(2.0f);
            Zentriert(T("Wirkt beim nächsten Einschalten. Das Gerät sollte dabei im "
                        "Startmenü stehen, nicht im Spiel."),
                      theme::kursiv, theme::kLeise);
        }

        Luft(10.0f);
        theme::Haarlinie();
        Luft(8.0f);

        // Support-Verweis und Hinweis, wie in mega-raw.
        const float b = ImGui::CalcTextSize("Support").x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                             (ImGui::GetContentRegionAvail().x - b) * 0.5f);
        if (ImGui::TextLink("Support")) OeffneSeite(kSupportUrl);
        Zentriert(T(kKatzeHinweis), theme::kursiv, theme::kLeise);

        Luft(10.0f);
        bool katze = ImGui::Button(T("über die Katze"), ImVec2(-FLT_MIN, 0.0f));
        Luft(4.0f);
        if (ImGui::Button(T("Schließen"), ImVec2(-FLT_MIN, 0.0f))) {
            fehler_hinweis = false;
            ImGui::CloseCurrentPopup();
        }

        // Verschachtelt geoeffnet, damit der Optionen-Dialog darunter bleibt.
        ZeichneKatzeDialog(katze);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void ZeichneKofi(bool oeffnen) {
    if (oeffnen) ImGui::OpenPopup("###kofi");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(340.0f * g_dpi, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 16.0f * g_dpi));
    if (ImGui::BeginPopupModal("Ko-fi###kofi", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoSavedSettings)) {
        Zentriert(T(kKatzeHinweis), theme::kursiv);
        Luft(12.0f);
        // Kein Link im Text: Erst OK oeffnet die Seite. Wer abbricht, landet
        // nirgendwo.
        const int k = KnopfPaar("OK", T("Abbrechen"));
        if (k == 1) { OeffneSeite(kKofiUrl); ImGui::CloseCurrentPopup(); }
        if (k == 2) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void ZeichneUpdate() {
    static bool gezeigt = false;
    const int neu = g_neuer_build.load();
    if (neu > 0 && !gezeigt && g_update_art == UpdateArt::Keine) {
        gezeigt = true;
        g_update_art = g_neues_paket.version.empty() ? UpdateArt::OhnePaket : UpdateArt::Neu;
        g_update_stand = UpdateStand::Fragt;
    }
    if (g_update_art == UpdateArt::Keine) return;
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        ImGui::OpenPopup("###update");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(380.0f * g_dpi, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 16.0f * g_dpi));
    const std::string titel = std::string(T("Update")) + "###update";
    if (ImGui::BeginPopupModal(titel.c_str(), nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoSavedSettings)) {
        const UpdateStand stand = g_update_stand.load();
        const bool beschaeftigt = g_einrichtung.Arbeitet() || g_verbindung.DateiSendeLaeuft();
        char t[320];
        if (stand == UpdateStand::Laeuft || stand == UpdateStand::Fertig)
            std::snprintf(t, sizeof(t), "%s", T("Update wird heruntergeladen und geprüft ..."));
        else if (stand == UpdateStand::Fehler)
            std::snprintf(t, sizeof(t), "%s", T("Das Update konnte nicht vorbereitet werden. Die bisherige Version bleibt erhalten."));
        else if (g_update_art == UpdateArt::Gescheitert)
            std::snprintf(t, sizeof(t), "%s", T("Das Update konnte nicht gestartet werden. Die bisherige Version wurde wiederhergestellt."));
        else if (beschaeftigt)
            std::snprintf(t, sizeof(t), "%s", T("Bitte warten, bis der laufende Vorgang beendet ist."));
        else if (g_update_art == UpdateArt::Neu)
            std::snprintf(t, sizeof(t), T("RAW-TURN %s ist erschienen, du hast %s.\n\nJetzt aktualisieren? Das Programm startet danach neu."),
                          g_neues_paket.version.c_str(), buildinfo::kVersion);
        else
            std::snprintf(t, sizeof(t), T("Eine neue Version ist verfügbar, du hast %s."), buildinfo::kVersion);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(t);
        ImGui::PopTextWrapPos();
        Luft(12.0f);
        bool zu = false;
        if (stand == UpdateStand::Fertig) {
            static bool beendet = false;
            if (!beendet) { beendet = true; ::PostMessageW(g_fenster, WM_CLOSE, 0, 0); }
        } else if (stand == UpdateStand::Fragt && g_update_art != UpdateArt::Gescheitert && !beschaeftigt) {
            const int k = KnopfPaar(g_update_art == UpdateArt::OhnePaket ? T("Herunterladen") : T("Ja"),
                                    T("Später"));
            if (k == 1 && g_update_art == UpdateArt::OhnePaket) { OeffneSeite(kReleaseUrl); zu = true; }
            else if (k == 1)
                VersionWechseln([paket = g_neues_paket, neu]() { direktupdate::Vorbereiten(paket, neu); });
            if (k == 2) zu = true;
        } else if (stand != UpdateStand::Laeuft) {
            zu = ImGui::Button(beschaeftigt ? T("Später") : "OK", ImVec2(-FLT_MIN, 0.0f));
        }
        if (zu) {
            g_update_art = UpdateArt::Keine;
            g_update_stand = UpdateStand::Fragt;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

std::wstring AlsBreit(const std::string& s) {
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// Text mit Umbruch zwischen den Woertern; Adressen darin sind anklickbar.
void TextMitAdressen(const std::string& text) {
    const float leer = ImGui::CalcTextSize(" ").x;
    const float rechts = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    int nr = 0;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
    for (size_t p = 0; p <= text.size();) {
        size_t ende = text.find('\n', p);
        if (ende == std::string::npos) ende = text.size();
        bool erstes = true;
        for (size_t i = p; i < ende;) {
            if (text[i] == ' ' || text[i] == '\r') { ++i; continue; }
            size_t j = i;
            while (j < ende && text[j] != ' ' && text[j] != '\r') ++j;
            const std::string wort = text.substr(i, j - i);
            if (!erstes) {
                ImGui::SameLine(0.0f, leer);
                if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(wort.c_str()).x > rechts) ImGui::NewLine();
            }
            size_t n = 0;
            const std::string ziel = nachricht::Adresse(wort, &n);
            if (ziel.empty()) {
                ImGui::TextUnformatted(wort.c_str());
            } else {
                ImGui::PushID(nr++);
                if (ImGui::TextLink(wort.substr(0, n).c_str())) OeffneSeite(AlsBreit(ziel).c_str());
                ImGui::PopID();
                if (n < wort.size()) {
                    ImGui::SameLine(0.0f, 0.0f);
                    ImGui::TextUnformatted(wort.c_str() + n);
                }
            }
            erstes = false;
            i = j;
        }
        if (erstes) ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
        p = ende + 1;
    }
    ImGui::PopStyleVar();
}

// Nachricht an die Nutzer. Wartet, bis kein anderes Fenster offen ist; erst
// OK, X oder Escape machen sie gelesen.
void ZeichneNachricht() {
    if (!g_nachricht_da.load() || g_assistent >= 0 || g_update_art != UpdateArt::Keine) return;
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        ImGui::OpenPopup("###nachricht");
    const float hoch = ImGui::GetMainViewport()->Size.y * 0.9f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(500.0f * g_dpi, 0.0f), ImVec2(500.0f * g_dpi, hoch));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 16.0f * g_dpi));
    const std::string titel = DialogTitel("Nachricht", "nachricht");
    bool offen = true;
    if (ImGui::BeginPopupModal(titel.c_str(), &offen, ImGuiWindowFlags_AlwaysAutoResize |
                                                      ImGuiWindowFlags_NoSavedSettings)) {
        TextMitAdressen(nachricht::Text(g_nachricht, i18n::Kennung(i18n::AktuelleSprache())));
        Luft(12.0f);
        bool gelesen = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (g_nachricht.link.empty()) {
            gelesen |= ImGui::Button("OK", ImVec2(-FLT_MIN, 0.0f));
        } else {
            const int k = KnopfPaar(T("Mehr erfahren"), "OK");
            if (k == 1) OeffneSeite(AlsBreit(g_nachricht.link).c_str());
            gelesen |= k == 2;
        }
        if (gelesen) { offen = false; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    if (!offen) {
        g_nachricht_da = false;
        core::Einstellungen e;
        e.Laden();
        e.nachricht = std::to_string(g_nachricht.id);
        e.Speichern();
    }
}

void ZeichneKopf() {
    Luft(6.0f);
    if (g_logo) {
        const float h = 53.0f * g_dpi;
        const float w = h * (float)kLogoBreite / (float)kLogoHoehe;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                             (ImGui::GetContentRegionAvail().x - w) * 0.5f);
        ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(w, h), ImVec2(0.0f, 0.0f),
                     ImVec2((float)kLogoBreite / kLogoTexturKante,
                            (float)kLogoHoehe / kLogoTexturKante));
    }
    Zentriert("RAW-TURN \xE2\x80\x94 \xC2\xA9 2026 Liqui", theme::klein, theme::kSehrLeise);
    Luft(8.0f);
    theme::Haarlinie();
}

// `gross`: im Assistenten, Felder untereinander und der Knopf hervorgehoben.
void AnmeldeFelder(bool gross = false) {
    if (g_state.angemeldet) {
        ImGui::AlignTextToFramePadding();
        std::string wer = T("angemeldet als ") + g_state.anmeldename;
        const int hart = g_sitzung.Client().PunkteHardcore(), weich = g_sitzung.Client().PunkteSoftcore();
        char t[64];
        if (hart > 0 || (hart == 0 && weich == 0)) {
            std::snprintf(t, sizeof(t), T("%d Punkte"), hart);
            wer += std::string("  \xC2\xB7  ") + t;
        }
        if (weich > 0) {
            std::snprintf(t, sizeof(t), T("%d Punkte Softcore"), weich);
            wer += std::string("  \xC2\xB7  ") + t;
        }
        theme::Zustand(theme::kSalbei, wer.c_str());
        Trenner();
        ImGui::BeginDisabled(g_sitzung.Beschaeftigt());
        if (ImGui::Button(T("Abmelden"))) {
            g_sitzung.Abmelden();
            AnmeldungMerken("", "");
        }
        ImGui::EndDisabled();
        return;
    }

    const float spalte = ImGui::GetCursorPosX() + 130.0f * g_dpi;
    const float feld = (gross ? 260.0f : 150.0f) * g_dpi;
    Beschriftung(T("Benutzername"));
    if (gross) ImGui::SameLine(spalte); else ImGui::SameLine();
    ImGui::SetNextItemWidth(feld);
    ImGui::InputText("##benutzer", g_state.benutzer, sizeof(g_state.benutzer));
    if (!gross) Trenner();

    Beschriftung(T("Passwort"));
    if (gross) ImGui::SameLine(spalte); else ImGui::SameLine();
    ImGui::SetNextItemWidth(feld);
    const bool eingabe = ImGui::InputText("##passwort", g_state.passwort, sizeof(g_state.passwort),
                     ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
    auto Knopf = [&]() {
        const bool belegt = g_sitzung.Beschaeftigt();
        const char* text = belegt ? T("meldet an…") : T("Anmelden");
        ImGui::BeginDisabled(belegt);
        if (((gross ? theme::Hauptknopf(text) : ImGui::Button(text)) || eingabe) && !belegt) {
            g_token_wieder = 0;
            g_sitzung.AnmeldenStarten(g_state.benutzer, g_state.passwort);
        }
        ImGui::EndDisabled();
    };
    if (!gross) { Trenner(); Knopf(); Trenner(); }
    else ImGui::SetCursorPosX(spalte);

    // "###": feste Kennungen, damit ein Sprachwechsel die Elemente nicht neu anlegt.
    const std::string speichern = std::string(T("angemeldet bleiben")) + "###speichern";
    ImGui::Checkbox(speichern.c_str(), &g_state.zugangsdaten_speichern);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Dein Passwort wird nie gespeichert, nur ein verschlüsselter "
                                  "Zugangsschlüssel."));
    if (gross) { Luft(6.0f); Knopf(); }
}

void ZeichneAnmeldung() {
    GruppeBeginn(T("RetroAchievements-Login"));
    AnmeldeFelder();
    GruppeEnde();
}

void ZeichneVerbindung() {
    GruppeBeginn(T("Verbindung"));

    ImGui::BeginDisabled(g_sucht.load());
    if (g_state.verbunden) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kMessing));
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::kMessing));
        if (ImGui::Button(T("Trennen"))) VerbindungUmschalten();
        ImGui::PopStyleColor(2);
    } else {
        if (ImGui::Button(g_sucht.load() ? T("sucht…") : T("SAROO verbinden")))
            VerbindungUmschalten();
    }
    ImGui::EndDisabled();
    Trenner();

    // Kein Auswahlfeld: Das Werkzeug sucht die SAROO selbst. Der gefundene
    // Anschluss steht nur zur Information da.
    ImGui::AlignTextToFramePadding();
    const bool neustart_fehlt = g_state.verbunden && g_einrichtung.UsbFertig();
    if (neustart_fehlt)
        theme::ZustandFehlt(T("Schalte die Saturn jetzt einmal aus und wieder ein."));
    else if (g_state.verbunden && g_state.firmware.ohne_ra)
        theme::SarooOhneFirmware();
    else switch (g_state.geraet) {
        case app::State::Geraet::Getrennt:
            Gedaempft(T("nicht verbunden")); break;
        case app::State::Geraet::PortOffen:
            theme::Zustand(theme::kBernstein, T("Anschluss offen, Gerät noch nicht erkannt"));
            break;
        case app::State::Geraet::Stumm:
            theme::Zustand(theme::kRost, T("keine Antwort")); break;
        case app::State::Geraet::SarooErkannt:
            theme::Zustand(g_state.spiel_erkannt ? theme::kSalbei : theme::kBernstein,
                           T("SAROO verbunden"));
            break;
        case app::State::Geraet::HookLaeuft:
            theme::Zustand(theme::kSalbei, T("SAROO verbunden, Hook läuft")); break;
        case app::State::Geraet::HookSteht:
            theme::Zustand(theme::kBernstein, T("SAROO verbunden, Bildzähler steht")); break;
    }

    if (g_state.verbunden && g_state.port[0] != '\0') {
        Trenner();
        ImGui::AlignTextToFramePadding();
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        Gedaempft(g_state.port);
        if (theme::mono) ImGui::PopFont();
    }

    // Welcher Firmware-Stand laeuft wirklich? Sobald das Geraet geredet hat,
    // steht es hier. Ohne diese Zeile faellt nicht auf, wenn ein frisch
    // gebauter Stand gar nicht auf der Karte gelandet ist.
    const app::State::Firmware& f = g_state.firmware;
    // Das Baudatum der App kommt nur beim Einschalten. Wer mitten im Betrieb
    // verbindet, hoert es nie -- die Patch-Zeilen dagegen kommen bei jedem
    // Spielstart. Deshalb reicht eines von beiden, um etwas zu zeigen.
    if (!f.stm32_bau.empty() || f.ra_patch) {
        Trenner();
        ImGui::AlignTextToFramePadding();
        char fw[192];
        const char* stm = f.stm32_bau.empty() ? "?" : f.stm32_bau.c_str();
        if (!f.ra_patch) {
            // Nicht behaupten, der Patch fehle: Er meldet sich erst beim
            // Spielstart und beim Dateitransfer. Im Startmenü schweigt er,
            // und Schweigen ist keine Abwesenheit.
            std::snprintf(fw, sizeof(fw), T("STM32 %s  \xC2\xB7  RA noch nicht gehört"), stm);
            Gedaempft(fw);
        } else {
            std::snprintf(fw, sizeof(fw), T("STM32 %s  \xC2\xB7  RA %s"), stm,
                          f.ra_bau.empty() ? "?" : f.ra_bau.c_str());
            Gedaempft(fw);
        }
    }
    if (f.ssfirm_bytes > 0) {
        Trenner();
        ImGui::AlignTextToFramePadding();
        char sf[96];
        std::snprintf(sf, sizeof(sf), T("ssfirm %ld Byte"), f.ssfirm_bytes);
        Gedaempft(sf);
    }

    // Zweite Zeile: Verbindung zum OSSC, nur mit eingeschalteter Option.
    if (g_popup_ossc && ossc::verfuegbar()) {
        Luft(2.0f);
        OsscZeile();
    }

    // Erklaerung nur dann, wenn etwas zu tun ist. Laeuft alles, kostet der
    // Satz nur Hoehe, die unten fehlt.
    const bool alles_gut = g_state.geraet == app::State::Geraet::HookLaeuft;
    if (!neustart_fehlt && !alles_gut && !g_state.geraet_hinweis.empty()) {
        Luft(2.0f);
        ImGui::PushStyleColor(ImGuiCol_Text,
            ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
        // Der Hinweis wird in connection.cpp als deutscher Schluessel abgelegt
        // und erst hier uebersetzt. So folgt er einem Sprachwechsel sofort.
        ImGui::TextWrapped("%s", T(g_state.geraet_hinweis.c_str()));
        ImGui::PopStyleColor();
    }

    GruppeEnde();
}

// Rich Presence enthaelt oft Emojis, die die Schrift nicht hat. Sie fallen nur
// in der Anzeige weg, RetroAchievements bekommt den vollen Text.
std::string OhneSymbole(const std::string& text) {
    std::string aus;
    ImFont* schrift = ImGui::GetFont();
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = (unsigned char)text[i];
        const size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;
        if (n == 0 || i + n > text.size()) { ++i; continue; }
        unsigned z = n == 1 ? c : n == 2 ? c & 0x1Fu : n == 3 ? c & 0x0Fu : c & 0x07u;
        for (size_t k = 1; k < n; ++k) z = (z << 6) | ((unsigned char)text[i + k] & 0x3Fu);
        const bool zeigen = n == 1 || (z <= 0xFFFF && z != 0x200D && !(z >= 0xFE00 && z <= 0xFE0F) &&
                                       schrift->IsGlyphInFont((ImWchar)z));
        // Kein doppelter Zwischenraum, wo ein Zeichen weggefallen ist.
        if (zeigen && !(c == ' ' && (aus.empty() || aus.back() == ' '))) aus.append(text, i, n);
        i += n;
    }
    return aus;
}

void ZeichneSpiel() {
    GruppeBeginn(T("Spiel"));

    // Kein Auswahlfeld, kein Knopf: Das laufende Spiel meldet sich selbst,
    // sobald der Hook sitzt. Hardcore ist in dieser Fassung nicht waehlbar,
    // es wird immer im Softcore-Modus gemeldet.
    ImGui::AlignTextToFramePadding();
    if (g_sitzung.Beschaeftigt()) Gedaempft(T("frage RetroAchievements\xE2\x80\xA6"));
    else Gedaempft(T("Erkennung meldet die SAROO beim Spielstart selbst"));

    Luft(2.0f);
    if (!g_state.spiel_erkannt) {
        Gedaempft(T("kein Spiel erkannt"));
    } else {
        // Name zuerst, denn er ist die Antwort auf "welches Spiel laeuft".
        // Er stammt aus dem Disc-Kopf und haengt nicht an RetroAchievements.
        if (!g_state.spiel_name.empty()) {
            if (theme::bold) ImGui::PushFont(theme::bold, 0.0f);
            ImGui::TextUnformatted(g_state.spiel_name.c_str());
            if (theme::bold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 12.0f * g_dpi);
        }
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kLeise));
        ImGui::TextUnformatted(g_state.spiel_kennung.c_str());
        ImGui::PopStyleColor();
        if (theme::mono) ImGui::PopFont();

        if (!g_state.spiel_gebiet.empty()) {
            ImGui::SameLine(0.0f, 12.0f * g_dpi);
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
            ImGui::Text(T("Gebiet %s"), g_state.spiel_gebiet.c_str());
            ImGui::PopStyleColor();
        }
        if (!g_state.ra_kennt_abzug) {
            ImGui::SameLine(0.0f, 12.0f * g_dpi);
            theme::Zustand(theme::kBernstein, T("von RetroAchievements nicht unterstützt"));
        }
        if (g_state.firmware.vorbereitet && g_state.firmware.hook_paare <= 0 && g_state.geraet != app::State::Geraet::HookLaeuft)
            theme::ZustandFehlt(T("Spiel vorbereitet. Starte es jetzt noch einmal, dann zählen die Achievements."));
        // Rich Presence, derselbe Text wie im Profil bei RetroAchievements.
        if (!g_state.praesenz.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kText));
            ImGui::TextWrapped("%s", OhneSymbole(g_state.praesenz).c_str());
            ImGui::PopStyleColor();
        }
        // Die Pruefsumme, die die Konsole selbst geliefert hat. Sie steht hier,
        // weil sie der einzige Schluessel zu RetroAchievements ist -- gerade
        // wenn ein Abzug dort nicht bekannt ist, ist das die Information, mit
        // der sich das klaeren laesst.
        if (!g_state.spiel_md5.empty()) {
            Luft(3.0f);
            if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
            ImGui::Text(T("MD5 %s  (von der Konsole gemeldet)"), g_state.spiel_md5.c_str());
            ImGui::PopStyleColor();
            if (theme::mono) ImGui::PopFont();
        }
    }

    GruppeEnde();
}

// Speicherstaende. Hier werden die Slots 1 bis 4 gewaehlt. Die Schnellstaende
// X.n legt L + R + Unten am Pad an, laden lassen sie sich nur hier.
void ZeichneSpeicherstaende() {
    if (!g_state.verbunden || !g_state.spiel_erkannt) return;
    const bool frage = GruppeBeginn(T("Speicherst\xC3\xA4nde"), T("St\xC3\xA4nde anzeigen"));
    const bool gesperrt = g_state.hardcore;
    const bool frei = !g_state.stand_laeuft && !gesperrt;
    if (frage && !g_state.stand_laeuft)
        g_verbindung.StandAuftrag(core::kStandSlotsLesen, 0);

    const float breite = 2.0f * 92.0f * g_dpi + ImGui::GetStyle().ItemSpacing.x;
    const float links = ImGui::GetCursorPosX() + 96.0f * g_dpi;     // Spalte hinter den Namen
    for (int s = 0; s < app::State::kStandSlotX0; ++s) {
        const app::State::StandSlot& z = g_state.stand_slots[s];
        ImGui::PushID(s);
        ImGui::AlignTextToFramePadding();
        ImGui::Text(T("Platz %d"), s + 1);
        ImGui::SameLine(links);
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        if (!g_state.stand_bekannt)  Gedaempft("?");
        else if (z.belegt)           ImGui::Text("%s   %s", z.zeit.c_str(), z.spielzeit.c_str());
        else                         Gedaempft(T("leer"));
        if (theme::mono) ImGui::PopFont();

        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - breite);
        ImGui::BeginDisabled(!frei);
        if (ImGui::Button(T("Speichern"), ImVec2(92.0f * g_dpi, 0.0f)))
            g_verbindung.StandAuftrag(core::kStandSpeichern, (uint8_t)s);
        ImGui::SameLine();
        ImGui::BeginDisabled(g_state.stand_bekannt && !z.belegt);
        if (ImGui::Button(T("Laden"), ImVec2(92.0f * g_dpi, 0.0f)))
            g_verbindung.StandAuftrag(core::kStandLaden, (uint8_t)s);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    // Schnellstaende X.n: Auswahlliste, neueste zuerst. "Speichern" legt den
    // naechsten an (wie L + R + Unten), "Laden" laedt den gewaehlten.
    {
        struct Eintrag { int slot; int folge; };
        std::vector<Eintrag> xs;
        for (int s = app::State::kStandSlotX0; s < app::State::kStandSlots; ++s)
            if (g_state.stand_slots[s].belegt)
                xs.push_back({s, g_state.stand_slots[s].folge});
        std::sort(xs.begin(), xs.end(),
                  [](const Eintrag& a, const Eintrag& b) { return a.folge > b.folge; });
        static int gewaehlt_slot = -1;
        bool gefunden = false;
        for (const Eintrag& e : xs) if (e.slot == gewaehlt_slot) gefunden = true;
        if (!gefunden) gewaehlt_slot = xs.empty() ? -1 : xs.front().slot;

        auto Beschriftung = [](int slot) {
            const app::State::StandSlot& z = g_state.stand_slots[slot];
            return "X." + std::to_string(z.folge) + "   " + z.zeit + "   " + z.spielzeit;
        };

        ImGui::PushID("x");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Controller");
        ImGui::SameLine(links);
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - breite - 12.0f * g_dpi);
        const std::string vorschau = !g_state.stand_bekannt ? std::string("?")
                                   : gewaehlt_slot < 0      ? std::string(T("leer"))
                                                            : Beschriftung(gewaehlt_slot);
        if (ImGui::BeginCombo("##x", vorschau.c_str())) {
            for (const Eintrag& e : xs) {
                const bool sel = e.slot == gewaehlt_slot;
                if (ImGui::Selectable(Beschriftung(e.slot).c_str(), sel)) gewaehlt_slot = e.slot;
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (theme::mono) ImGui::PopFont();

        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - breite);
        ImGui::BeginDisabled(!frei);
        if (ImGui::Button(T("Speichern"), ImVec2(92.0f * g_dpi, 0.0f)))
            g_verbindung.StandAuftrag(core::kStandSpeichern, core::kStandXNeu);
        ImGui::SameLine();
        ImGui::BeginDisabled(gewaehlt_slot < 0);
        if (ImGui::Button(T("Laden"), ImVec2(92.0f * g_dpi, 0.0f)))
            g_verbindung.StandAuftrag(core::kStandLaden, (uint8_t)gewaehlt_slot);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    Luft(2.0f);
    if (gesperrt)
        Gedaempft(T("Im Hardcore-Modus gesperrt."));
    else if (g_state.stand_laeuft)
        Gedaempft(T("Konsole arbeitet \xE2\x80\xA6 das Spiel steht so lange still."));
    else
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
        ImGui::TextWrapped("%s", T("Platz 1 bis 4 speicherst und lädst du hier im Programm. Unter \"Controller\" "
                                   "liegen die Stände, die du beim Spielen mit L + R + Unten anlegst. "
                                   "Die letzten 10 bleiben erhalten, geladen werden sie hier."));
        if (!g_state.stand_bekannt)
            ImGui::TextWrapped("%s", T("\"Stände anzeigen\" liest von der SD-Karte, welche Plätze belegt sind."));
        ImGui::PopStyleColor();
    }
    GruppeEnde();
}

void ZeichneEinrichtung() {
    if (GruppeBeginn(T("SAROO einrichten"), T("Einrichtungsassistent…"))) g_assistent = 0;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(T("Einmal nötig: Firmware, Anmeldung und Spiele vorbereiten. Der Einrichtungsassistent führt dich durch alle Schritte."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    GruppeEnde();
}

void ZeichneAssistent() {
    if (g_assistent < 0) return;
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        ImGui::OpenPopup("###assistent");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(760.0f * g_dpi, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 16.0f * g_dpi));
    const std::string titel = DialogTitel("Einrichtungsassistent", "assistent");
    bool offen = true;
    if (ImGui::BeginPopupModal(titel.c_str(), &offen, ImGuiWindowFlags_AlwaysAutoResize |
                                                      ImGuiWindowFlags_NoSavedSettings)) {
        const char* const namen[] = {T("Sprache"), T("Firmware"), T("Anmeldung"),
                                     T("Fertig")};
        for (int i = 0; i < 4; ++i) {
            if (i) ImGui::SameLine(0.0f, 22.0f * g_dpi);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(
                i == g_assistent ? theme::kMessing : i < g_assistent ? theme::kSalbei
                                                                     : theme::kSehrLeise));
            ImGui::Text("%d  %s", i + 1, namen[i]);
            ImGui::PopStyleColor();
        }
        Luft(4.0f);
        theme::Haarlinie();
        Luft(8.0f);

        bool erledigt = true, gesperrt = false;
        switch (g_assistent) {
            case 0: {
                for (int i = 0; i < i18n::kSprachAnzahl; ++i) {
                    const i18n::Sprache s = (i18n::Sprache)i;
                    if (ImGui::RadioButton(i18n::Name(s), s == i18n::AktuelleSprache())) SpracheWaehlen(s);
                }
                break;
            }
            case 1:
                if (!g_state.verbunden && !g_einrichtung.UsbErledigt() && !g_einrichtung.UsbLaeuft() &&
                    !g_einrichtung.UsbFertig())
                    ImGui::TextWrapped("%s", T(
                        "Schließ den USB-Adapter der SAROO an den PC an und schalte die Saturn ein."));
                Luft(6.0f);
                g_einrichtung.FirmwareTeil(g_dpi);
                erledigt = g_einrichtung.FirmwareGepatcht() || g_einrichtung.UsbErledigt() ||
                           g_einrichtung.UsbFertig();
                gesperrt = g_einrichtung.Arbeitet() || g_einrichtung.UsbLaeuft();
                break;
            case 2:
                ImGui::TextWrapped("%s", T("Melde dich mit deinem RetroAchievements-Konto an."));
                Luft(6.0f);
                AnmeldeFelder(true);
                if (!g_state.log.empty() && !g_state.angemeldet &&
                    g_state.log.back().rang == app::Rang::Warnung)
                    ImGui::TextWrapped("%s", g_state.log.back().text.c_str());
                erledigt = g_state.angemeldet;
                break;
            default:
                if (g_einrichtung.UsbFertig()) {
                    theme::ZustandFehlt(T("Schalte die Saturn jetzt einmal aus und wieder ein."));
                    break;
                }
                if (g_state.firmware.ohne_ra) {
                    theme::SarooOhneFirmware();
                    break;
                }
                if (!g_einrichtung.UsbBereit()) {
                    if (!g_state.verbunden)
                        ImGui::TextWrapped("%s", T("Die SD-Karte muss in der SAROO stecken und der USB-Adapter am PC. "
                                               "Schalte die Saturn ein. RAW-TURN verbindet sich von selbst."));
                    Luft(6.0f);
                    theme::Zustand(theme::kBernstein, g_state.verbunden
                        ? T("USB-Adapter gefunden, warte auf die SAROO…") : T("Suche den USB-Adapter…"));
                    if (g_state.verbunden)
                        ImGui::TextWrapped("%s", T("Ist die Saturn aus, schalte sie ein. Läuft sie schon, schalte sie einmal aus und wieder ein."));
                    break;
                }
                if (g_einrichtung.BibFertig())
                    ImGui::TextWrapped("%s", T("Alles eingerichtet und vorbereitet. Starte jetzt ein Spiel."));
                else if (!g_einrichtung.BibLaeuft())
                    ImGui::TextWrapped("%s", T("Alles eingerichtet. Jetzt fehlen nur noch die Spiele."));
                Luft(8.0f);
                g_einrichtung.BibZeichnen(g_dpi, g_state.angemeldet);
                if (!g_einrichtung.BibFertig() && !g_einrichtung.BibLaeuft())
                    Zentriert(T("(Ohne Vorbereitung startest du jedes Spiel beim ersten Mal zweimal, damit die Achievements zählen.)"), theme::kursiv, theme::kLeise);
                gesperrt = g_einrichtung.BibLaeuft();
                break;
        }
        if (g_assistent == 3 && ossc::verfuegbar() && !g_einrichtung.UsbFertig() &&
            !g_state.firmware.ohne_ra) {
            Luft(12.0f);
            theme::Marke("RAW-BEAM (OSSC)");
            Luft(2.0f);
            ImGui::TextWrapped("%s", T("Für ein OSSC: Popups direkt im Bild auf dem Fernseher."));
            OsscSchalter();
            if (g_popup_ossc) OsscZeile();
            ImGui::TextWrapped("%s", T("Braucht ein OSSC mit RAW-BEAM-Firmware und einen USB-Blaster."));
            if (ImGui::TextLink(T("Anleitung: so wird der USB-Blaster angeschlossen"))) OeffneSeite(kBlasterUrl);
        }
        Luft(12.0f);
        ImGui::BeginDisabled(gesperrt);
        const char* knopf = g_assistent == 3 ? (g_einrichtung.BibFertig() ? T("Fertig") : T("Ohne Vorbereitung beenden"))
                                              : erledigt ? T("Weiter")
                                                                      : T("Überspringen");
        // Hervorgehoben nur, wenn dieser Schritt erledigt ist. Sonst steht der
        // auffaellige Knopf oben beim Schritt selbst. "Ueberspringen" steht dann
        // links, nicht dort, wo sonst "Weiter" ist.
        const bool weiter = g_assistent < 3 ? erledigt && !(g_assistent == 1 && g_einrichtung.UsbFertig())
                                            : g_einrichtung.BibFertig() && !g_einrichtung.UsbFertig();
        bool klick = false;
        if (weiter) {
            klick = theme::Hauptknopf(knopf);
        } else {
            const float b = ImGui::CalcTextSize(knopf).x + 2.0f * ImGui::GetStyle().FramePadding.x;
            if (g_assistent == 3)
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b);
            klick = ImGui::Button(knopf);
        }
        if (klick) {
            if (g_assistent < 3) {
                ++g_assistent;
            } else {
                g_assistent = -1;
                core::Einstellungen e;
                e.Laden();
                e.einrichtung = "1";
                e.Speichern();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        if (!offen) g_assistent = -1;
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// Hoehe des Pfeils am Griff: Mitte der Liste, aus dem letzten Bild.
float g_griff_y = 0.0f;

void ZeichneAchievements() {
    theme::Marke(T("Achievements"));
    if (!g_state.achievements.empty()) {
        char rechts[64];
        std::snprintf(rechts, sizeof(rechts), "%d / %d  \xC2\xB7  %d / %d",
                      g_state.freigeschaltet(), (int)g_state.achievements.size(),
                      g_state.punkte_erreicht(), g_state.punkte_gesamt());
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        const float b = ImGui::CalcTextSize(rechts).x;
        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
        ImGui::TextUnformatted(rechts);
        ImGui::PopStyleColor();
        if (theme::mono) ImGui::PopFont();
    }

    Luft(4.0f);

    float hoehe = ImGui::GetContentRegionAvail().y;
    g_griff_y = ImGui::GetCursorScreenPos().y + hoehe * 0.5f;
    if (hoehe < 60.0f * g_dpi) hoehe = 60.0f * g_dpi;
    if (ImGui::BeginTable("ach", 3,
            ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp, ImVec2(0.0f, hoehe))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(T("Titel"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(T("Punkte"), ImGuiTableColumnFlags_WidthFixed, 60.0f * g_dpi);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 90.0f * g_dpi);

        if (theme::klein) ImGui::PushFont(theme::klein, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
        ImGui::TableHeadersRow();
        ImGui::PopStyleColor();
        if (theme::klein) ImGui::PopFont();

        for (const app::Achievement& a : g_state.achievements) {
            ImGui::TableNextRow();
            const ImU32 farbe = a.freigeschaltet ? theme::kText : theme::kLeise;
            const ImU32 neben = a.freigeschaltet ? theme::kMessing : theme::kSehrLeise;

            ImGui::TableSetColumnIndex(0);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(farbe));
            // Ganze Zeile anklickbar: oeffnet die Seite des Achievements bei
            // RetroAchievements. Beim Ueberfahren steht die Beschreibung da.
            ImGui::PushID(a.id);
            if (ImGui::Selectable(a.titel.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
                wchar_t url[96];
                std::swprintf(url, 96, L"https://retroachievements.org/achievement/%d", a.id);
                OeffneSeite(url);
            }
            if (ImGui::IsItemHovered() && !a.beschreibung.empty())
                ImGui::SetTooltip("%s", a.beschreibung.c_str());
            ImGui::PopID();
            ImGui::PopStyleColor();

            ImGui::TableSetColumnIndex(1);
            if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(neben));
            char p[16]; std::snprintf(p, sizeof(p), "%d", a.punkte);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                 ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(p).x);
            ImGui::TextUnformatted(p);
            ImGui::PopStyleColor();
            if (theme::mono) ImGui::PopFont();

            ImGui::TableSetColumnIndex(2);
            if (theme::klein) ImGui::PushFont(theme::klein, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(neben));
            ImGui::TextUnformatted(a.freigeschaltet ? T("freigeschaltet") : T("gesperrt"));
            ImGui::PopStyleColor();
            if (theme::klein) ImGui::PopFont();
        }
        ImGui::EndTable();
    }
}

// Ausgeklappte Fassung am Fensterrand: Symbol, Beschreibung, Fortschritt.
void ZeichneAchievementDetails() {
    theme::Marke(T("Achievements"));
    if (!g_state.achievements.empty()) {
        char rechts[64];
        std::snprintf(rechts, sizeof(rechts), "%d / %d  \xC2\xB7  %d / %d",
                      g_state.freigeschaltet(), (int)g_state.achievements.size(),
                      g_state.punkte_erreicht(), g_state.punkte_gesamt());
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        const float b = ImGui::CalcTextSize(rechts).x;
        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
        ImGui::TextUnformatted(rechts);
        ImGui::PopStyleColor();
        if (theme::mono) ImGui::PopFont();
    }

    Luft(4.0f);

    float hoehe = ImGui::GetContentRegionAvail().y;
    if (hoehe < 60.0f * g_dpi) hoehe = 60.0f * g_dpi;
    if (ImGui::BeginTable("details", 1,
            ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp, ImVec2(0.0f, hoehe))) {
        for (const app::Achievement& a : g_state.achievements) {
            ImGui::TableNextRow();
            const ImU32 farbe = a.freigeschaltet ? theme::kText : theme::kLeise;
            const ImU32 neben = a.freigeschaltet ? theme::kMessing : theme::kSehrLeise;

            ImGui::TableSetColumnIndex(0);
            // Symbol, Titel, Beschreibung und Fortschritt. Ganze Zeile
            // anklickbar: oeffnet die Seite des Achievements bei RetroAchievements.
            const float bild = 44.0f * g_dpi, luft = 10.0f * g_dpi, balken = 5.0f * g_dpi;
            const ImVec2 ecke = ImGui::GetCursorScreenPos();
            const float breite = std::max(40.0f * g_dpi,
                                          ImGui::GetContentRegionAvail().x - bild - luft);
            ImFont* const schrift = ImGui::GetFont();
            const float groesse = ImGui::GetFontSize();
            const float h_titel = ImGui::CalcTextSize(a.titel.c_str(), nullptr, false, breite).y;
            if (theme::klein) ImGui::PushFont(theme::klein, 0.0f);
            ImFont* const schrift2 = ImGui::GetFont();
            const float groesse2 = ImGui::GetFontSize();
            const float h_text = a.beschreibung.empty() ? 0.0f
                : ImGui::CalcTextSize(a.beschreibung.c_str(), nullptr, false, breite).y;
            const float b_zahl = ImGui::CalcTextSize(a.fortschritt.c_str()).x;
            if (theme::klein) ImGui::PopFont();
            const bool misst = a.anteil >= 0.0f;
            // Bezeichnungen wie auf der Seite von RetroAchievements.
            static const char* const kArt[] = {"", "Missable", "Progression", "Win Condition"};
            std::string zeile = std::to_string(a.punkte) + " " + T("Punkte");
            if (a.art > 0 && a.art < 4) zeile += std::string("  \xC2\xB7  ") + kArt[a.art];
            if (a.freigeschaltet) zeile += std::string("  \xC2\xB7  ") + T("freigeschaltet");
            const float hoch = std::max(bild, h_titel + 2.0f * g_dpi + h_text +
                                                  (misst ? 2.0f : 1.0f) * (2.0f * g_dpi + groesse2));

            ImDrawList* const dl = ImGui::GetWindowDrawList();
            const auto malen = [&] {
                const ImVec2 ende(ecke.x + bild, ecke.y + bild);
                const unsigned tex = badges::Textur(a.freigeschaltet ? a.badge : a.badge + "_lock");
                if (tex) dl->AddImage((ImTextureID)(intptr_t)tex, ecke, ende);
                else dl->AddRect(ecke, ende, theme::kSehrLeise);
                const float x = ecke.x + bild + luft;
                float y = ecke.y;
                dl->AddText(schrift, groesse, ImVec2(x, y), farbe, a.titel.c_str(), nullptr, breite);
                y += h_titel + 2.0f * g_dpi;
                if (!a.beschreibung.empty())
                    dl->AddText(schrift2, groesse2, ImVec2(x, y), theme::kLeise,
                                a.beschreibung.c_str(), nullptr, breite);
                y += h_text + 2.0f * g_dpi;
                dl->AddText(schrift2, groesse2, ImVec2(x, y), neben, zeile.c_str());
                y += groesse2 + 2.0f * g_dpi;
                if (misst) {
                    const float x2 = x + std::max(20.0f * g_dpi, breite - b_zahl - luft);
                    const float yb = y + (groesse2 - balken) * 0.5f;
                    dl->AddRectFilled(ImVec2(x, yb), ImVec2(x2, yb + balken),
                                      (theme::kSehrLeise & 0x00FFFFFFu) | 0x48000000u, balken * 0.5f);
                    if (a.anteil > 0.0f)
                        dl->AddRectFilled(ImVec2(x, yb),
                                          ImVec2(x + std::max(balken, (x2 - x) * a.anteil), yb + balken),
                                          theme::kMessing, balken * 0.5f);
                    dl->AddText(schrift2, groesse2, ImVec2(x2 + luft, y), theme::kLeise,
                                a.fortschritt.c_str());
                }
            };
            ImGui::PushID(a.id);
            if (ImGui::Selectable("##zeile", false, ImGuiSelectableFlags_SpanAllColumns,
                                  ImVec2(0.0f, hoch))) {
                wchar_t url[96];
                std::swprintf(url, 96, L"https://retroachievements.org/achievement/%d", a.id);
                OeffneSeite(url);
            }
            if (ImGui::IsItemVisible()) malen();
            ImGui::PopID();

        }
        ImGui::EndTable();
    }
}

// Ausgeklappt: die Einzelheiten links neben dem Hauptfenster.
void ZeichneListeAmRand(ImVec2 ecke, float liste, float hoehe) {
    if (liste <= 0.0f) return;
    ImGui::SetNextWindowPos(ecke);
    ImGui::SetNextWindowSize(ImVec2(liste, hoehe));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##rand", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    const float rand = 12.0f * g_dpi;
    ImGui::SetCursorScreenPos(ImVec2(ecke.x + rand, ecke.y + rand));
    if (ImGui::BeginChild("liste", ImVec2(liste - 2.0f * rand, hoehe - 2.0f * rand)))
        ZeichneAchievementDetails();
    ImGui::EndChild();
    ImGui::End();
}

// Griff zum Ausklappen. Er liegt im linken Innenrand des Hauptfensters und
// braucht keinen eigenen Platz: Beide Raender bleiben gleich breit.
void ZeichneGriff() {
    const float griff = kGriffBreite * g_dpi;
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const ImVec2 p(ImGui::GetWindowPos().x, cursor.y);
    const float hoehe = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - p.y;
    ImGui::PushClipRect(p, ImVec2(p.x + griff, p.y + hoehe), false);
    ImGui::SetCursorScreenPos(p);
    const bool klick = ImGui::InvisibleButton("##griff", ImVec2(griff, hoehe));
    const bool ueber = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ueber) dl->AddRectFilled(p, ImVec2(p.x + griff, p.y + hoehe), theme::kTabGrund);
    // Pfeil: zeigt nach links zum Ausklappen, nach rechts zum Einklappen.
    const float w = 6.0f * g_dpi, mx = p.x + griff * 0.5f;
    const float my = std::min(std::max(g_griff_y, p.y + 20.0f * g_dpi), p.y + hoehe - 20.0f * g_dpi);
    const float r = g_liste_offen ? w * 0.5f : -w * 0.5f;
    const ImVec2 winkel[3] = {ImVec2(mx - r, my - 1.5f * w), ImVec2(mx + r, my),
                              ImVec2(mx - r, my + 1.5f * w)};
    dl->AddPolyline(winkel, 3, ueber ? theme::kText : theme::kMessing, 0, 2.5f * g_dpi);
    if (ueber) ImGui::SetTooltip("%s", T("Einzelheiten zu den Achievements ein-/ausklappen"));
    ImGui::PopClipRect();
    ImGui::SetCursorScreenPos(cursor);
    if (klick) ListeUmschalten();
}

void ZeichneWerteUndLog() {
    // Aufteilung: Beschriftung, Tick-Zeile, ein umrandeter Kasten fuer die
    // Werte, darunter "Log:" und ein zweiter Kasten.
    theme::Marke(T("Live-Werte (letzter WATCH_REPORT):"));

    if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kLeise));
    if (g_state.daten_empfangen) {
        ImGui::Text(T("tick: %u  \xC2\xB7  %.0f/s  \xC2\xB7  %d CRC-Fehler"),
                    g_state.bildzaehler, g_state.bilder_pro_sekunde, g_state.crc_fehler);
        // Die Frage hinter der Rate ist meist „lebt der Hook noch". Das
        // beantwortet die Zeit seit der letzten Wertaenderung direkt. Passt es
        // nicht mehr in die Zeile, steht es darunter statt abgeschnitten.
        char aenderung[96];
        if (g_state.sekunden_seit_aenderung < 0.0f)
            std::snprintf(aenderung, sizeof(aenderung), "%s", T("  \xC2\xB7  noch keine Änderung"));
        else
            std::snprintf(aenderung, sizeof(aenderung), T("  \xC2\xB7  Änderung vor %.0f s"),
                          g_state.sekunden_seit_aenderung);
        ImGui::SameLine(0.0f, 0.0f);
        if (ImGui::CalcTextSize(aenderung).x > ImGui::GetContentRegionAvail().x) {
            ImGui::NewLine();
            ImGui::TextUnformatted(aenderung + 6);     // ohne führenden Trenner
        } else {
            ImGui::TextUnformatted(aenderung);
        }
        // Aenderungsprotokoll: jedes Bild wird ausgewertet. Dazu, was die
        // Erfassung auf der Saturn je Bild kostet (ein Bild hat 16 700 us).
        // Messen kann das nur ein FPGA mit Zeitgeber; der offizielle meldet 0.
        if (g_state.prot_aktiv) {
            if (g_state.prot_zeit_da && g_state.prot_max_us > 0)
                ImGui::Text(T("jedes Bild  \xC2\xB7  Erfassung %u us, höchstens %u us  \xC2\xB7  %ld Lücken"),
                            g_state.prot_dauer_us, g_state.prot_max_us, g_state.prot_luecken);
            else
                ImGui::Text(T("jedes Bild  \xC2\xB7  %ld Lücken"), g_state.prot_luecken);
        } else {
            ImGui::TextUnformatted(T("Stichprobe alle 200 ms (kein Änderungsprotokoll)"));
        }
    } else {
        ImGui::TextUnformatted("tick: -");
    }
    ImGui::PopStyleColor();
    if (theme::mono) ImGui::PopFont();

    // Verhaeltnis Wertekasten 8 zu Protokoll 14: Das Protokoll bekommt den
    // groesseren Teil.
    const float rest = ImGui::GetContentRegionAvail().y;
    const float kasten = (rest - 30.0f * g_dpi) * 0.38f;
    const float h = kasten > 60.0f * g_dpi ? kasten : 60.0f * g_dpi;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::kTabGrund));
    if (ImGui::BeginChild("werte", ImVec2(0, h), ImGuiChildFlags_Borders)) {
        if (!g_state.daten_empfangen && g_state.spiel_erkannt && g_state.angemeldet &&
            g_state.achievements.empty() && !g_sitzung.Beschaeftigt()) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kLeise));
            ImGui::TextWrapped("%s", T("Dieses Spiel hat bei RetroAchievements keine Achievements. "
                                       "Deshalb werden keine Werte beobachtet."));
            ImGui::PopStyleColor();
        } else if (!g_state.daten_empfangen) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
            ImGui::TextWrapped("%s", T("Hier erscheinen die Werte aus dem Spielspeicher, sobald "
                                       "Frames vom Ger\xC3\xA4t ankommen."));
            ImGui::PopStyleColor();
        } else if (g_state.werte.empty()) {
            // Es kommen Frames, aber nur die Kennungs-Eintraege. Das ist der
            // Normalfall bei einem Spiel ohne Achievement-Set: Dann gibt es
            // keine Speicherstellen, die zu beobachten waeren.
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kBernstein));
            ImGui::TextWrapped("%s", T("Keine Speicherstellen beobachtet."));
            ImGui::PopStyleColor();
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImGui::ColorConvertU32ToFloat4(theme::kLeise));
            ImGui::TextWrapped("%s", T(
                "Der Hook l\xC3\xA4uft und meldet die Spielkennung, aber es wurde keine "
                "Watch-Liste installiert. Das passiert, wenn es f\xC3\xBCr dieses Spiel "
                "kein Achievement-Set gibt \xE2\x80\x94 dann ist auch nichts zu "
                "beobachten. Sobald ein Spiel mit Set l\xC3\xA4uft, stehen hier seine "
                "Speicherstellen."));
            ImGui::PopStyleColor();
        } else {
            if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
            for (const app::Watchwert& w : g_state.werte) {
                ImGui::PushStyleColor(ImGuiCol_Text,
                    ImGui::ColorConvertU32ToFloat4(theme::kSehrLeise));
                ImGui::Text("0x%08X", w.adresse);
                ImGui::PopStyleColor();
                char v[24];
                std::snprintf(v, sizeof(v), "%04X %04X", w.wert >> 16, w.wert & 0xFFFF);
                ImGui::SameLine(ImGui::GetCursorPosX() +
                                ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(v).x);
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(
                    w.geaendert ? theme::kMessing : theme::kLeise));
                ImGui::TextUnformatted(v);
                ImGui::PopStyleColor();
            }
            if (theme::mono) ImGui::PopFont();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    Luft(6.0f);
    theme::Marke(T("Log:"));
    {
        static unsigned long kopiert = 0;
        const bool frisch = kopiert != 0 && ::GetTickCount() - kopiert < 2000;
        const std::string knopf = std::string(frisch ? T("Kopiert!") : T("Log kopieren")) +
                                  "###logkopieren";
        const float b = ImGui::CalcTextSize(T("Log kopieren")).x +
                        2.0f * ImGui::GetStyle().FramePadding.x;
        ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b);
        if (ImGui::SmallButton(knopf.c_str())) { LogKopieren(); kopiert = ::GetTickCount() | 1u; }
    }

    // Das Protokoll hat in jedem Farbschema dieselben Farben und einen dunklen
    // Grund, auch im hellen Schema.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::kLogGrund));
    if (ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
        for (const app::Logzeile& z : g_state.log) {
            ImU32 f = theme::kLogNormal;
            if (z.rang == app::Rang::Gut)     f = theme::kLogGut;
            if (z.rang == app::Rang::Warnung) f = theme::kLogWarnung;
            if (z.rang == app::Rang::Wichtig) f = theme::kLogWichtig;
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(f));
            ImGui::TextWrapped("%s", z.text.c_str());
            ImGui::PopStyleColor();
        }
        if (theme::mono) ImGui::PopFont();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f)
            ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void DrawUi() {
    // Ergebnisse der Nebenlaeufer einsammeln, bevor gezeichnet wird.
    const std::string kennung_vorher = g_state.spiel_kennung;
    static bool war_verbunden = false;
    g_verbindung.Abholen(g_state);
    SuchergebnisAbholen();
    AutoVerbinden();

    // Spiel auf der Konsole neu gestartet: Stand der Achievements neu holen,
    // damit Aenderungen auf der RA-Webseite (etwa ein Zuruecksetzen) ankommen.
    if (g_state.spiel_neustart) {
        g_state.spiel_neustart = false;
        g_sitzung.NeuLaden();
    }

    // Verbindung weg: auch die Sitzung vergisst das Spiel, sonst bliebe die
    // Achievement-Liste eines Spiels stehen, das niemand mehr beobachtet.
    if (war_verbunden && !g_state.verbunden) {
        g_sitzung.SpielVergessen();
        g_state.achievements.clear();
        g_hook_wartet_seit = 0;
    }
    war_verbunden = g_state.verbunden;

    // Meldet sich ein anderes Spiel, wird sein Achievement-Set nachgeladen.
    // Kennung, Name und Pruefsumme kommen alle aus dem Disc-Kopf, den die
    // laufende Konsole gemeldet hat.
    //
    // Ausloeser ist die Pruefsumme, nicht nur die Kennung: Nach einem
    // Spielwechsel kann zuerst eine falsche Pruefsumme bei richtiger Kennung
    // kommen, die richtige gleich danach. Laeuft
    // noch eine Anfrage, kehrt SpielLadenStarten sofort zurueck; dann greift es
    // im naechsten Bild erneut.
    (void)kennung_vorher;
    if (!g_state.spiel_kennung.empty() && !g_state.spiel_md5.empty() &&
        g_state.spiel_md5 != g_sitzung.GefragteMd5())
        g_sitzung.SpielLadenStarten(g_state.spiel_kennung, g_state.spiel_name,
                                    g_state.spiel_md5, g_state.hardcore);

    // Mit Aenderungsprotokoll Bild fuer Bild, wie ein
    // Emulator. Die Stichprobe aus der Mailbox wird dann nicht ausgewertet,
    // sonst saehe die Laufzeit Bilder doppelt.
    const bool hardcore_wirksam = HardcoreLageBestimmen(g_state) == HardcoreLage::Wirksam;
    {
        std::vector<Connection::ProtBild> bilder = g_verbindung.ProtokollAbholen();
        const int eintraege = (int)g_state.werte.size() + 1;
        for (const Connection::ProtBild& b : bilder)
            g_sitzung.AuswertenBild(b.werte, b.luecke, eintraege, hardcore_wirksam);
    }
    if (g_state.prot_aktiv) {
        // nichts weiter: ausgewertet wurde oben
    } else
    // Auswerten nur bei einem NEUEN Bild des Hooks. Dieselben Werte mehrfach
    // durch die Laufzeit zu schicken wuerde Trefferzaehler verfaelschen.
    if (g_state.daten_empfangen &&
        (!g_je_ausgewertet || g_state.bildzaehler != g_zuletzt_ausgewertet)) {
        g_zuletzt_ausgewertet = g_state.bildzaehler;
        g_je_ausgewertet = true;
        g_sitzung.Auswerten(g_state.werte,
                            g_state.hook == app::State::Hook::Laeuft,
                            HardcoreLageBestimmen(g_state) == HardcoreLage::Wirksam);
    }

    // Wechsel der Hardcore-Lage einmal ins Protokoll, solange der Hook laeuft.
    {
        static HardcoreLage gemeldet = HardcoreLage::Aus;
        const HardcoreLage lage = (g_state.hook == app::State::Hook::Laeuft)
                                      ? HardcoreLageBestimmen(g_state) : HardcoreLage::Aus;
        if (lage != gemeldet) {
            gemeldet = lage;
            if (lage == HardcoreLage::Wirksam)
                g_state.Protokoll(T("Hardcore wirksam: Die Konsole meldet gesperrte "
                                    "Speicherstände."), app::Rang::Gut);
            else if (lage == HardcoreLage::NichtBestaetigt)
                g_state.Protokoll(T("Hardcore ist eingeschaltet, zählt aber erst, wenn die "
                                    "Konsole gesperrte Speicherstände meldet. Bis dahin werden "
                                    "Freischaltungen als Softcore gemeldet. Spiel einmal neu "
                                    "starten."), app::Rang::Warnung);
            else if (lage == HardcoreLage::StandGeladen)
                g_state.Protokoll(T("Seit dem Spielstart wurde ein Speicherstand geladen. "
                                    "Freischaltungen werden bis zum nächsten Spielstart als "
                                    "Softcore gemeldet."), app::Rang::Warnung);
        }
    }
    g_sitzung.Abholen(g_state);
    AnmeldungPflegen();

    for (const app::Freischaltung& f : g_state.neue_freischaltungen) {
        FreischaltungZeigen(f);
        if (g_popup_ossc && ossc::verfuegbar())
            ossc::zeigen(f.titel, f.beschreibung, f.punkte, T("Pkt"));
    }
    g_state.neue_freischaltungen.clear();
    OsscPflegen();

    // Hook automatisch nachtragen.
    //
    // Lage: Das Spiel ist erkannt und sein Achievement-Set geladen, aber es
    // kommen keine Watch-Werte -- fuer dieses Spiel steht also kein Hook in der
    // saroocfg.txt. Statt den ROM-Ordner einrichten zu lassen, traegt das
    // Werkzeug ihn selbst nach. Beim naechsten Start dieses Spiels
    // ist er aktiv. Die drei Sekunden Wartezeit verhindern, dass gleich nach
    // dem Verbinden losgeschrieben wird, bevor der erste Bericht da sein kann.
    //
    // Dasselbe, wenn der Hook zwar laeuft, die Sperre der Speicherstaende aber
    // nicht zur Hardcore-Einstellung passt: Dann geht der Hook-Satz mit der
    // richtigen Sperre noch einmal raus und wirkt beim naechsten Spielstart.
    //
    // Nur wenn der Hook noch NIE Werte geliefert hat (Unbekannt), nicht wenn er
    // gerade steht: Steht er, lädt das Spiel womöglich gerade von der CD, und
    // ein Hook-Satz jetzt ließe die SAROO mitten im Spiel auf die Karte
    // schreiben.
    const bool sperre_passt = g_state.hardcore == SaturnMeldetSperre(g_state);
    const bool hook_fehlt = g_state.hook == app::State::Hook::Unbekannt;
    const bool sperre_nachtragen = g_state.hook == app::State::Hook::Laeuft && !sperre_passt;
    // Satz aus einer aelteren Fassung, ohne die Adressen fuer Rich Presence:
    // einmal je Spiel erneuern, wirkt ab dem naechsten Start.
    static std::string g_praesenz_md5;
    const bool praesenz_fehlt = g_state.hook == app::State::Hook::Laeuft &&
        g_state.spiel_md5 != g_praesenz_md5 && g_sitzung.PraesenzFehlt(g_state.werte);
    // Wer einen Hook-Satz im RetroAchievements-Eintrag der SAROO loescht, bekommt
    // automatisch einen neuen: Alle 30 Sekunden wird es erneut versucht, solange
    // der Hook keine Werte liefert.
    static unsigned g_hook_zuletzt = 0;
    const unsigned jetzt_ms = (unsigned)::GetTickCount();
    const bool abstand_ok = (g_hook_zuletzt == 0) || (jetzt_ms - g_hook_zuletzt >= 30000);
    if (g_state.verbunden && g_state.spiel_erkannt &&
        !g_state.achievements.empty() &&
        (hook_fehlt || sperre_nachtragen || praesenz_fehlt) && !g_einrichtung.BibLaeuft() &&
        !g_sitzung.Beschaeftigt() && abstand_ok) {
        const unsigned jetzt = jetzt_ms;
        if (g_hook_wartet_seit == 0) g_hook_wartet_seit = jetzt;
        else if (jetzt - g_hook_wartet_seit >= 3000) {
            g_hook_zuletzt = jetzt;
            if (praesenz_fehlt) g_praesenz_md5 = g_state.spiel_md5;
            // Die innere Sperre in HookNachtragen() ebenfalls loesen, sonst
            // bleibt der erneute Versuch wirkungslos.
            g_sitzung.HookNachtragenErlauben();
            // Erste Wahl: die SAROO schreibt selbst. Nur wenn die Verbindung
            // steht, sonst kommt nichts an und es geht über die Karte am PC.
            g_sitzung.HookNachtragen(
                [](const std::string& kennung, const std::string& inhalt) {
                    if (!g_verbindung.Laeuft()) return false;
                    g_verbindung.HookSenden(kennung, inhalt);
                    return true;
                },
                g_state.hardcore);
        }
    } else {
        g_hook_wartet_seit = 0;
    }

    // Vorgemerkte Hooks schreiben, sobald die Karte wieder am PC steckt.
    // Alle drei Sekunden nachsehen reicht; haeufiger waere nur Plattenzugriff
    // ohne Nutzen.
    if (g_sitzung.WartendeHooks() > 0) {
        const unsigned jetzt = (unsigned)::GetTickCount();
        if (jetzt - g_karte_geprueft >= 3000) {
            g_karte_geprueft = jetzt;
            g_sitzung.HooksNachreichen();
        }
    }

    // Ist die Freischalt-Karte im Werkzeug gewaehlt, bleibt unten ihr Streifen
    // frei. Siehe ZeichneFensterKarte.
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float streifen = g_karte_im_werkzeug ? kStreifen * g_dpi : 0.0f;
    if (streifen > 0.0f)
        ImGui::GetBackgroundDrawList()->AddRectFilled(
            ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - streifen),
            ImVec2(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y),
            IM_COL32(0, 0, 0, 255));
    const float hoehe_innen = std::max(vp->WorkSize.y - streifen, 200.0f);
    // In einem schmalen Fenster teilen sich beide den Platz.
    const float liste = g_liste_offen
        ? std::min(kListeBreite * g_dpi, vp->WorkSize.x * 0.5f) : 0.0f;
    const float breite_innen = vp->WorkSize.x - liste;
    ZeichneListeAmRand(vp->WorkPos, liste, hoehe_innen);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + liste, vp->WorkPos.y));
    ImGui::SetNextWindowSize(ImVec2(breite_innen, hoehe_innen));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * g_dpi, 0.0f));
    ImGui::Begin("##haupt", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                 ImGuiWindowFlags_MenuBar);

    static bool erst = true;
    #define SCHRITT(x) do { if (erst) Log("  -> " #x); x; } while (0)

    // Menueleiste oben links, wie in mega-raw. Die Dialoge werden ausserhalb
    // der Leiste geoeffnet, damit ihre Kennungen nicht vom Menue abhaengen.
    bool optionen_auf = false, kofi_auf = false;
    SCHRITT(ZeichneMenue(&optionen_auf, &kofi_auf));
    SCHRITT(ZeichneGriff());
    SCHRITT(ZeichneOptionen(optionen_auf));
    SCHRITT(ZeichneKofi(kofi_auf));
    SCHRITT(ZeichneUpdate());
    SCHRITT(ZeichneNachricht());
    g_einrichtung.UsbPflegen(g_state, g_verbindung);
    g_einrichtung.BibPflegen(g_verbindung, g_sitzung.Client(), g_state.hardcore);
    SCHRITT(ZeichneAssistent());

    // Reihenfolge nach der tatsaechlichen Arbeitsfolge: anmelden, Karte
    // einrichten, dann verbinden, dann laeuft das Spiel.
    SCHRITT(ZeichneKopf());
    SCHRITT(ZeichneAnmeldung());
    SCHRITT(ZeichneEinrichtung());
    SCHRITT(ZeichneVerbindung());
    SCHRITT(ZeichneSpiel());
    SCHRITT(ZeichneSpeicherstaende());

    Luft(12.0f);
    // Unten sollen Achievement-Liste und Protokoll mindestens 330 Punkte
    // bekommen; reicht die Hoehe dafuer nicht, waechst das Fenster.
    FensterWachsen(ImGui::GetCursorPosY() + 330.0f * g_dpi + streifen);
    float rest = ImGui::GetContentRegionAvail().y - 8.0f * g_dpi;
    if (rest < 120.0f * g_dpi) rest = 120.0f * g_dpi;

    if (ImGui::BeginTable("unten", 2,
            ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
            ImGuiTableFlags_SizingStretchProp, ImVec2(0.0f, rest))) {
        // Haelfte/Haelfte.
        ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("r", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableNextRow();

        const float innen = rest - 12.0f * g_dpi;

        ImGui::TableSetColumnIndex(0);
        if (ImGui::BeginChild("links", ImVec2(0.0f, innen))) SCHRITT(ZeichneAchievements());
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(1);
        ImGui::Indent(14.0f * g_dpi);
        if (ImGui::BeginChild("rechts", ImVec2(0.0f, innen))) SCHRITT(ZeichneWerteUndLog());
        ImGui::EndChild();
        ImGui::Unindent(14.0f * g_dpi);

        ImGui::EndTable();
    }

    if (erst) Log("  -> alles gezeichnet");
    erst = false;
    #undef SCHRITT

    ImGui::End();
    ImGui::PopStyleVar();

    g_einrichtung.Zeichnen(g_state, g_sitzung.Client(),
                           g_sitzung.IndexVeraenderlich(), g_dpi);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    const int helfer = direktupdate::HelferStart();
    if (helfer >= 0) return helfer;
    if (direktupdate::Zurueckgerollt()) g_update_art = UpdateArt::Gescheitert;
    // Nur eine Instanz. Zwei offene Fenster konkurrieren um denselben
    // Anschluss, und dann ist unklar, welches was anzeigt. Ein
    // zweiter Start holt das laufende Fenster nach vorn und endet.
    const HANDLE einzeln = ::CreateMutexW(nullptr, TRUE, L"RawTurnEinzelneInstanz");
    if (einzeln && ::GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND vorhanden = ::FindWindowW(L"SaturnRaMonitor", nullptr)) {
            if (::IsIconic(vorhanden)) ::ShowWindow(vorhanden, SW_RESTORE);
            ::SetForegroundWindow(vorhanden);
        }
        ::CloseHandle(einzeln);
        return 0;
    }

    LogOeffnen();
    ::SetUnhandledExceptionFilter(AufAbsturz);
    Log("start");
    {
        // Sprache so frueh wie moeglich: Schon die erste Fehlermeldung soll in
        // der gewaehlten Sprache erscheinen.
        core::Einstellungen e;
        e.Laden();
        i18n::SpracheSetzen(e.sprache.empty() ? WindowsSprache()
                                              : i18n::AusKennung(e.sprache.c_str()));
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
    // Katze als Programmsymbol, Ressource 1 aus app.rc. Gross fuer Alt+Tab und
    // Taskleiste, klein fuer die Titelleiste.
    wc.hIcon = (HICON)::LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   ::GetSystemMetrics(SM_CXICON),
                                   ::GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)::LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     ::GetSystemMetrics(SM_CXSMICON),
                                     ::GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpszClassName = L"SaturnRaMonitor";
    ::RegisterClassExW(&wc);

    // Fenstertitel wie in mega-raw: Name und Build-Nummer.
    wchar_t titel[64];
    std::swprintf(titel, 64, L"RAW-TURN %hs (Build %d)", buildinfo::kVersion, buildinfo::kBuild);

    // 870 statt 810 hoch: Menueleiste und Portrait kosten rund 60 Pixel, die
    // sonst unten bei Achievements und Protokoll fehlen wuerden.
    HWND hwnd = ::CreateWindowW(wc.lpszClassName, titel,
                                WS_OVERLAPPEDWINDOW, 100, 40, 880, 870,
                                nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    g_fenster = hwnd;

    if (!CreateGlContext(hwnd)) {
        if (!direktupdate::StartPruefung())
            ::MessageBoxA(nullptr, T("OpenGL-Kontext konnte nicht angelegt werden."),
                      "RAW-TURN", MB_ICONERROR);
        ::DestroyWindow(hwnd);
        return 1;
    }

    {
        const char* ver = (const char*)::glGetString(GL_VERSION);
        const char* ren = (const char*)::glGetString(GL_RENDERER);
        char t[256];
        std::snprintf(t, sizeof(t), "opengl %s / %s",
                      ver ? ver : "(nichts)", ren ? ren : "(nichts)");
        Log(t);
    }

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);
    Log("fenster und opengl stehen");

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    Log("imgui-kontext angelegt");

    g_dpi = (float)::GetDpiForWindow(hwnd) / 96.0f;
    if (g_dpi < 0.5f || g_dpi > 4.0f) g_dpi = 1.0f;

    {
        // Zuletzt gewaehltes Farbschema. Apply() setzt es dann mit.
        core::Einstellungen e;
        e.Laden();
        theme::StilSetzen(theme::StilAusKennung(e.stil.c_str()));
        g_karte_im_werkzeug = e.anzeige == "werkzeug";
        g_popup_ossc = e.popup_ossc == "1";
        g_liste_offen = e.liste == "1";
    }

    // Startgroesse 880 x 860 logische Punkte, mit Freischalt-Karte im Werkzeug
    // plus deren Streifen, hoechstens so viel, wie der Arbeitsbereich des
    // Bildschirms hergibt. Kommt Inhalt dazu, waechst das Fenster mit, siehe
    // FensterWachsen.
    {
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            const RECT& a = mi.rcWork;
            const float streifen = g_karte_im_werkzeug ? kStreifen : 0.0f;
            int b = (int)((880.0f + (g_liste_offen ? kListeBreite : 0.0f)) * g_dpi), h = (int)((860.0f + streifen) * g_dpi);
            if (b > a.right - a.left)  b = a.right - a.left;
            if (h > a.bottom - a.top)  h = a.bottom - a.top;
            if (g_liste_offen) g_liste_gewachsen = std::max(0, b - (int)(880.0f * g_dpi));
            const int x = a.left + ((a.right - a.left) - b) / 2;
            ::SetWindowPos(hwnd, nullptr, x, a.top, b, h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    theme::Apply(g_dpi);
    Log("schriften und farben gesetzt");
    UpdatePruefen();
    NachrichtHolen();

    ImGui_ImplWin32_InitForOpenGL(hwnd);
    ImGui_ImplOpenGL2_Init();
    Log("anbindungen bereit");
    LogoHochladen();
    Log(g_logo ? "logo hochgeladen" : "logo fehlt");

    // Erste Protokollzeilen: Build-Kennung und Zahl der eingerichteten Spiele.
    {
        char t[160];
        std::snprintf(t, sizeof(t), "RAW-TURN \xE2\x80\x94 %s", buildinfo::string());
        g_state.Protokoll(t, app::Rang::Wichtig);
    }
    {
        char t[220];
        std::snprintf(t, sizeof(t),
            T("Zuletzt eingerichtet: %d Spiel(e). Erkannt wird trotzdem aus dem "
              "laufenden Spiel, nicht aus dieser Liste."),
            (int)g_sitzung.Index().Anzahl());
        g_state.Protokoll(t);
    }
    AnmeldungLaden();

    bool erstes_bild = true;
    bool running = true;
    while (running) {
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (erstes_bild) Log("erstes bild beginnt");
        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        DrawUi();
        ZeichneFensterKarte();
        ImGui::Render();
        if (erstes_bild) { Log("erstes bild gezeichnet"); erstes_bild = false; }

        const ImVec4 g = ImGui::ColorConvertU32ToFloat4(theme::kGrund);
        ::glClearColor(g.x, g.y, g.z, 1.0f);
        ::glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        ::SwapBuffers(g_dc);
        direktupdate::StartBestaetigen();
        direktupdate::Aufraeumen();
    }

    Log("beenden");
    g_verbindung.Beenden();
    g_sitzung.Beenden();
    if (g_suchthread.joinable()) g_suchthread.join();
    popup::Beenden();
    ossc::beenden();
    badges::Beenden();
    if (g_logo) ::glDeleteTextures(1, &g_logo);
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    DestroyGlContext(hwnd);
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, inst);
    direktupdate::Aufraeumen(true);
    Log("sauber beendet");
    LogSchliessen();
    return 0;
}
