#include "core/i18n.h"

#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <unordered_map>

namespace i18n {
namespace {

std::atomic<int> gSprache{(int)Sprache::De};

struct Paar { const char* de; const char* en; };
struct Weitere { const char* de; const char* text[5]; };   // es, pt, fr, it, pl

// Deutsch -> Englisch. Der deutsche Text muss Zeichen fuer Zeichen dem im
// Quelltext entsprechen. Platzhalter wie %s
// und %d muessen in Zahl, Art und Reihenfolge uebereinstimmen.
const Paar kTabelle[] = {
    // --- Hauptfenster -----------------------------------------------------
    {"Optionen", "Options"},
    {"Abbrechen", "Cancel"},
    {"Schließen", "Close"},
    {"über die Katze", "about the cat"},
    {"aber falls du darüber nachdenkst,\nlies bitte zuerst 'über die Katze'",
     "but if you're thinking about it,\nplease read 'about the cat' first"},
    {"Farbschema", "Colour scheme"},
    // --- Speicherstaende ohne Ingame-Menue --------------------------------
    {"Speicherstände", "Save states"},
    {"Speichern", "Save"},
    {"Laden", "Load"},
    {"leer", "empty"},
    {"Im Hardcore-Modus gesperrt.", "Locked in hardcore mode."},
    {"Konsole arbeitet … das Spiel steht so lange still.",
     "Console is working … the game is paused meanwhile."},
    {"Gespeichert in Slot ", "Saved to slot "},
    {"Ingame-Menü im Hardcore-Modus gesperrt.", "In-game menu locked in hardcore mode."},
    {"Das Ingame-Menü ist in diesem Spiel nicht möglich. Speichern mit L + R + Unten oder hier im Werkzeug.",
     "The in-game menu is not available in this game. Save with L + R + Down or here in the tool."},
    {"Slot ", "Slot "},
    {" geladen.", " loaded."},
    {"Speichern in Slot ", "Saving to slot "},
    {"Laden aus Slot ", "Loading slot "},
    {" ging nicht: ", " failed: "},
    {"der Slot ist leer", "the slot is empty"},
    {"im Hardcore-Modus gesperrt", "locked in hardcore mode"},
    {"Fehler beim Zugriff auf die Karte", "error accessing the card"},
    {"unbekannter Auftrag", "unknown request"},
    {"Keine Antwort der Konsole auf den Speicherstand-Auftrag.",
     "No answer from the console to the save state request."},
    {"Speicherstand-Auftrag konnte nicht gesendet werden.",
     "Could not send the save state request."},
    {"Fehler melden", "Report a bug"},
    {"Freischalt-Anzeige testen", "Test unlock notification"},
    {"Popup über OSSC aktivieren (RAW-BEAM)", "Enable popup via the OSSC (RAW-BEAM)"},
    {"Braucht ein OSSC mit RAW-BEAM-Firmware und einen USB-Blaster.",
     "Needs an OSSC with the RAW-BEAM firmware and a USB-Blaster."},
    {"Pkt", "pts"},
    {"Nachträglich gemeldet: ", "Reported later: "},
    {"Freischaltung noch nicht gemeldet, wird wiederholt (", "Unlock not reported yet, will retry ("},
    {"Für ein OSSC: Popups direkt im Bild auf dem Fernseher.",
     "For an OSSC: popups right in the picture on your TV."},
    {"Anleitung: so wird der USB-Blaster angeschlossen", "Guide: how to connect the USB-Blaster"},
    {"Nachricht", "Message"},
    {"Mehr erfahren", "Learn more"},
    {"Einblendung im OSSC testen", "Test popup on the OSSC"},
    {"OSSC: verbunden", "OSSC: connected"},
    {"OSSC: kein USB-Blaster angesteckt", "OSSC: no USB-Blaster plugged in"},
    {"OSSC: USB-Blaster mit falschem Treiber (libusb-win32 nötig, z. B. mit Zadig)",
     "OSSC: USB-Blaster has the wrong driver (needs libusb-win32, e.g. with Zadig)"},
    {"OSSC: USB-Blaster von einem anderen Programm belegt", "OSSC: USB-Blaster is in use by another program"},
    {"OSSC: keine Antwort - ist das OSSC eingeschaltet?", "OSSC: no answer - is the OSSC switched on?"},
    {"OSSC: ohne RAW-BEAM-Firmware", "OSSC: no RAW-BEAM firmware"},
    {"OSSC: wird gesucht...", "OSSC: searching..."},
    {"OSSC: Übertragung fehlgeschlagen.", "OSSC: transfer failed."},
    {"OSSC: Einblendung gesendet.", "OSSC: popup sent."},
    {"OSSC: Verbindung in Ordnung, Probe-Einblendung gesendet.", "OSSC: connection OK, test popup sent."},
    {"Ordner wählen und auf Prüfen klicken.", "Choose a folder and click Check."},
    {"Probe-Anzeige", "Test notification"},
    {"So sieht eine Freischaltung aus.", "This is what an unlock looks like."},
    {"Der Link zur Fehlerliste folgt, sobald das Projekt auf GitHub liegt.",
     "The link to the issue tracker will follow once the project is on GitHub."},
    {"Heute", "Current"},
    {"Graphit", "Graphite"},
    {"Saturn-Grau", "Saturn Grey"},
    {"Bernstein", "Amber"},
    {"Hell", "Light"},

    {"RetroAchievements-Login", "RetroAchievements login"},
    {"Benutzername", "Username"},
    {"Passwort", "Password"},
    {"angemeldet bleiben", "stay logged in"},
    {"Dein Passwort wird nie gespeichert, nur ein verschlüsselter Zugangsschlüssel.",
     "Your password is never stored, only an encrypted access token."},
    {"Die gespeicherte Anmeldung gilt nicht mehr. Bitte neu anmelden.",
     "The saved login is no longer valid. Please log in again."},
    {"RetroAchievements ist nicht erreichbar. Die Anmeldung wird wiederholt.",
     "RetroAchievements cannot be reached. The login will be retried."},
    {"Der USB-Adapter wurde abgezogen.", "The USB adapter was unplugged."},
    {"SAROO verbunden", "SAROO connected"},
    {"Log kopieren", "Copy log"},
    {"Kopiert!", "Copied!"},
    {"Einrichtungsassistent", "Setup wizard"},
    {"Einrichtungsassistent…", "Setup wizard…"},
    {"Sprache", "Language"},
    {"SD-Karte", "SD card"},
    {"Anmeldung", "Login"},
    {"Fertig", "Done"},
    {"Weiter", "Next"},
    {"Überspringen", "Skip"},
    {"Melde dich mit deinem RetroAchievements-Konto an.",
     "Log in with your RetroAchievements account."},
    {"USB-Adapter gefunden, warte auf die SAROO…", "USB adapter found, waiting for the SAROO…"},
    {"Suche den USB-Adapter…", "Looking for the USB adapter…"},
    {"Alle Spiele im Voraus vorbereiten (freiwillig)", "Prepare all games in advance (optional)"},
    {"Nicht nötig: RAW-TURN bereitet jedes Spiel beim ersten Start selbst vor.",
     "Not required: RAW-TURN prepares each game by itself on its first start."},
    {"Dieses Spiel hat bei RetroAchievements keine Achievements. Deshalb werden keine Werte "
     "beobachtet.",
     "This game has no achievements on RetroAchievements, so no values are watched."},
    {"Anmelden", "Log in"},
    {"Abmelden", "Log out"},
    {"meldet an…", "logging in…"},
    {"angemeldet als ", "logged in as "},

    {"SAROO einrichten", "Set up SAROO"},
    {"Firmware und Spiele…", "Firmware and games…"},
    {"Einmal nötig: Firmware, Anmeldung und Spiele vorbereiten. Der Einrichtungsassistent führt dich durch alle Schritte.",
     "One-time setup: firmware, login and preparing the games. The setup wizard guides you through every step."},
    {"Spiel erkannt und schon vorbereitet. Die Achievements zählen gleich.",
     "Game detected and already prepared. Achievements will count in a moment."},

    // Firmware der SAROO
    {"Firmware der SAROO", "SAROO firmware"},
    {"SD-Karte, z. B. H:\\", "SD card, e.g. H:\\"},
    {"Karte wählen…", "Choose card…"},
    {"SD-Karte der SAROO wählen", "Choose the SAROO SD card"},
    {"Dort gibt es keinen Ordner SAROO. Bitte das Laufwerk der SD-Karte wählen.",
     "There is no SAROO folder there. Please choose the drive of the SD card."},
    {"fehlt", "missing"},
    {"offizielle v0.9", "official v0.9"},
    {"gepatcht", "patched"},
    {"andere Fassung", "other version"},
    {"· vorheriger Stand gesichert", "· previous version backed up"},
    {"Freischalt-Anzeige", "Unlock display"},
    {"am Bildschirmrand", "at the screen edge"},
    {"im Werkzeug", "inside the tool"},
    {"Update wird heruntergeladen und geprüft ...",
     "Downloading and checking the update ..."},
    {"Das Update konnte nicht vorbereitet werden. Die bisherige Version bleibt erhalten.",
     "The update could not be prepared. Your current version is unchanged."},
    {"Das Update konnte nicht gestartet werden. Die bisherige Version wurde wiederhergestellt.",
     "The update could not start. Your previous version has been restored."},
    {"Bitte warten, bis der laufende Vorgang beendet ist.",
     "Please wait for the current operation to finish."},
    {"RAW-TURN %s ist erschienen, du hast %s.\n\nJetzt aktualisieren? Das Programm startet danach neu.",
     "RAW-TURN %s is available; you have %s.\n\nUpdate now? The program restarts afterwards."},
    {"Eine neue Version ist verfügbar, du hast %s.",
     "A new version is available; you have %s."},
    {"Ja",
     "Yes"},
    {"Herunterladen", "Download"},
    {"Später", "Later"},
    {"Firmware patchen", "Patch firmware"},
    {"Original wiederherstellen", "Restore original"},
    {"Jetzt die Karte in die SAROO stecken und die Saturn einschalten. Ein "
     "Firmware Update im SAROO-Menü ist nicht nötig.",
     "Now put the card into the SAROO and switch the Saturn on. No firmware update in "
     "the SAROO menu is needed."},
    {"Stelle die Original-Firmware wieder her…", "Restoring the original firmware…"},
    {"Patche die Firmware…", "Patching the firmware…"},
    {"Original-Firmware liegt auf der Karte.", "The original firmware is on the card."},
    {"Firmware gepatcht.", "Firmware patched."},
    {"Kein Ordner für Zwischendateien.", "No folder for temporary files."},
    {"Lade die offizielle SAROO-Firmware v0.9 von der Seite des SAROO-Projekts…",
     "Downloading the official SAROO firmware v0.9 from the SAROO project page…"},
    {"Herunterladen fehlgeschlagen: ", "Download failed: "},
    {"Das heruntergeladene Paket ist nicht die offizielle v0.9.",
     "The downloaded package is not the official v0.9."},
    {"Paket ließ sich nicht zwischenspeichern.", "Could not store the package."},
    {"Entpacken nicht möglich: tar.exe fehlt.", "Cannot unpack: tar.exe is missing."},
    {"Das Paket ließ sich nicht entpacken.", "Could not unpack the package."},
    {"Im Paket fehlt: ", "Missing in the package: "},
    {"Auf diesem Laufwerk gibt es keinen Ordner SAROO.", "There is no SAROO folder on this drive."},
    {"Sicherung fehlgeschlagen: ", "Backup failed: "},
    {"Gesichert: ", "Backed up: "},
    {"Schreiben fehlgeschlagen: ", "Writing failed: "},
    {"Gepatcht: ", "Patched: "},
    {"Aus der Sicherung zurück: ", "Restored from backup: "},
    {"Offizielle v0.9 geschrieben: ", "Official v0.9 written: "},
    {"Patch beschädigt", "Patch damaged"},
    {"Originaldatei passt nicht zum Patch", "Original file does not match the patch"},
    {"Ergebnis stimmt nicht mit der Prüfsumme überein", "Result does not match the checksum"},

    {"Verbindung", "Connection"},
    {"Trennen", "Disconnect"},
    {"sucht…", "searching…"},
    {"SAROO verbinden", "Connect SAROO"},
    {"nicht verbunden", "not connected"},
    {"Anschluss offen, Gerät noch nicht erkannt", "Port open, device not detected yet"},
    {"keine Antwort", "no response"},
    {"SAROO verbunden, Hook läuft", "SAROO connected, hook running"},
    {"SAROO verbunden, Bildzähler steht", "SAROO connected, frame counter stuck"},

    {"Spiel", "Game"},
    {"frage RetroAchievements…", "asking RetroAchievements…"},
    {"Erkennung meldet die SAROO beim Spielstart selbst",
     "The SAROO reports the game by itself when it starts"},
    {"kein Spiel erkannt", "no game detected"},
    {"Gebiet %s", "Region %s"},
    {"von RetroAchievements nicht unterstützt", "not supported by RetroAchievements"},
    {"MD5 %s  (von der Konsole gemeldet)", "MD5 %s  (reported by the console)"},

    {"Achievements", "Achievements"},
    {"Titel", "Title"},
    {"Punkte", "Points"},
    {"freigeschaltet", "unlocked"},
    {"gesperrt", "locked"},

    {"Live-Werte (letzter WATCH_REPORT):", "Live values (last WATCH_REPORT):"},
    {"tick: %u  ·  %.0f/s  ·  %d CRC-Fehler", "tick: %u  ·  %.0f/s  ·  %d CRC errors"},
    {"  ·  noch keine Änderung", "  ·  no change yet"},
    {"  ·  Änderung vor %.0f s", "  ·  changed %.0f s ago"},
    {"Hier erscheinen die Werte aus dem Spielspeicher, sobald Frames vom Gerät ankommen.",
     "Values from game memory appear here as soon as frames arrive from the device."},
    {"Keine Speicherstellen beobachtet.", "No memory locations watched."},
    {"Der Hook läuft und meldet die Spielkennung, aber es wurde keine Watch-Liste "
     "installiert. Das passiert, wenn es für dieses Spiel kein Achievement-Set gibt — dann "
     "ist auch nichts zu beobachten. Sobald ein Spiel mit Set läuft, stehen hier seine "
     "Speicherstellen.",
     "The hook is running and reports the game ID, but no watch list was installed. This "
     "happens when there is no achievement set for this game — then there is nothing to "
     "watch. As soon as a game with a set is running, its memory locations appear here."},
    {"Log:", "Log:"},

    {"Das Programm ist abgestuerzt.\n\nEinzelheiten stehen in %TEMP%\\saturn_ra_monitor.log",
     "The program crashed.\n\nDetails are in %TEMP%\\saturn_ra_monitor.log"},
    {"OpenGL-Kontext konnte nicht angelegt werden.", "Could not create the OpenGL context."},
    {": noch ohne Funktion, die Logik ist noch nicht angeschlossen.",
     ": not functional yet, the logic is not connected."},
    {"Noch ohne Funktion", "Not functional yet"},
    {"Zuletzt eingerichtet: %d Spiel(e). Erkannt wird trotzdem aus dem laufenden Spiel, "
     "nicht aus dieser Liste.",
     "Last set up: %d game(s). Detection still comes from the running game, not from "
     "this list."},

    // --- Anschlusssuche ---------------------------------------------------
    {"Kein serieller Anschluss gefunden.", "No serial port found."},
    {"Kein Gerät hat geantwortet. Der Anschluss ist nur nach USB-Kennung geraten.",
     "No device answered. The port was only guessed from its USB ID."},
    {"Baudrate muss eine Zahl sein.", "Baud rate must be a number."},
    {"Suche die SAROO…", "Searching for the SAROO…"},
    {"gültige Frames empfangen", "valid frames received"},
    {"SAROO-Klartext empfangen", "SAROO plain text received"},
    {"Bytes empfangen, nicht zuordenbar", "bytes received, not recognisable"},
    {"Vermutung, nichts gehört", "guess, nothing heard"},
    {"still", "silent"},
    {"Vermutung, nichts gehört. Wahrscheinlichster Anschluss nach USB-Kennung.",
     "Guess, nothing heard. Most likely port by USB ID."},
    {"Anschluss %s nicht zu öffnen (Fehler %lu)", "Cannot open port %s (error %lu)"},
    {"Baudrate oder Rahmenformat nicht setzbar", "Cannot set baud rate or frame format"},

    // --- Verbindung -------------------------------------------------------
    {"Kein Anschluss gewählt.", "No port selected."},
    {"Hook liefert Daten: %d Einträge im ersten Bericht.",
     "Hook is delivering data: %d entries in the first report."},
    {"Verbunden mit %s @ %d", "Connected to %s @ %d"},
    {"jedes Bild  \xC2\xB7  Erfassung %u us, höchstens %u us  \xC2\xB7  %ld Lücken",
     "every frame  \xC2\xB7  capture %u us, at most %u us  \xC2\xB7  %ld gaps"},
    {"jedes Bild  \xC2\xB7  %ld Lücken", "every frame  \xC2\xB7  %ld gaps"},
    {"Stichprobe alle 200 ms (kein Änderungsprotokoll)",
     "sample every 200 ms (no change log)"},
    {"Anschluss offen, warte auf das Gerät.", "Port open, waiting for the device."},
    {"Serieller Fehler, Verbindung verloren.", "Serial error, connection lost."},
    {"HELLO, Protokollversion %u, Spiel %s", "HELLO, protocol version %u, game %s"},
    {"SAROO hat den Hook-Satz angenommen. Er kommt auf die Karte und ist ab dem nächsten "
     "Start dieses Spiels aktiv.",
     "The SAROO accepted the hook set. It goes to the card and takes effect from the next "
     "start of this game."},
    {"zu groß für den Gerätepuffer", "too large for the device buffer"},
    {"Längen stimmen nicht überein", "lengths do not match"},
    {"Prüfsumme stimmt nicht", "checksum mismatch"},
    {"unbekannter Grund", "unknown reason"},
    {"SAROO hat den Hook-Satz abgelehnt: ", "The SAROO rejected the hook set: "},
    {"SAROO lehnt den Hook-Satz ab: zu groß für den Gerätepuffer.",
     "The SAROO rejects the hook set: too large for the device buffer."},
    {"Hook-Satz ist zu groß zum Übertragen.", "Hook set is too large to transfer."},
    {"Hook-Satz konnte nicht gesendet werden.", "Could not send the hook set."},
    {"Hook-Satz an die SAROO gesendet: %d Bytes in %d Teilen.",
     "Hook set sent to the SAROO: %d bytes in %d parts."},
    {"Spiel erkannt. Hat es Achievements, bereitet RAW-TURN es jetzt vor. Sie zählen ab dem "
     "nächsten Start des Spiels.",
     "Game detected. If it has achievements, RAW-TURN prepares it now. They count from the "
     "next start of the game."},
    {"SAROO gefunden. Starte jetzt ein Spiel.", "SAROO found. Start a game now."},
    {"Es kommen Daten an, aber noch kein Spiel. Starte ein Spiel auf der SAROO. Bleibt es "
     "dabei, prüfe Anschluss und Verkabelung.",
     "Data is arriving, but no game yet. Start a game on the SAROO. If nothing changes, "
     "check the port and the wiring."},
    {"Die SAROO antwortet, die Verkabelung stimmt. Es läuft aber nicht die Firmware von "
     "RAW-TURN. Steckt die SD-Karte richtig, und ist die Firmware eingerichtet? Der "
     "Einrichtungsassistent hilft dabei.",
     "The SAROO answers and the wiring is fine, but it is not running the RAW-TURN firmware. "
     "Is the SD card seated properly, and is the firmware set up? The setup wizard helps with "
     "that."},
    {"Seit 12 Sekunden kommt nichts. Das kann normal sein, die SAROO meldet sich nur bei "
     "Plattenzugriffen. Bleibt es still: Anschluss, Rate 1000000, Verkabelung G an G, RXD "
     "an T, TXD an R, Konsole eingeschaltet prüfen.",
     "Nothing for 12 seconds. That can be normal, the SAROO only talks during disc access. "
     "If it stays silent, check: port, rate 1000000, wiring G to G, RXD to T, TXD to R, "
     "console switched on."},
    {"Hook liefert jetzt Watch-Werte.", "Hook is now delivering watch values."},
    {"Verbindung getrennt.", "Disconnected."},
    {"Verbindung verloren. Keine Angaben zum laufenden Spiel.",
     "Connection lost. No information about the running game."},
    {"Spiel erkannt: ", "Game detected: "},
    {"  Gebiet ", "  Region "},
    {"Prüfsumme aus dem Disc-Kopf gerechnet: ", "Checksum computed from the disc header: "},
    {"Frames kommen an, aber der Bildzähler steht seit über zehn Sekunden. Solange wird nicht "
     "ausgewertet, damit eingefrorene Werte nichts auslösen. Beim Laden ist das normal.",
     "Frames are arriving, but the frame counter has been stuck for more than ten seconds. "
     "Evaluation is paused until it moves again so that frozen values cannot trigger "
     "anything. During loading this is normal."},
    {"Hook läuft, Werte sind frisch.", "Hook running, values are fresh."},

    // --- RetroAchievements-Sitzung ----------------------------------------
    {"Hook konnte nicht erzeugt werden: ", "Could not create the hook: "},
    {"Hardcore: Speicherstände werden gesperrt. Das wirkt ab dem nächsten Start des Spiels.",
     "Hardcore: save states are being locked. This takes effect the next time the game "
     "starts."},
    {"Speicherstände werden freigegeben. Das wirkt ab dem nächsten Start des Spiels.",
     "Save states are being unlocked. This takes effect the next time the game starts."},
    {"CRC-Fehler, Rohbytes: ", "CRC error, raw bytes: "},
    {"Bericht mit %d statt %d Einträgen, Bildzähler %08X, erste Adresse %08X.",
     "Report with %d instead of %d entries, frame counter %08X, first address %08X."},
    // Dateien auf die SD-Karte der SAROO. Die beiden Knopftexte gehen über
    // eine Variable an T().
    {"Dateien auf die SAROO-Karte", "Files to the SAROO card"},
    {"Gerät neu gestartet. Der laufende Frame ist dabei abgerissen, das ist "
     "kein Fehler.",
     "Device restarted. The frame in flight was cut off, that is not an error."},
    // Welcher Firmware-Stand laeuft wirklich. Das Trennzeichen ist ein
    // Mittelpunkt in UTF-8.
    {"STM32 %s  \xC2\xB7  RA noch nicht gehört", "STM32 %s  \xC2\xB7  RA not heard yet"},
    {"Übertrage %s nach %s auf der Karte: %d Bytes.",
     "Sending %s to %s on the card: %d bytes."},
    {"STM32 %s  \xC2\xB7  RA %s", "STM32 %s  \xC2\xB7  RA %s"},
    {"ssfirm %ld Byte", "ssfirm %ld bytes"},
    {"Saturn-Firmware (ssfirm.bin) übertragen",
     "Send Saturn firmware (ssfirm.bin)"},
    {"STM32-Firmware (mcuapp.bin) übertragen",
     "Send STM32 firmware (mcuapp.bin)"},
    {"Datei für die SAROO-Karte", "File for the SAROO card"},
    {"Übertragung abbrechen", "Cancel transfer"},
    {"Erst mit der SAROO verbinden.", "Connect to the SAROO first."},
    {"Wirkt beim nächsten Einschalten. Das Gerät sollte dabei im Startmenü "
     "stehen, nicht im Spiel.",
     "Takes effect at the next power-on. The device should sit in the start "
     "menu, not in a game."},
    {"Keine Verbindung zum Gerät.", "No connection to the device."},
    {"Es läuft schon eine Übertragung.", "A transfer is already running."},
    {"Datei lässt sich nicht öffnen: ", "Cannot open file: "},
    {"Die Datei ist leer.", "The file is empty."},
    {"%s liegt auf der Karte: %d Bytes in %lu Sekunden. Wirkt beim nächsten "
     "Einschalten.",
     "%s is on the card: %d bytes in %lu seconds. Takes effect at the next "
     "power-on."},
    {"SAROO hat die Übertragung abgelehnt: ",
     "The SAROO rejected the transfer: "},
    {"Die Datei auf der Karte ist unverändert.",
     "The file on the card is unchanged."},
    {"Übertragung abgebrochen. Die Datei auf der Karte ist unverändert.",
     "Transfer cancelled. The file on the card is unchanged."},
    {"Übertragung abgebrochen: Das Gerät hat nicht geantwortet. Die Datei auf "
     "der Karte ist unverändert.",
     "Transfer aborted: the device did not answer. The file on the card is "
     "unchanged."},
    {"Übertragung abgebrochen: Der Anschluss nimmt nichts mehr an.",
     "Transfer aborted: the port no longer accepts data."},
    {"Hardcore ist eingeschaltet, zählt aber erst, wenn die Konsole gesperrte "
     "Speicherstände meldet. Bis dahin werden Freischaltungen als Softcore gemeldet. "
     "Spiel einmal neu starten.",
     "Hardcore is enabled but only counts once the console reports locked save states. "
     "Until then, unlocks are submitted as softcore. Restart the game once."},
    {"Seit dem Spielstart wurde ein Speicherstand geladen. Freischaltungen werden bis "
     "zum nächsten Spielstart als Softcore gemeldet.",
     "A save state was loaded since the game started. Unlocks are submitted as softcore "
     "until the game is restarted."},
    {"Hardcore wirksam: Die Konsole meldet gesperrte Speicherstände.",
     "Hardcore in effect: the console reports locked save states."},
    {"Hook für %s wird an die SAROO geschickt: %d Watch-Adressen, %d Zeilen. Sie legt ihn "
     "selbst auf ihrer Karte ab.",
     "Sending hook for %s to the SAROO: %d watch addresses, %d lines. It stores it on its "
     "own card."},
    {"Hook könnte jetzt nachgetragen werden, aber der Pfad zur saroocfg.txt ist nicht "
     "hinterlegt. Einmal über „Firmware und Spiele“ die Datei auswählen, danach geht es "
     "von selbst.",
     "The hook could be added now, but no path to saroocfg.txt is set. Select the file "
     "once via “Firmware and games”, after that it works by itself."},
    {"Hook für %s ist fertig, aber noch nicht geschrieben. %s Er wird automatisch "
     "eingetragen, sobald die Karte am PC steckt.",
     "Hook for %s is ready but not written yet. %s It will be written automatically as "
     "soon as the card is connected to the PC."},
    {"saroocfg.txt nicht geschrieben: ", "saroocfg.txt not written: "},
    {" Der Hook bleibt vorgemerkt.", " The hook stays pending."},
    {"Hook für %s nachgetragen: %d Watch-Adressen in %s. Er wirkt beim NÄCHSTEN Start dieses "
     "Spiels, weil die SAROO die Zeilen nur beim Laden ausführt. Also einmal zurück ins Menü "
     "und das Spiel neu starten.",
     "Hook for %s added: %d watch addresses in %s. It takes effect on the NEXT start of "
     "this game, because the SAROO only applies the lines while loading. So return to the "
     "menu once and start the game again."},
    {"%d Hook(s) warten aufs Schreiben. %s", "%d hook(s) waiting to be written. %s"},
    {"saroocfg.txt weiterhin nicht geschrieben: ", "saroocfg.txt still not written: "},
    {"%d vorgemerkte(r) Hook(s) jetzt eingetragen: %s. Sicherung: %s. Karte zurück in die "
     "SAROO, dann läuft der Hook ab dem nächsten Start dieser Spiele.",
     "%d pending hook(s) now written: %s. Backup: %s. Put the card back into the SAROO; "
     "the hook runs from the next start of these games."},
    {"Benutzername und Passwort eingeben.", "Enter username and password."},
    {"Melde an…", "Logging in…"},
    {"Angemeldet als ", "Logged in as "},
    {"Anmeldung fehlgeschlagen: ", "Login failed: "},
    {"Abgemeldet.", "Logged out."},
    {"Spiel läuft: ", "Game running: "},
    {"Zum Auswerten erst bei RetroAchievements anmelden. Prüfsumme steht bereit: ",
     "Log in to RetroAchievements to evaluate. Checksum is ready: "},
    {"Frage RetroAchievements nach Prüfsumme ", "Asking RetroAchievements for checksum "},
    {"Nachfrage bei RetroAchievements fehlgeschlagen: ",
     "Request to RetroAchievements failed: "},
    {"RetroAchievements kennt diesen Abzug nicht (Prüfsumme %s). Deshalb gibt es hier keine "
     "Achievements und keine Live-Werte.",
     "RetroAchievements does not know this dump (checksum %s), so there are no achievements "
     "and no live values here."},
    {"Achievement-Set nicht ladbar: ", "Could not load the achievement set: "},
    {"Sitzung nicht gestartet: ", "Session not started: "},
    {"%s geladen: %d Achievements, %d bereits freigeschaltet.",
     "%s loaded: %d achievements, %d already unlocked."},
    {"RetroAchievements liefert %d Achievement(s), aber alle sind inoffiziell und zählen "
     "nicht. Deshalb gibt es nichts auszuwerten und keine Watch-Adressen zu beobachten.",
     "RetroAchievements returns %d achievement(s), but all of them are unofficial and do "
     "not count. So there is nothing to evaluate and no watch addresses to observe."},
    {"Für dieses Spiel gibt es bei RetroAchievements noch keine Achievements, deshalb auch "
     "keine Live-Werte.",
     "There are no achievements for this game on RetroAchievements yet, so there are no live "
     "values either."},
    {"%d Achievement(s) nutzen Merkmale, die hier nicht abbildbar sind, und werden nie "
     "feuern.",
     "%d achievement(s) use features that cannot be mapped here and will never trigger."},
    {"Freigeschaltet: %s, %d Punkte", "Unlocked: %s, %d points"},
    {"Freischaltung nicht gemeldet (", "Unlock not reported ("},

    // --- Einrichtungsfenster ----------------------------------------------
    {"Bitte einen ROM-Ordner wählen.", "Please choose a ROM folder."},
    {"Suche Disc-Abbilder…", "Searching disc images…"},
    {"Keine Disc-Abbilder in diesem Ordner gefunden.", "No disc images found in this folder."},
    {"Fertig. %d von %d Spielen bekommen einen Hook.", "Done. %d of %d games get a hook."},
    {"SAROO einrichten: %d Spiel(e) bereit.", "Set up SAROO: %d game(s) ready."},
    {"Bitte die saroocfg.txt wählen.", "Please choose the saroocfg.txt."},
    {"Geschrieben. %d Spiel(e) eingetragen.", "Written. %d game(s) added."},
    {"saroocfg.txt geschrieben, Sicherung: ", "saroocfg.txt written, backup: "},
    {"%d neue Kennung(en) in der Nachschlagetabelle.", "%d new ID(s) in the lookup table."},
    {"Fehler: ", "Error: "},
    {"ROM-Ordner der SD-Karte", "ROM folder on the SD card"},
    {"Ordner wählen…", "Choose folder…"},
    {"ROM-Ordner wählen", "Choose ROM folder"},
    {"Pfad zur saroocfg.txt", "Path to saroocfg.txt"},
    {"Datei wählen…", "Choose file…"},
    {"saroocfg.txt wählen", "Choose saroocfg.txt"},
    {"Unterordner mit durchsuchen", "Include subfolders"},
    {"Nur Spiele mit Achievement-Set einrichten", "Only set up games with an achievement set"},
    {"Aus: jedes erkannte Saturn-Abbild wird eingerichtet.\nDer Hook hängt nicht am Set, und "
     "nur so meldet jedes\nlaufende Spiel im Betrieb selbst seine Kennung.",
     "Off: every detected Saturn image is set up.\nThe hook does not depend on the set, and "
     "only this way does every\nrunning game report its ID by itself."},
    {"Prüfen", "Check"},
    {"Schreiben", "Write"},
    {"Erst die saroocfg.txt oben auswählen.", "Select the saroocfg.txt above first."},
    {"Bestehende Einträge bleiben erhalten. Vorher wird gesichert.",
     "Existing entries are kept. A backup is made first."},
    {"Kennung", "ID"},
    {"%d (+%d inoff.)", "%d (+%d unoff.)"},
    {"Nichts weiter anzumerken.", "Nothing else to note."},
    {"Zeile anklicken, um die Begründung zu sehen.", "Click a row to see the reason."},

    // --- Einrichtung, Kernschicht -----------------------------------------
    {"Japan", "Japan"},
    {"Asien", "Asia"},
    {"USA", "USA"},
    {"Europa", "Europe"},
    {"Brasilien", "Brazil"},
    {"Korea", "Korea"},
    {"Asien (NTSC)", "Asia (NTSC)"},
    {"Lateinamerika", "Latin America"},
    {"Die in der .cue genannte Datei wurde nicht gefunden.",
     "The file named in the .cue was not found."},
    {"Datei nicht lesbar.", "File not readable."},
    {"Kein gültiger Saturn-Kopf gefunden. Falsches Abbild, falsche Spur, oder ein "
     "unübliches Sektorformat.",
     "No valid Saturn header found. Wrong image, wrong track, or an unusual sector format."},
    {"Set zu groß",
     "set too large"},
            {"bereit", "ready"},
    {"%d/%d · %d %% · noch etwa %d:%02d min", "%d/%d · %d %% · about %d:%02d min left"},
    {"%d/%d · %d %% · noch etwa %d s", "%d/%d · %d %% · about %d s left"},
    {"%d Achievement(s) nutzen nicht abbildbare Merkmale und werden nie feuern.",
     "%d achievement(s) use features that cannot be mapped and will never trigger."},
    {"bereit, ohne Achievements", "ready, no achievements"},
    {"kein Saturn-Abbild", "not a Saturn image"},
    {"kein Achievement-Set", "no achievement set"},
    {"nur inoffizielles Set", "unofficial set only"},
    {"%s: RetroAchievements liefert %d Achievement(s), aber alle sind inoffiziell und zählen "
     "nicht. Der Hook wird trotzdem installiert.",
     "%s: RetroAchievements returns %d achievement(s), but all of them are unofficial and do "
     "not count. The hook is installed anyway."},
    {"%s ist bei RetroAchievements bekannt, hat aber kein Set. Der Hook wird trotzdem "
     "installiert.",
     "%s is known to RetroAchievements but has no set. The hook is installed anyway."},
    {"bereit, RA-Hash unbekannt", "ready, RA hash unknown"},
    {"%s — Titel und Kennung stammen aus dem Disc-Kopf (Gebiet %s). RetroAchievements kennt "
     "genau diesen Abzug nicht, Prüfsumme %s. Ein anderer Abzug desselben Spiels kann "
     "funktionieren. Der Hook wird trotzdem installiert.",
     "%s — title and ID come from the disc header (region %s). RetroAchievements does not "
     "know this exact dump, checksum %s. A different dump of the same game may work. The "
     "hook is installed anyway."},
    {"unbekannt", "unknown"},
    {"Es ist kein Pfad zur saroocfg.txt hinterlegt.", "No path to saroocfg.txt is set."},
    {"%s ist da, lässt sich aber nicht öffnen. Schreibschutz am Kartenleser oder die Datei "
     "ist gerade in Benutzung?",
     "%s exists but cannot be opened. Write protection on the card reader, or is the file "
     "in use?"},
    {"In %s gibt es diese Datei nicht: %s", "This file does not exist in %s: %s"},
    {"dem Ordner", "the folder"},
    {"Laufwerk %s ist nicht da. Die SD-Karte steckt vermutlich in der SAROO — während des "
     "Spielens ist das normal.",
     "Drive %s is not available. The SD card is probably in the SAROO — that is normal "
     "while playing."},
    {"Zugriff auf %s verweigert.", "Access to %s denied."},
    {"%s ist nicht erreichbar (Windows-Fehler %lu).", "%s is not reachable (Windows error %lu)."},
    {"Sicherung konnte nicht angelegt werden, es wurde nichts geschrieben.",
     "Could not create a backup, nothing was written."},
    {"saroocfg.txt nicht beschreibbar.", "saroocfg.txt is not writable."},
    {"Das Achievement-Set ist zu groß für RAW-TURN. Das Spiel läuft normal, aber ohne Achievements.",
     "The achievement set is too large for RAW-TURN. The game runs normally, but without achievements."},
    
    // --- Netz und RetroAchievements ---------------------------------------
    {"WinHttpOpen fehlgeschlagen", "WinHttpOpen failed"},
    {"Verbindung zu %s fehlgeschlagen", "Connection to %s failed"},
    {"Anfrage konnte nicht angelegt werden", "Could not create the request"},
    {"Senden fehlgeschlagen (Fehler %lu)", "Sending failed (error %lu)"},
    {"Keine Antwort (Fehler %lu)", "No response (error %lu)"},
    {"Ungültige Server-Adresse.", "Invalid server address."},
    {"Keine Antwort vom Server.", "No response from the server."},
    {"Anfragelimit erreicht, später erneut versuchen.", "Request limit reached, try again later."},
    {"Der Server hat die Anfrage abgelehnt.", "The server rejected the request."},
    {"Anmeldung ohne Zugangsmarke, das sollte nicht vorkommen.",
     "Login returned no token, this should not happen."},

    // --- Firmware ueber USB, Freischalt-Anzeige ----------------------------
    {"ACHIEVEMENT FREIGESCHALTET!",
     "ACHIEVEMENT UNLOCKED!"},
    {"Alle Dateien",
     "All files"},
    {"Update",
     "Update"},
    {"Die RAW-TURN-Firmware läuft schon auf der SAROO und ist aktuell.",
     "The RAW-TURN firmware is already running on the SAROO and is up to date."},
    {"Die RAW-TURN-Firmware läuft schon auf der SAROO.",
     "The RAW-TURN firmware is already running on the SAROO."},
    {"Die SD-Karte kann in der SAROO bleiben.",
     "The SD card can stay in the SAROO."},
    {"Firmware über USB aufspielen",
     "Install firmware over USB"},
    {"Dafür das Spiel verlassen und ins SAROO-Menü wechseln.",
     "Leave the game and go to the SAROO menu first."},
    {"Firmware wird übertragen. Saturn nicht ausschalten.",
     "Transferring firmware. Do not switch the Saturn off."},
    {"Firmware übertragen. Saturn jetzt einmal aus- und wieder einschalten.",
     "Firmware transferred. Now switch the Saturn off and on once."},
    {"Die Übertragung hat nicht geklappt. Details stehen im Protokoll.",
     "The transfer did not succeed. Details are in the log."},
        {"Firmware",
     "Firmware"},
    {"Die RAW-TURN-Firmware fehlt noch.",
     "The RAW-TURN firmware is not installed yet."},
    {"Schließ den USB-Adapter der SAROO an den PC an und schalte die Saturn ein.",
     "Connect the SAROO's USB adapter to the PC and switch the Saturn on."},
    {"Die Saturn muss im SAROO-Menü stehen.",
     "The Saturn has to be in the SAROO menu."},
    {"Die SD-Karte muss in der SAROO stecken und der USB-Adapter am PC. Schalte die Saturn ein. RAW-TURN verbindet sich von selbst.",
     "The SD card has to be in the SAROO and the USB adapter connected to the PC. Switch the Saturn on. RAW-TURN connects by itself."},
    {"Die SAROO antwortet nicht auf Befehle. Schalte die Saturn aus und wieder ein und versuche es noch einmal.",
     "The SAROO does not respond to commands. Switch the Saturn off and on and try again."},
    {"Auf der SAROO läuft nicht die offizielle Firmware v0.9. Spiele die Firmware mit der SD-Karte im PC auf.",
     "The SAROO is not running the official firmware v0.9. Install the firmware with the SD card in the PC."},
    {"Die Übertragung wurde unterbrochen. Schalte die Saturn aus und wieder ein und versuche es noch einmal.",
     "The transfer was interrupted. Switch the Saturn off and on and try again."},
    {"Die Firmware auf der SD-Karte ist unvollständig. Schalte die Saturn nicht aus und versuche es noch einmal. Hilft das nicht, spiele die Firmware mit der SD-Karte im PC auf.",
     "The firmware on the SD card is incomplete. Do not switch the Saturn off and try again. If that does not help, install the firmware with the SD card in the PC."},
    {"Firmware erfolgreich übertragen.",
     "Firmware transferred successfully."},
    {"Schalte die Saturn jetzt einmal aus und wieder ein.",
     "Now switch the Saturn off and on once."},
    {"Geschafft! Die RAW-TURN-Firmware läuft auf der SAROO.",
     "Done! The RAW-TURN firmware is running on the SAROO."},
    {"Spiel vorbereitet. Starte es jetzt noch einmal, dann zählen die Achievements.",
     "Game prepared. Start it once more now, then the achievements count."},
    {"Die Spiele ließen sich nicht lesen. Stelle die Saturn ins SAROO-Menü und versuche es noch einmal.",
     "The games could not be read. Put the Saturn in the SAROO menu and try again."},
    {"Fertig: %d Spiele vorbereitet, %d ohne Achievements.",
     "Done: %d games prepared, %d without achievements."},
    {"%d ließen sich nicht vorbereiten.",
     "%d could not be prepared."},
    {"Die Saturn so lange nicht bedienen und nicht ausschalten.",
     "Do not use the Saturn or switch it off meanwhile."},
    {"RAW-TURN kann alle Spiele auf der SD-Karte auf einmal vorbereiten. Dann zählen die Achievements schon beim ersten Start. Das dauert einige Minuten.",
     "RAW-TURN can prepare all games on the SD card at once. Achievements then count from the first start. This takes a few minutes."},
    {"Melde dich dafür zuerst bei RetroAchievements an.",
     "Log in to RetroAchievements first."},
    {"Alle Spiele über USB vorbereiten",
     "Prepare all games over USB"},
    {"Das Lesen der Spiele wurde unterbrochen. Schalte die Saturn einmal aus und wieder ein und versuche es noch einmal.",
     "Reading the games was interrupted. Switch the Saturn off and on again and try once more."},
    {"Einzelheiten zu den Achievements ein-/ausklappen", "Show/hide achievement details"},
    {"Gerade läuft ein Spiel. Geh auf der Saturn zurück ins SAROO-Menü.",
     "A game is running. Go back to the SAROO menu on the Saturn."},
    {"Spiele werden vorbereitet: %d %%",
     "Preparing games: %d %%"},
    {"Alles eingerichtet und vorbereitet. Starte jetzt ein Spiel.",
     "Everything is set up and prepared. Start a game now."},
    {"Die SAROO konnte das Spiel nicht lesen. Prüfe, ob es sich auf der Saturn starten lässt.",
     "The SAROO could not read the game. Check whether it starts on the Saturn."},
    {"Die SAROO hat das Speichern nicht bestätigt.",
     "The SAROO did not confirm saving."},
    {"%d Punkte",
     "%d points"},
    {"%d Punkte Softcore",
     "%d softcore points"},
    {"Stände anzeigen",
     "Show saves"},
    {"Platz %d",
     "Slot %d"},
    {"Platz 1 bis 4 speicherst und lädst du hier im Programm. Unter \"Controller\" liegen die Stände, die du beim Spielen mit L + R + Unten anlegst. Die letzten 10 bleiben erhalten, geladen werden sie hier.",
     "You save and load slots 1 to 4 here in the program. \"Controller\" holds the states you create while playing with L + R + Down. The last 10 are kept, and you load them here."},
    {"\"Stände anzeigen\" liest von der SD-Karte, welche Plätze belegt sind.",
     "\"Show saves\" reads from the SD card which slots are in use."},
    {"Zurück zur Original-Firmware",
     "Back to the original firmware"},
    {"Original-Firmware aufspielen",
     "Install original firmware"},
    {"Fertig. Auf der SAROO läuft wieder die Original-Firmware.",
     "Done. The SAROO is running the original firmware again."},
    {"Spielt über USB wieder die offizielle SAROO-Firmware v0.9 auf. Spiele und Spielstände bleiben erhalten. Achievements gibt es danach erst wieder, wenn du die RAW-TURN-Firmware neu aufspielst.",
     "Installs the official SAROO firmware v0.9 again over USB. Games and saves are kept. Achievements only work again after you reinstall the RAW-TURN firmware."},
        {"Optional: Firmware über den PC aufspielen (SD-Karte am PC angeschlossen)",
     "Optional: install the firmware from the PC (SD card connected to the PC)"},
        {"Ohne Vorbereitung beenden",
     "Finish without preparing"},
    {"Lade die offizielle SAROO-Firmware v0.9 als Grundlage. RAW-TURN baut seine Änderungen ein und spielt sie dann auf.",
     "Downloading the official SAROO firmware v0.9 as the base. RAW-TURN adds its changes and then installs the result."},
        {"Ist die Saturn aus, schalte sie ein. Läuft sie schon, schalte sie einmal aus und wieder ein.",
     "If the Saturn is off, turn it on. If it is already running, turn it off and on again."},
    {"Auf der SAROO läuft schon die Original-Firmware.",
     "The SAROO is already running the original firmware."},
    {"Startet die SAROO nicht mehr richtig: SD-Karte in den PC stecken, RAW-TURN neu starten und den Einrichtungsassistenten öffnen. Im Schritt Firmware gibt es für die SD-Karte am PC den Knopf \"Original wiederherstellen\".",
     "If the SAROO no longer starts properly: put the SD card into the PC, restart RAW-TURN and open the setup wizard. In the firmware step, the section for the SD card on the PC has the button \"Restore original\"."},
    {"(Die Original-Firmware lässt sich jederzeit in den Optionen wiederherstellen.)",
     "(You can restore the original firmware at any time in the options.)"},
    {"Alles eingerichtet. Jetzt fehlen nur noch die Spiele.",
     "Everything is set up. Only the games are left."},
    {"Deine Spiele (ROMs) und Spielstände werden dabei nicht verändert. RAW-TURN legt nur kleine eigene Dateien auf der Karte ab.",
     "Your games (ROMs) and saves are not changed. RAW-TURN only puts small files of its own on the card."},
    {"(Ohne Vorbereitung startest du jedes Spiel beim ersten Mal zweimal, damit die Achievements zählen.)",
     "(Without preparing, you start each game twice the first time so the achievements count.)"},
};

const Weitere kWeitere[] = {
#include "core/i18n_weitere.inc"
};

using Zeile = std::array<const char*, kSprachAnzahl>;

const std::unordered_map<std::string, Zeile>& Tabelle() {
    // Einmal aufgebaut, danach nur gelesen -- aus jedem Thread sicher.
    static const std::unordered_map<std::string, Zeile> t = [] {
        std::unordered_map<std::string, Zeile> m;
        for (const Paar& p : kTabelle) {
            Zeile z{};
            z[(int)Sprache::De] = p.de;
            z[(int)Sprache::En] = p.en;
            m.emplace(p.de, z);
        }
        for (const Weitere& w : kWeitere) {
            const auto it = m.find(w.de);
            if (it == m.end()) continue;
            for (int i = 0; i < 5; ++i) it->second[(int)Sprache::Es + i] = w.text[i];
        }
        return m;
    }();
    return t;
}

struct SprachInfo { const char* kennung; const char* name; };
const SprachInfo kSprachen[kSprachAnzahl] = {
    {"de", "Deutsch"}, {"en", "English"}, {"es", "Español"}, {"pt", "Português (Brasil)"},
    {"fr", "Français"}, {"it", "Italiano"}, {"pl", "Polski"},
};

}  // namespace

void SpracheSetzen(Sprache s) { gSprache = (int)s; }
Sprache AktuelleSprache()     { return (Sprache)gSprache.load(); }

const char* Kennung(Sprache s) { return kSprachen[(int)s].kennung; }
const char* Name(Sprache s)    { return kSprachen[(int)s].name; }

Sprache AusKennung(const char* kennung) {
    for (int i = 0; kennung && i < kSprachAnzahl; ++i)
        if (std::strcmp(kennung, kSprachen[i].kennung) == 0) return (Sprache)i;
    return Sprache::De;
}

const char* TIn(Sprache s, const char* de) {
    if (!de || s == Sprache::De) return de;
    const auto& t = Tabelle();
    const auto it = t.find(de);
    if (it == t.end()) return de;
    const char* text = it->second[(int)s];
    return text ? text : it->second[(int)Sprache::En];
}

const char* T(const char* de) { return TIn((Sprache)gSprache.load(), de); }

std::vector<const char*> AlleSchluessel() {
    std::vector<const char*> v;
    for (const Paar& p : kTabelle) v.push_back(p.de);
    return v;
}

bool Vollstaendig(const char* de) {
    const auto it = Tabelle().find(de);
    if (it == Tabelle().end()) return false;
    for (const char* text : it->second)
        if (!text || !*text) return false;
    return true;
}

}  // namespace i18n
