#include "setup_window.h"

#include <cstdio>
#include <cstring>

#include <windows.h>    // GetTickCount fuer die Restzeit im Fortschrittsbalken

#include "core/dialoge.h"
#include "core/i18n.h"
#include "imgui.h"
#include "theme.h"

namespace {
// Uebersetztes Format mit Werten fuellen.
std::string Fmt(const char* de_format, int a, int b = 0) {
    char t[256];
    std::snprintf(t, sizeof(t), T(de_format), a, b);
    return t;
}
}  // namespace

SetupWindow::~SetupWindow() { Beenden(); }

void SetupWindow::Beenden() {
    bib_halt_ = true;
    if (thread_.joinable()) thread_.join();
}

void SetupWindow::Oeffnen(const std::string& vorschlag) {
    offen_ = true;
    if (rom_ordner_[0] == '\0' && !vorschlag.empty())
        std::snprintf(rom_ordner_, sizeof(rom_ordner_), "%s", vorschlag.c_str());
    if (karte_[0] == '\0' && !vorschlag.empty()) {
        const std::string w = core::SdWurzelFinden(vorschlag);
        std::snprintf(karte_, sizeof(karte_), "%s", w.c_str());
    }
    if (!arbeitet_.load()) {
        std::lock_guard<std::mutex> g(sperre_);
        fw_ = core::FirmwarePruefen(karte_);
    }
}

void SetupWindow::FirmwareStarten(bool zurueck) {
    if (arbeitet_.load()) return;
    const std::string wurzel = karte_;
    arbeitet_ = true;
    gesamt_ = 0;
    {
        std::lock_guard<std::mutex> g(sperre_);
        fw_fertig_ = false;
        status_ = zurueck ? T("Stelle die Original-Firmware wieder her…")
                          : T("Patche die Firmware…");
    }
    if (thread_.joinable()) thread_.join();
    thread_ = std::thread([this, wurzel, zurueck]() {
        std::vector<std::string> log;
        std::string fehler;
        const bool ok = zurueck ? core::FirmwareZurueck(wurzel, &log, &fehler)
                                : core::FirmwarePatchen(wurzel, &log, &fehler);
        std::lock_guard<std::mutex> g(sperre_);
        for (const std::string& z : log) ausgabe_.push_back({z, app::Rang::Normal});
        if (ok) {
            status_ = zurueck ? T("Original-Firmware liegt auf der Karte.")
                              : T("Firmware gepatcht.");
            ausgabe_.push_back({status_, app::Rang::Gut});
            fw_fertig_ = true;
        } else {
            status_ = T("Fehler: ") + fehler;
            ausgabe_.push_back({status_, app::Rang::Warnung});
        }
        fw_ = core::FirmwarePruefen(wurzel);
        arbeitet_ = false;
    });
}

// Laufwerke nach einer SAROO-Karte absuchen, alle zwei Sekunden, solange keine
// gewaehlt ist. Nur bei genau einem Treffer wird sie uebernommen.
void SetupWindow::KarteSuchen() {
    if (arbeitet_.load()) return;
    {
        std::lock_guard<std::mutex> g(sperre_);
        if (fw_.karte) return;
    }
    const unsigned long jetzt = ::GetTickCount();
    if (karte_gesucht_ != 0 && jetzt - karte_gesucht_ < 2000) return;
    karte_gesucht_ = jetzt | 1u;

    char windows[MAX_PATH] = {};
    ::GetWindowsDirectoryA(windows, MAX_PATH);
    // Leere Kartenleser sollen kein Systemfenster ausloesen.
    const UINT vorher = ::SetErrorMode(SEM_FAILCRITICALERRORS);
    const DWORD laufwerke = ::GetLogicalDrives();
    // Wechseldatentraeger gehen vor: Ein Ordner SAROO auf einer Festplatte ist
    // eher eine Kopie als die Karte.
    std::string treffer;
    int anzahl = 0;
    bool wechsel = false;
    for (int i = 0; i < 26; ++i) {
        if (!(laufwerke & (1u << i))) continue;
        const std::string w = std::string(1, (char)('A' + i)) + ":\\";
        const UINT art = ::GetDriveTypeA(w.c_str());
        if (art != DRIVE_REMOVABLE && art != DRIVE_FIXED) continue;
        if (windows[0] == w[0]) continue;
        if (::GetFileAttributesA((w + "SAROO\\mcuapp.bin").c_str()) == INVALID_FILE_ATTRIBUTES &&
            ::GetFileAttributesA((w + "SAROO\\ssfirm.bin").c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        const bool raus = art == DRIVE_REMOVABLE;
        if (wechsel && !raus) continue;
        if (raus && !wechsel) { wechsel = true; anzahl = 0; }
        treffer = w;
        ++anzahl;
    }
    ::SetErrorMode(vorher);
    if (anzahl != 1) return;
    std::snprintf(karte_, sizeof(karte_), "%s", treffer.c_str());
    std::lock_guard<std::mutex> g(sperre_);
    fw_ = core::FirmwarePruefen(karte_);
}

void SetupWindow::FirmwareTeil(float dpi) {
    KarteSuchen();
    FirmwareZeichnen(dpi);
    std::lock_guard<std::mutex> g(sperre_);
    if (!status_.empty()) ImGui::TextWrapped("%s", status_.c_str());
}

bool SetupWindow::FirmwareGepatcht() {
    std::lock_guard<std::mutex> g(sperre_);
    if (!fw_.karte) return false;
    for (const core::FwTeilStand& t : fw_.teile)
        if (t.lage != core::FwLage::RawTurn) return false;
    return true;
}

void SetupWindow::UsbStarten(bool original) {
    if (arbeitet_.load() || UsbLaeuft()) return;
    usb_zurueck_ = original;
    usb_original_da_ = false;
    arbeitet_ = true;
    gesamt_ = 0;
    usb_ = Usb::Erzeugen;
    {
        std::lock_guard<std::mutex> g(sperre_);
        usb_erzeugt_ = 0;
        status_.clear();
    }
    if (thread_.joinable()) thread_.join();
    thread_ = std::thread([this, original]() {
        std::vector<std::string> log;
        std::string dateien[core::kFwTeile], fehler;
        const bool ok = core::FirmwareErzeugen(dateien, &log, &fehler, original);
        std::lock_guard<std::mutex> g(sperre_);
        for (const std::string& z : log) ausgabe_.push_back({z, app::Rang::Normal});
        if (!ok) ausgabe_.push_back({T("Fehler: ") + fehler, app::Rang::Warnung});
        for (int i = 0; i < core::kFwTeile; ++i) usb_dateien_[i] = dateien[i];
        usb_erzeugt_ = ok ? 1 : -1;
        arbeitet_ = false;
    });
}

void SetupWindow::UsbPflegen(const app::State& state, Connection& verbindung) {
    const app::State::Firmware& f = state.firmware;
    usb_im_spiel_ = state.geraet == app::State::Geraet::HookLaeuft;
    using Lage = app::State::Firmware::Lage;
    bib_im_spiel_ = state.firmware.lage == Lage::Spiel ||
                    (state.firmware.lage == Lage::Unbekannt && usb_im_spiel_);
    usb_da_ = state.verbunden && (f.ra_patch || usb_im_spiel_ ||
                                  state.geraet == app::State::Geraet::HookSteht);
    // Beim Spielstart nennt die Firmware nur das Datum, beim Einschalten auch
    // die Uhrzeit. Ein Anfangsstueck reicht deshalb.
    usb_aktuell_ = !f.ra_bau.empty() &&
                   std::strncmp(core::kFwBau, f.ra_bau.c_str(), f.ra_bau.size()) == 0;
    usb_verbunden_ = state.verbunden;
    usb_offiziell_ = state.verbunden && !usb_da_ && f.ohne_ra;
    usb_prozent_ = verbindung.DateiFortschritt();
    if (usb_ == Usb::Fertig) {
        const bool neustart = f.starts != usb_starts_;
        if (usb_zurueck_) {
            if (neustart && usb_offiziell_) {
                usb_ = Usb::Aus;
                usb_original_da_ = true;
            } else if (neustart && usb_da_ && usb_aktuell_ && !f.ra_bau.empty()) {
                usb_ = Usb::Fehler;      // neu eingeschaltet, aber immer noch RAW-TURN
            }
        } else if (usb_da_ && usb_aktuell_ && (neustart || usb_war_offiziell_)) {
            usb_ = Usb::Aus;         // neu eingeschaltet, laeuft
            usb_neu_ = true;
        } else if (neustart && usb_offiziell_) {
            usb_ = Usb::Fehler;      // neu eingeschaltet, aber immer noch die offizielle
        }
    }
    if (!UsbLaeuft()) return;
    if (usb_ == Usb::Erzeugen) {
        usb_meldung_.clear();
        usb_neu_ = false;
        usb_war_offiziell_ = false;
    }

    const auto senden = [&](int teil, const char* ziel, Usb naechster) {
        std::string quelle, fehler;
        {
            std::lock_guard<std::mutex> g(sperre_);
            quelle = usb_dateien_[teil];
        }
        if (verbindung.DateiSenden(quelle, ziel, &fehler)) {
            usb_ = naechster;
            return;
        }
        std::lock_guard<std::mutex> g(sperre_);
        ausgabe_.push_back({fehler, app::Rang::Warnung});
        usb_ = Usb::Fehler;
    };

    if (usb_ == Usb::Erzeugen) {
        int stand;
        {
            std::lock_guard<std::mutex> g(sperre_);
            stand = usb_erzeugt_;
        }
        if (stand < 0) usb_ = Usb::Fehler;
        else if (stand > 0 && usb_offiziell_) {
            std::string s, m, fehler;
            {
                std::lock_guard<std::mutex> g(sperre_);
                m = usb_dateien_[0];
                s = usb_dateien_[1];
            }
            usb_war_offiziell_ = true;
            if (verbindung.ShellAufspielen(s, m, &fehler)) {
                usb_ = Usb::Shell;
            } else {
                usb_ = Usb::Fehler;
                std::lock_guard<std::mutex> g(sperre_);
                ausgabe_.push_back({fehler, app::Rang::Warnung});
            }
        } else if (stand > 0) senden(1, "/SAROO/ssfirm.bin", Usb::Ssfirm);
        return;
    }
    if (!state.verbunden || verbindung.DateiErgebnis() < 0) {
        if (usb_ == Usb::Shell) usb_meldung_ = verbindung.ShellMeldung();
        usb_ = Usb::Fehler;
        return;
    }
    if (verbindung.DateiSendeLaeuft() || verbindung.DateiErgebnis() == 0) return;
    if (usb_ == Usb::Ssfirm) senden(0, "/SAROO/mcuapp.bin", Usb::Mcuapp);
    else {
        usb_ = Usb::Fertig;
        usb_starts_ = f.starts;
    }
}

void SetupWindow::UsbZeichnen(float dpi) {
    if (usb_ == Usb::Fertig) {
        theme::Zustand(theme::kSalbei, T("Firmware erfolgreich übertragen."));
        theme::ZustandFehlt(T("Schalte die Saturn jetzt einmal aus und wieder ein."));
        return;
    }
    if (usb_original_da_ && usb_offiziell_)
        theme::Zustand(theme::kSalbei, T("Fertig. Auf der SAROO läuft wieder die Original-Firmware."));
    if (usb_neu_ && usb_da_ && usb_aktuell_) {
        theme::Zustand(theme::kSalbei, T("Geschafft! Die RAW-TURN-Firmware läuft auf der SAROO."));
        return;
    }
    if (usb_da_)
        theme::Zustand(theme::kSalbei, usb_aktuell_
            ? T("Die RAW-TURN-Firmware läuft schon auf der SAROO und ist aktuell.")
            : T("Die RAW-TURN-Firmware läuft schon auf der SAROO."));
    else if (usb_offiziell_) {
        if (!usb_original_da_) theme::SarooOhneFirmware();
    } else
        theme::Zustand(theme::kBernstein, usb_verbunden_
            ? T("USB-Adapter gefunden, warte auf die SAROO…") : T("Suche den USB-Adapter…"));
    const bool erkannt = usb_da_ || usb_offiziell_;
    if (usb_verbunden_ && !erkannt)
        ImGui::TextWrapped("%s", T("Ist die Saturn aus, schalte sie ein. Läuft sie schon, schalte sie einmal aus und wieder ein."));
    else
        ImGui::TextWrapped("%s", T("Die SD-Karte kann in der SAROO bleiben."));
    ImGui::Spacing();
    if (UsbLaeuft()) {
        const float anteil = usb_ == Usb::Erzeugen ? 0.0f : usb_ == Usb::Shell ? (float)usb_prozent_ / 100.0f
            : ((usb_ == Usb::Mcuapp ? 100.0f : 0.0f) + (float)usb_prozent_) / 200.0f;
        char t[16];
        std::snprintf(t, sizeof(t), "%d%%", (int)(anteil * 100.0f));
        ImGui::ProgressBar(anteil, ImVec2(-1.0f, 18.0f * dpi), t);
        ImGui::TextWrapped("%s", T("Firmware wird übertragen. Saturn nicht ausschalten."));
        return;
    }
    if (erkannt) ImGui::TextWrapped("%s", T("Die Saturn muss im SAROO-Menü stehen."));
    ImGui::BeginDisabled(usb_im_spiel_ || arbeitet_.load() || !(usb_da_ || usb_offiziell_));
    if (usb_aktuell_ ? ImGui::Button(T("Firmware über USB aufspielen"))
                     : theme::Hauptknopf(T("Firmware über USB aufspielen"))) UsbStarten();
    ImGui::EndDisabled();
    if (theme::kursiv) ImGui::PushFont(theme::kursiv, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kLeise));
    const char* hinweis = T("(Die Original-Firmware lässt sich jederzeit in den Optionen wiederherstellen.)");
    const float rest = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(hinweis).x;
    if (rest > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + rest * 0.5f);
    ImGui::TextWrapped("%s", hinweis);
    ImGui::PopStyleColor();
    if (theme::kursiv) ImGui::PopFont();
    if (usb_im_spiel_)
        ImGui::TextDisabled("%s", T("Dafür das Spiel verlassen und ins SAROO-Menü wechseln."));
    else if (usb_ == Usb::Fehler)
        ImGui::TextWrapped("%s", usb_meldung_.empty()
            ? T("Die Übertragung hat nicht geklappt. Details stehen im Protokoll.") : usb_meldung_.c_str());
}

void SetupWindow::BibPflegen(Connection& verbindung, const core::RaClient& client, bool sperre) {
    if (!BibLaeuft()) return;
    if (!verbindung.Laeuft()) {
        bib_halt_ = true;
        if (bib_ == Bib::Fragen && !bib_gefragt_.load()) return;   // Nebenlaeufer erst auslaufen lassen
        bib_ = Bib::Fehler;
        bib_text_ = T("Die Spiele ließen sich nicht lesen. Stelle die Saturn ins SAROO-Menü und versuche es noch einmal.");
        return;
    }
    if (bib_ == Bib::Start) {
        if (!verbindung.BibliothekStarten()) return;
        bib_ = Bib::Lesen;
        bib_i_ = bib_n_ = 0;
        return;
    }
    if (bib_ == Bib::Lesen) {
        if (bib_stopp_) verbindung.BibliothekAbbrechen();
        bib_i_ = verbindung.BibliothekGelesen();
        bib_n_ = verbindung.BibliothekGesamt();
        const int e = verbindung.BibliothekErgebnis();
        if (e == 0) return;
        std::vector<std::string> unlesbar;
        std::string fehler;
        std::vector<core::ShellSpiel> spiele = verbindung.BibliothekAbholen(&unlesbar, &fehler);
        if (bib_stopp_) { bib_ = Bib::Aus; return; }
        if (e < 0) {
            bib_ = Bib::Fehler;
            bib_text_ = fehler;
            return;
        }
        bib_fehlt_ = (int)unlesbar.size();
        bib_grund_.clear();
        for (const std::string& n : unlesbar)
            bib_grund_.push_back(n + ": " + T("Die SAROO konnte das Spiel nicht lesen. Prüfe, ob es sich auf der Saturn starten lässt."));
        bib_ohne_ = 0;
        bib_saetze_.clear();
        bib_gefragt_ = false;
        bib_halt_ = false;
        fortschritt_ = 0;
        gesamt_ = (int)spiele.size();
        arbeitet_ = true;
        if (thread_.joinable()) thread_.join();
        // Eigene Kopie: Der Zugang im Hauptfenster kann sich aendern.
        core::RaClient konto = client;
        thread_ = std::thread([this, spiele, konto, sperre]() mutable {
            for (const core::ShellSpiel& s : spiele) {
                if (bib_halt_.load()) break;
                uint32_t id = 0;
                std::string f;
                core::RaSpiel spiel;
                // Sagt der Server "zu viele Anfragen", wird gewartet und dasselbe
                // Spiel noch einmal gefragt.
                bool erkannt = false, geladen = false;
                for (int v = 0; v < 4 && !bib_halt_.load(); ++v) {
                    f.clear();
                    if (!erkannt) erkannt = konto.SpielAusHash(s.md5, &id, &f);
                    if (erkannt && id != 0) geladen = konto.SpielLaden(id, s.md5, &spiel, &f);
                    if (f != T("Anfragelimit erreicht, später erneut versuchen.")) break;
                    for (int w = 0; w < 300 && !bib_halt_.load(); ++w) ::Sleep(100);
                }
                if (bib_halt_.load()) break;
                if (!erkannt) {
                    if (f.empty()) ++bib_ohne_;
                    else { ++bib_fehlt_; bib_grund_.push_back(s.ordner + ": " + f); }
                } else if (id == 0) {
                    ++bib_ohne_;
                } else if (!geladen) {
                    ++bib_fehlt_;
                    bib_grund_.push_back(s.ordner + ": " + f);
                } else if (spiel.achievements.empty()) {
                    ++bib_ohne_;
                } else {
                    const core::SetupErgebnis e = core::HookFuerSpiel(
                        s.kennung, spiel.titel.empty() ? s.titel : spiel.titel, s.md5, id,
                        spiel.achievements, sperre, spiel.praesenz);
                    if (e.installierbar) bib_saetze_.push_back({s.kennung, core::HookDateiInhalt(e), s.ordner});
                    else {
                        ++bib_fehlt_;
                        bib_grund_.push_back(s.ordner + ": " + (e.hinweis.empty() ? std::string(T(e.status.c_str())) : e.hinweis));
                    }
                }
                ++fortschritt_;
                ::Sleep(500);            // RetroAchievements nicht ueberrennen
            }
            arbeitet_ = false;
            bib_gefragt_ = true;
        });
        bib_ = Bib::Fragen;
        bib_i_ = bib_n_ = 0;
        return;
    }
    if (bib_ == Bib::Fragen) {
        if (bib_stopp_) bib_halt_ = true;
        bib_i_ = fortschritt_.load();
        bib_n_ = gesamt_.load();
        if (!bib_gefragt_.load()) return;
        if (bib_stopp_) { bib_ = Bib::Aus; return; }
        bib_ = Bib::Senden;
        bib_i_ = bib_n_ = 0;
        bib_nr_ = 0;
        bib_versuch_ = 0;
        bib_gut_ = 0;
        return;
    }
    // Senden: ein Satz nach dem anderen, weiter erst nach "ra: hook saved".
    bib_i_ = (int)bib_nr_;
    bib_n_ = (int)bib_saetze_.size();
    if (bib_versuch_ > 0) {
        const bool da = verbindung.HookGespeichert() != bib_gespeichert_;
        const bool nein = verbindung.HookAbgelehnt() != bib_abgelehnt_;
        // Ein Satz ist sonst nach rund 0,2 s auf der Karte.
        if (!da && !nein && ::GetTickCount() - bib_seit_ < 1500) return;
        if (da) ++bib_gut_;
        else if (bib_versuch_ < 6) {
            ++bib_versuch_;
            bib_abgelehnt_ = verbindung.HookAbgelehnt();
            bib_seit_ = ::GetTickCount();
            verbindung.HookSerie(bib_saetze_[bib_nr_].kennung, bib_saetze_[bib_nr_].inhalt);
            return;
        } else {
            ++bib_fehlt_;
            bib_grund_.push_back(bib_saetze_[bib_nr_].name + ": " + T("Die SAROO hat das Speichern nicht bestätigt."));
        }
        ++bib_nr_;
        bib_versuch_ = 0;
        bib_seit_ = ::GetTickCount();
    }
    // Die SAROO kurz zur Ruhe kommen lassen, sonst geht der naechste Satz verloren.
    if (bib_nr_ > 0 && bib_nr_ < bib_saetze_.size() && !bib_stopp_ && ::GetTickCount() - bib_seit_ < 100) return;
    if (bib_stopp_ || bib_nr_ >= bib_saetze_.size()) {
        bib_ = Bib::Fertig;
        bib_text_ = Fmt("Fertig: %d Spiele vorbereitet, %d ohne Achievements.", bib_gut_, bib_ohne_.load());
        if (bib_fehlt_.load() > 0)
            bib_text_ += " " + Fmt("%d ließen sich nicht vorbereiten.", bib_fehlt_.load());
        std::lock_guard<std::mutex> g(sperre_);
        ausgabe_.push_back({bib_text_, app::Rang::Gut});
        verbindung.Notiz(bib_text_);
        for (const std::string& g : bib_grund_) {
            ausgabe_.push_back({g, app::Rang::Warnung});
            verbindung.Notiz(g);
        }
        return;
    }
    bib_gespeichert_ = verbindung.HookGespeichert();
    bib_abgelehnt_ = verbindung.HookAbgelehnt();
    bib_versuch_ = 1;
    bib_seit_ = ::GetTickCount();
    verbindung.HookSerie(bib_saetze_[bib_nr_].kennung, bib_saetze_[bib_nr_].inhalt);
}

void SetupWindow::BibZeichnen(float dpi, bool angemeldet) {
    if (!usb_da_ && !BibLaeuft()) return;
    if (BibLaeuft()) {
        // Lesen, abfragen und schreiben sind fuer den Nutzer eine Einrichtung:
        // ein Balken, der nur vorwaerts geht.
        const float teil = bib_n_ > 0 ? (float)bib_i_ / (float)bib_n_ : 0.0f;
        const float jetzt = bib_ == Bib::Senden ? 0.6f + 0.4f * teil
                          : bib_ == Bib::Fragen ? 0.2f + 0.4f * teil : 0.2f * teil;
        if (bib_ == Bib::Start) bib_anteil_ = 0.0f;
        else if (jetzt > bib_anteil_) bib_anteil_ = jetzt;
        ImGui::TextWrapped(T("Spiele werden vorbereitet: %d %%"), (int)(bib_anteil_ * 100.0f));
        ImGui::ProgressBar(bib_anteil_,
                           ImVec2(-1.0f, 18.0f * dpi), "");
        ImGui::TextWrapped("%s", T("Die Saturn so lange nicht bedienen und nicht ausschalten."));
        ImGui::BeginDisabled(bib_stopp_);
        if (ImGui::Button((std::string(T("Abbrechen")) + "###bibstopp").c_str())) bib_stopp_ = true;
        ImGui::EndDisabled();
        return;
    }
    if (!BibFertig()) {
        ImGui::TextWrapped("%s", T("RAW-TURN kann alle Spiele auf der SD-Karte auf einmal vorbereiten. "
                                   "Dann zählen die Achievements schon beim ersten Start. "
                                   "Das dauert einige Minuten."));
        ImGui::TextWrapped("%s", T("Deine Spiele (ROMs) und Spielstände werden dabei nicht verändert. RAW-TURN legt nur kleine eigene Dateien auf der Karte ab."));
    }
    if (!angemeldet)
        ImGui::TextWrapped("%s", T("Melde dich dafür zuerst bei RetroAchievements an."));
    else if (bib_im_spiel_)
        theme::ZustandFehlt(T("Gerade läuft ein Spiel. Geh auf der Saturn zurück ins SAROO-Menü."));
    else
        ImGui::TextWrapped("%s", T("Die Saturn muss im SAROO-Menü stehen."));
    ImGui::BeginDisabled(!angemeldet || bib_im_spiel_ || arbeitet_.load() || UsbLaeuft() || UsbFertig());
    const std::string alle = std::string(T("Alle Spiele über USB vorbereiten")) + "###bib";
    if (BibFertig() ? ImGui::Button(alle.c_str()) : theme::Hauptknopf(alle.c_str())) {
        bib_ = Bib::Start;
        bib_stopp_ = false;
        bib_text_.clear();
        bib_i_ = bib_n_ = 0;
    }
    ImGui::EndDisabled();
    if (bib_ == Bib::Fertig) {
        theme::Zustand(theme::kSalbei, bib_text_.c_str());
        if (!bib_grund_.empty()) {
            ImGui::BeginChild("##bibgrund", ImVec2(-1.0f, 160.0f * dpi), ImGuiChildFlags_Borders);
            for (const std::string& g : bib_grund_) ImGui::TextWrapped("%s", g.c_str());
            ImGui::EndChild();
        }
    }
    else if (bib_ == Bib::Fehler) ImGui::TextWrapped("%s", bib_text_.c_str());
}

// Rueckweg zur offiziellen Firmware. Er braucht die RAW-TURN-Firmware auf der
// SAROO, denn sie nimmt die Dateien an und prueft Laenge und Pruefsumme.
void SetupWindow::OriginalTeil(float dpi) {
    if (usb_zurueck_ && (UsbLaeuft() || UsbFertig())) {
        UsbZeichnen(dpi);
        return;
    }
    const std::string titel = std::string(T("Zurück zur Original-Firmware")) + "###original";
    if (!ImGui::CollapsingHeader(titel.c_str())) return;
    if (usb_offiziell_) {
        ImGui::TextWrapped("%s", usb_original_da_
            ? T("Fertig. Auf der SAROO läuft wieder die Original-Firmware.") : T("Auf der SAROO läuft schon die Original-Firmware."));
        return;
    }
    ImGui::TextWrapped("%s", T("Spielt über USB wieder die offizielle SAROO-Firmware v0.9 auf. Spiele und "
                               "Spielstände bleiben erhalten. Achievements gibt es danach erst wieder, wenn "
                               "du die RAW-TURN-Firmware neu aufspielst."));
    ImGui::Spacing();
    if (!usb_da_)
        ImGui::TextWrapped("%s", usb_verbunden_
            ? T("Ist die Saturn aus, schalte sie ein. Läuft sie schon, schalte sie einmal aus und wieder ein.")
            : T("Suche den USB-Adapter…"));
    else if (usb_im_spiel_)
        ImGui::TextWrapped("%s", T("Dafür das Spiel verlassen und ins SAROO-Menü wechseln."));
    ImGui::BeginDisabled(!usb_da_ || usb_im_spiel_ || arbeitet_.load() || UsbLaeuft() || BibLaeuft());
    if (ImGui::Button(T("Original-Firmware aufspielen"), ImVec2(-FLT_MIN, 0.0f))) UsbStarten(true);
    ImGui::EndDisabled();
    if (usb_zurueck_ && usb_ == Usb::Fehler)
        ImGui::TextWrapped("%s", T("Die Übertragung hat nicht geklappt. Details stehen im Protokoll."));
    ImGui::Spacing();
    ImGui::TextWrapped("%s", T("Startet die SAROO nicht mehr richtig: SD-Karte in den PC stecken, RAW-TURN neu starten und den Einrichtungsassistenten öffnen. Im Schritt Firmware gibt es für die SD-Karte am PC den Knopf \"Original wiederherstellen\"."));
}

void SetupWindow::FirmwareZeichnen(float dpi) {
    ImGui::SeparatorText(T("Firmware der SAROO"));
    UsbZeichnen(dpi);
    ImGui::Spacing();
    const std::string karte = std::string(T("Optional: Firmware über den PC aufspielen (SD-Karte am PC angeschlossen)")) + "###mitkarte";
    // Laeuft die aktuelle RAW-TURN-Firmware schon, ist der Weg ueber die Karte unnoetig.
    if (!UsbLaeuft() && !UsbFertig() && !UsbErledigt() && ImGui::CollapsingHeader(karte.c_str()))
        KarteZeichnen(dpi);
    ImGui::Spacing();
}

void SetupWindow::KarteZeichnen(float dpi) {
    const bool beschaeftigt = arbeitet_.load();

    ImGui::BeginDisabled(beschaeftigt);
    ImGui::SetNextItemWidth(-220.0f * dpi);
    if (ImGui::InputTextWithHint("##karte", T("SD-Karte, z. B. H:\\"), karte_, sizeof(karte_),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        const std::string w = core::SdWurzelFinden(karte_);
        if (!w.empty()) std::snprintf(karte_, sizeof(karte_), "%s", w.c_str());
        std::lock_guard<std::mutex> g(sperre_);
        fw_ = core::FirmwarePruefen(karte_);
    }
    ImGui::SameLine();
    if (ImGui::Button(T("Karte wählen…"))) {
        const std::string p = core::OrdnerWaehlen(T("SD-Karte der SAROO wählen"), karte_);
        if (!p.empty()) {
            const std::string w = core::SdWurzelFinden(p);
            std::snprintf(karte_, sizeof(karte_), "%s", (w.empty() ? p : w).c_str());
            std::lock_guard<std::mutex> g(sperre_);
            fw_ = core::FirmwarePruefen(karte_);
            fw_fertig_ = false;
        }
    }
    ImGui::EndDisabled();

    core::FwStand st;
    bool fertig = false;
    {
        std::lock_guard<std::mutex> g(sperre_);
        st = fw_;
        fertig = fw_fertig_;
    }

    if (karte_[0] != '\0' && !st.karte) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kBernstein));
        ImGui::TextUnformatted(T("Dort gibt es keinen Ordner SAROO. Bitte das Laufwerk der SD-Karte wählen."));
        ImGui::PopStyleColor();
    } else if (st.karte) {
        for (const core::FwTeilStand& t : st.teile) {
            const char* text = T("fehlt");
            ImU32 farbe = theme::kSehrLeise;
            switch (t.lage) {
                case core::FwLage::Original: text = T("offizielle v0.9"); farbe = theme::kLeise; break;
                case core::FwLage::RawTurn:  text = T("gepatcht");        farbe = theme::kSalbei; break;
                case core::FwLage::Anders:   text = T("andere Fassung");  farbe = theme::kBernstein; break;
                case core::FwLage::Fehlt:    break;
            }
            ImGui::Text("%-14s", t.name);
            ImGui::SameLine(160.0f * dpi);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(farbe));
            ImGui::TextUnformatted(text);
            ImGui::PopStyleColor();
            if (t.gesichert) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", T("· vorheriger Stand gesichert"));
            }
        }

        ImGui::BeginDisabled(beschaeftigt);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kMessing));
        if (ImGui::Button(T("Firmware patchen"))) FirmwareStarten(false);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::Button(T("Original wiederherstellen"))) FirmwareStarten(true);
        ImGui::EndDisabled();

        if (fertig) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kMessing));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(T(
                "Jetzt die Karte in die SAROO stecken und die Saturn einschalten. Ein "
                "Firmware Update im SAROO-Menü ist nicht nötig."));
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
    }
    ImGui::Spacing();
}

void SetupWindow::PruefenStarten(core::RaClient& client) {
    if (arbeitet_.load()) return;
    const std::string ordner = rom_ordner_;
    const std::string cfg = cfg_pfad_;
    if (ordner.empty()) {
        std::lock_guard<std::mutex> g(sperre_);
        status_ = T("Bitte einen ROM-Ordner wählen.");
        return;
    }

    {
        std::lock_guard<std::mutex> g(sperre_);
        ergebnisse_.clear();
        ausgewaehlt_ = -1;
        geschrieben_ = false;
        status_ = T("Suche Disc-Abbilder…");
    }

    arbeitet_ = true;
    fortschritt_ = 0;
    gesamt_ = 0;
    begonnen_ = ::GetTickCount();
    const bool rek = rekursiv_;
    const bool nur_set = nur_mit_set_;

    if (thread_.joinable()) thread_.join();
    thread_ = std::thread([this, ordner, rek, nur_set, &client]() {
        const std::vector<std::string> abbilder = core::FindeAbbilder(ordner, rek);
        gesamt_ = (int)abbilder.size();
        if (abbilder.empty()) {
            std::lock_guard<std::mutex> g(sperre_);
            status_ = T("Keine Disc-Abbilder in diesem Ordner gefunden.");
            arbeitet_ = false;
            return;
        }
        for (size_t i = 0; i < abbilder.size(); ++i) {
            core::SetupErgebnis e = core::VerarbeiteAbbild(abbilder[i], client, nur_set);
            fortschritt_ = (int)i + 1;
            std::lock_guard<std::mutex> g(sperre_);
            const size_t schr = abbilder[i].find_last_of("\\/");
            status_ = "[" + std::to_string(i + 1) + "/" + std::to_string(abbilder.size()) +
                      "] " + (schr == std::string::npos ? abbilder[i]
                                                        : abbilder[i].substr(schr + 1));
            ergebnisse_.push_back(std::move(e));
        }
        int bereit = 0;
        {
            std::lock_guard<std::mutex> g(sperre_);
            for (const core::SetupErgebnis& e : ergebnisse_) if (e.installierbar) ++bereit;
            status_ = Fmt("Fertig. %d von %d Spielen bekommen einen Hook.",
                          bereit, (int)ergebnisse_.size());
            ausgabe_.push_back({Fmt("SAROO einrichten: %d Spiel(e) bereit.", bereit),
                                app::Rang::Normal});
        }
        arbeitet_ = false;
    });
}

void SetupWindow::SchreibenStarten(core::GameIndex& index) {
    if (arbeitet_.load()) return;
    const std::string cfg = cfg_pfad_;
    if (cfg.empty()) {
        std::lock_guard<std::mutex> g(sperre_);
        status_ = T("Bitte die saroocfg.txt wählen.");
        return;
    }

    std::vector<core::SetupErgebnis> fertige;
    {
        std::lock_guard<std::mutex> g(sperre_);
        for (const core::SetupErgebnis& e : ergebnisse_) if (e.installierbar) fertige.push_back(e);
    }
    if (fertige.empty()) return;

    arbeitet_ = true;
    if (thread_.joinable()) thread_.join();
    thread_ = std::thread([this, cfg, fertige, &index]() {
        std::string sicherung, fehler;
        const bool ok = core::SchreibeSaroocfg(cfg, fertige, &sicherung, &fehler);

        // Nachschlagetabelle nebenbei fuellen: JEDE lesbare Kennung kommt
        // hinein, auch ohne RA-Spielkennung. Die Identitaet steht im Disc-Kopf
        // und hat mit RetroAchievements nichts zu tun.
        int neu = 0;
        {
            std::lock_guard<std::mutex> g(sperre_);
            for (const core::SetupErgebnis& e : ergebnisse_) {
                if (e.kennung.empty()) continue;
                core::IndexEintrag ie;
                ie.gameid = e.gameid;
                ie.name = e.name;
                ie.titel = e.kopf.titel;
                ie.md5 = e.md5;
                ie.abbild = e.abbild;
                ie.gebiete = e.kopf.gebiete;
                ie.achievements = e.achievements;
                if (index.Setzen(e.kennung, ie)) ++neu;
            }
        }
        index.Speichern(core::StandardIndexPfad());

        // ROM-Ordner merken. Damit kann das Hauptfenster ein spaeter
        // gemeldetes, noch unbekanntes Spiel selbst aufloesen, ohne dass
        // jemand etwas auswaehlen muss.
        core::Einstellungen ein;
        ein.Laden();
        ein.rom_ordner = rom_ordner_;
        ein.saroocfg = cfg_pfad_;
        ein.Speichern();

        std::lock_guard<std::mutex> g(sperre_);
        if (ok) {
            status_ = Fmt("Geschrieben. %d Spiel(e) eingetragen.", (int)fertige.size());
            geschrieben_ = true;
            ausgabe_.push_back({T("saroocfg.txt geschrieben, Sicherung: ") + sicherung,
                                app::Rang::Gut});
            ausgabe_.push_back({Fmt("%d neue Kennung(en) in der Nachschlagetabelle.", neu),
                                app::Rang::Normal});
        } else {
            status_ = T("Fehler: ") + fehler;
            ausgabe_.push_back({T("Schreiben fehlgeschlagen: ") + fehler, app::Rang::Warnung});
        }
        arbeitet_ = false;
    });
}

void SetupWindow::Zeichnen(app::State& state, core::RaClient& client,
                           core::GameIndex& index, float dpi) {
    {
        std::lock_guard<std::mutex> g(sperre_);
        for (app::Logzeile& z : ausgabe_) state.log.push_back(std::move(z));
        ausgabe_.clear();
    }
    if (!offen_) return;

    // Innerhalb des Hauptfensters bleiben: mittig oeffnen, hoechstens so gross
    // wie das Hauptfenster abzueglich Rand, und mit sichtbarem Rahmen -- die
    // Hauptflaeche selbst hat keinen, dort waere er nur Unruhe.
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float rand = 24.0f * dpi;
    const ImVec2 hoechst(vp->WorkSize.x - 2.0f * rand, vp->WorkSize.y - 2.0f * rand);
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f * dpi, 240.0f * dpi), hoechst);
    ImGui::SetNextWindowSize(ImVec2(880.0f * dpi < hoechst.x ? 880.0f * dpi : hoechst.x,
                                    620.0f * dpi < hoechst.y ? 620.0f * dpi : hoechst.y),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(vp->GetWorkCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    // Feste Kennung hinter "###", damit das Fenster bei einem Sprachwechsel
    // offen bleibt und seine Groesse behaelt.
    const std::string titel = std::string(T("SAROO einrichten")) + "###einrichten";
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f * dpi, 10.0f * dpi));
    const bool sichtbar = ImGui::Begin(titel.c_str(), &offen_, ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!sichtbar) { ImGui::End(); return; }

    KarteSuchen();
    FirmwareZeichnen(dpi);

    const bool beschaeftigt = arbeitet_.load();

    // Freiwillig: Jedes Spiel wird beim ersten Start ohnehin vorbereitet.
    const std::string spiele = std::string(T("Alle Spiele im Voraus vorbereiten (freiwillig)")) +
                               "###spiele";
    if (!ImGui::CollapsingHeader(spiele.c_str())) {
        BibZeichnen(dpi, client.Angemeldet());
        ImGui::TextWrapped("%s", T("Nicht nötig: RAW-TURN bereitet jedes Spiel beim ersten Start "
                                   "selbst vor."));
        std::lock_guard<std::mutex> g(sperre_);
        if (!status_.empty()) ImGui::TextWrapped("%s", status_.c_str());
        ImGui::End();
        return;
    }

    ImGui::BeginDisabled(beschaeftigt);
    ImGui::SetNextItemWidth(-220.0f * dpi);
    ImGui::InputTextWithHint("##romordner", T("ROM-Ordner der SD-Karte"),
                             rom_ordner_, sizeof(rom_ordner_));
    ImGui::SameLine();
    if (ImGui::Button(T("Ordner wählen…"))) {
        const std::string p = core::OrdnerWaehlen(T("ROM-Ordner wählen"), rom_ordner_);
        if (!p.empty()) {
            std::snprintf(rom_ordner_, sizeof(rom_ordner_), "%s", p.c_str());
            // saroocfg.txt liegt bei der SAROO im Wurzelverzeichnis der Karte,
            // die Spiele aber meist in einem Unterordner wie \SAROO\ISO.
            // Deshalb aufwaerts suchen, nicht nur im gewaehlten Ordner.
            if (cfg_pfad_[0] == '\0') {
                std::string d = p;
                for (int stufe = 0; stufe < 4 && !d.empty(); ++stufe) {
                    const std::string v = d + "\\saroocfg.txt";
                    FILE* f = std::fopen(v.c_str(), "rb");
                    if (f) {
                        std::fclose(f);
                        std::snprintf(cfg_pfad_, sizeof(cfg_pfad_), "%s", v.c_str());
                        break;
                    }
                    const size_t schr = d.find_last_of("\\/");
                    if (schr == std::string::npos || schr < 2) break;
                    d.resize(schr);
                }
            }
        }
    }

    ImGui::SetNextItemWidth(-220.0f * dpi);
    ImGui::InputTextWithHint("##cfg", T("Pfad zur saroocfg.txt"), cfg_pfad_, sizeof(cfg_pfad_));
    ImGui::SameLine();
    if (ImGui::Button(T("Datei wählen…"))) {
        // Der Dateifilter enthaelt eingebettete Nullzeichen und bleibt deshalb
        // zweisprachig fest, statt ueber T() zu laufen.
        const std::string p = core::DateiWaehlen(
            T("saroocfg.txt wählen"), "saroocfg.txt\0saroocfg.txt\0*.txt\0*.txt\0"
            "*.*\0*.*\0\0", rom_ordner_);
        if (!p.empty()) std::snprintf(cfg_pfad_, sizeof(cfg_pfad_), "%s", p.c_str());
    }

    const std::string unterordner = std::string(T("Unterordner mit durchsuchen")) + "###rek";
    ImGui::Checkbox(unterordner.c_str(), &rekursiv_);
    ImGui::SameLine(0.0f, 24.0f * dpi);
    const std::string nur_set = std::string(T("Nur Spiele mit Achievement-Set einrichten")) +
                                "###nurset";
    ImGui::Checkbox(nur_set.c_str(), &nur_mit_set_);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Aus: jedes erkannte Saturn-Abbild wird eingerichtet.\n"
                                  "Der Hook hängt nicht am Set, und nur so meldet jedes\n"
                                  "laufende Spiel im Betrieb selbst seine Kennung."));
    ImGui::EndDisabled();

    ImGui::Separator();

    ImGui::BeginDisabled(beschaeftigt);
    if (ImGui::Button(T("Prüfen"))) PruefenStarten(client);
    ImGui::EndDisabled();
    ImGui::SameLine();

    int bereit = 0;
    {
        std::lock_guard<std::mutex> g(sperre_);
        for (const core::SetupErgebnis& e : ergebnisse_) if (e.installierbar) ++bereit;
    }
    const bool cfg_fehlt = (cfg_pfad_[0] == '\0');
    ImGui::BeginDisabled(beschaeftigt || bereit == 0);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(
        cfg_fehlt ? theme::kBernstein : theme::kMessing));
    if (ImGui::Button(T("Schreiben"))) SchreibenStarten(index);
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (cfg_fehlt) {
        // Fehlt die Zieldatei, sagt es der Knopf selbst; in der Statuszeile
        // wuerde der Hinweis leicht uebersehen.
        ImGui::PushStyleColor(ImGuiCol_Text,
            ImGui::ColorConvertU32ToFloat4(theme::kBernstein));
        ImGui::TextUnformatted(T("Erst die saroocfg.txt oben auswählen."));
        ImGui::PopStyleColor();
    } else {
        ImGui::TextDisabled("%s", T("Bestehende Einträge bleiben erhalten. Vorher wird gesichert."));
    }

    // Fortschritt: Anteil, Zaehler und geschaetzte Restzeit aus dem bisherigen
    // Mittel je Abbild.
    if (beschaeftigt && gesamt_.load() > 0) {
        const int fertig = fortschritt_.load();
        const int gesamt = gesamt_.load();
        const float anteil = (float)fertig / (float)gesamt;
        char t[96];
        const unsigned long start = begonnen_.load();
        const unsigned long jetzt = ::GetTickCount();
        if (fertig > 0 && start != 0 && jetzt > start) {
            const double je = (double)(jetzt - start) / (double)fertig;
            const int rest = (int)((je * (double)(gesamt - fertig)) / 1000.0 + 0.5);
            if (rest >= 60)
                std::snprintf(t, sizeof(t), T("%d/%d · %d %% · noch etwa %d:%02d min"),
                              fertig, gesamt, (int)(anteil * 100.0f + 0.5f),
                              rest / 60, rest % 60);
            else
                std::snprintf(t, sizeof(t), T("%d/%d · %d %% · noch etwa %d s"),
                              fertig, gesamt, (int)(anteil * 100.0f + 0.5f), rest);
        } else {
            std::snprintf(t, sizeof(t), "%d/%d", fertig, gesamt);
        }
        ImGui::ProgressBar(anteil, ImVec2(-1.0f, 18.0f * dpi), t);
    }

    {
        std::lock_guard<std::mutex> g(sperre_);
        ImGui::TextUnformatted(status_.empty() ? T("Ordner wählen und auf Prüfen klicken.")
                                               : status_.c_str());

        const float hoehe = ImGui::GetContentRegionAvail().y - 70.0f * dpi;
        if (ImGui::BeginTable("setup", 5,
                ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY |
                ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp,
                ImVec2(0.0f, hoehe > 80.0f * dpi ? hoehe : 80.0f * dpi))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(T("Kennung"), ImGuiTableColumnFlags_WidthFixed, 150.0f * dpi);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 180.0f * dpi);
            ImGui::TableSetupColumn("Ach.", ImGuiTableColumnFlags_WidthFixed, 46.0f * dpi);
            ImGui::TableSetupColumn("Watch", ImGuiTableColumnFlags_WidthFixed, 54.0f * dpi);
            ImGui::TableSetupColumn(T("Spiel"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();

            for (int i = 0; i < (int)ergebnisse_.size(); ++i) {
                const core::SetupErgebnis& e = ergebnisse_[(size_t)i];
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                // Eigene Kennung je Zeile: Dieselbe Spielkennung kommt in der
                // Liste mehrfach vor (zwei Abbilder desselben Spiels, etwa
                // Mr. Bones mit CD 1 und CD 2). Ohne PushID haben beide
                // Zeilen dieselbe ImGui-Kennung, und die Bibliothek meldet
                // "2 visible items with conflicting ID".
                ImGui::PushID(i);
                if (theme::mono) ImGui::PushFont(theme::mono, 0.0f);
                if (ImGui::Selectable((e.kennung.empty() ? "-" : e.kennung).c_str(),
                                      ausgewaehlt_ == i, ImGuiSelectableFlags_SpanAllColumns))
                    ausgewaehlt_ = i;
                if (theme::mono) ImGui::PopFont();
                ImGui::PopID();

                ImGui::TableSetColumnIndex(1);
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(
                    e.installierbar ? theme::kSalbei : theme::kSehrLeise));
                // Status ist ein fester deutscher Schluessel aus core/setup.cpp.
                ImGui::TextUnformatted(T(e.status.c_str()));
                ImGui::PopStyleColor();

                ImGui::TableSetColumnIndex(2);
                // Inoffizielle mit ausweisen. Sonst steht hier 0, waehrend die
                // RA-Seite sehr wohl Achievements zeigt, und das sieht nach
                // einem Fehler des Werkzeugs aus.
                if (e.inoffiziell > 0) ImGui::Text(T("%d (+%d inoff.)"), e.achievements,
                                                   e.inoffiziell);
                else                   ImGui::Text("%d", e.achievements);
                ImGui::TableSetColumnIndex(3);
                ImGui::Text("%d", e.watch);
                ImGui::TableSetColumnIndex(4);
                ImGui::TextUnformatted(e.name.c_str());
            }
            ImGui::EndTable();
        }

        // Begruendung zur ausgewaehlten Zeile. Ohne das sieht "nicht erkannt"
        // aus wie "kaputt", statt zu sagen, woran es liegt.
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kLeise));
        if (ausgewaehlt_ >= 0 && ausgewaehlt_ < (int)ergebnisse_.size()) {
            const core::SetupErgebnis& e = ergebnisse_[(size_t)ausgewaehlt_];
            ImGui::TextWrapped("%s", e.hinweis.empty()
                ? T("Nichts weiter anzumerken.") : e.hinweis.c_str());
        } else {
            ImGui::TextWrapped("%s", T("Zeile anklicken, um die Begründung zu sehen."));
        }
        ImGui::PopStyleColor();
    }

    ImGui::End();
}
