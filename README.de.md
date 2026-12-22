# RAW-TURN

RetroAchievements auf einer echten Sega Saturn. Kein Emulator, kein
Disc-Patch.

[English version](README.md) · [Projektseite](https://liquid-wq.github.io/raw-turn/)

![Ein Achievement wird freigeschaltet, während Sonic Jam auf einer echten Saturn läuft](docs/rawturn_unlock.gif)

RAW-TURN verbindet eine echte Sega Saturn, eine SAROO-Kartusche und
RetroAchievements. Eine kleine Ergänzung der SAROO-Firmware liest während des
Spiels die Werte, die ein Achievement-Set braucht, und gibt sie über einen
seriellen Adapter an den PC weiter. Das Programm dort prüft die Achievements
und schaltet sie auf deinem RetroAchievements-Konto frei. Das Spiel selbst
bleibt unverändert.

Wird ein Achievement freigeschaltet, erscheint eine Karte am Bildschirmrand.
In den Optionen lässt sie sich stattdessen im Programmfenster anzeigen.

## Was du brauchst

- Eine SAROO-Kartusche. RAW-TURN wird auf der Platinenversion V1.66
  (STM32H750) entwickelt und getestet. Andere Versionen mit demselben Chip und
  den Pads J2 können funktionieren, sind aber ungetestet. Ältere Platinen mit
  STM32F103 werden nicht unterstützt.
- Eine originale Sega Saturn
- Einen USB-Seriell-Adapter, auf 3,3 V eingestellt
- Windows
- Ein kostenloses RetroAchievements-Konto

Der Adapter kommt an die fünf Pads mit der Aufschrift `G C D T R` auf der
SAROO-Platine, genannt J2: G an Masse, T an RXD des Adapters, R an TXD des
Adapters. C und D bleiben frei. Wo J2 liegt und wie verdrahtet wird, zeigt
[docs/WIRING.md](docs/WIRING.md) (englisch).

![Anschluss des USB-Seriell-Adapters an J2 der SAROO](docs/j2_wiring.svg)

## Los geht's

1. Die neueste Fassung herunterladen, entpacken und `raw-turn.exe` starten.
   Der Einrichtungsassistent öffnet sich von selbst und führt dich durch alle
   Schritte.
2. Die SD-Karte bleibt in der SAROO. Den USB-Adapter an den PC anschließen und
   die Saturn einschalten. Das Programm findet die SAROO selbst und spielt die
   RAW-TURN-Firmware über USB auf. Danach die Saturn einmal aus- und wieder
   einschalten.
3. Mit dem RetroAchievements-Konto anmelden.
4. Auf **Alle Spiele über USB vorbereiten** klicken. Das dauert einige Minuten,
   danach zählen die Achievements schon beim ersten Start eines Spiels. Der
   Schritt ist freiwillig. Ohne ihn startest du jedes Spiel beim ersten Mal
   zweimal.
5. Ein Spiel starten. Das Programm erkennt es und zeigt seine Achievements.

Für den Weg über USB muss auf der SAROO die offizielle Firmware v0.9 laufen.
Du kannst die Firmware auch mit der SD-Karte im PC aufspielen, der Assistent
bietet beide Wege an.

Das Programm liefert keine SAROO-Firmware mit. Es lädt die offizielle Firmware
v0.9 von tpunix von der Release-Seite des SAROO-Projekts oder nimmt sie von
deiner Karte und wendet meine Patches auf deinem PC darauf an. Gepatcht werden
nur die beiden Dateien, die die SAROO bei jedem Start von der Karte lädt, das
STM32-Programm und das Saturn-Programm. Der FPGA bleibt der offizielle. Deine
Spiele und Spielstände werden nicht verändert.

In den **Optionen** kommst du jederzeit zur offiziellen Firmware zurück.

## Popups auf dem Fernseher (freiwillig)

Spielst du über ein OSSC, kann RAW-TURN die Achievement-Popups direkt im Bild
auf dem Fernseher zeigen. Die OK-Taste der OSSC-Fernbedienung öffnet die
Achievement-Liste des laufenden Spiels. Dafür brauchst du ein OSSC mit der
Firmware [RAW-BEAM](https://github.com/liquid-wq/raw-beam) und einen
USB-Blaster. Einschalten kannst du es im letzten Schritt des
Einrichtungsassistenten oder in den **Optionen**. Wie der USB-Blaster
angeschlossen wird, zeigt die
[Anleitung](https://liquid-wq.github.io/raw-beam/setup.html#blaster) (englisch).

## Speicherstände

L + R + Unten am Pad legt sofort einen Schnellstand an. Die letzten zehn
Schnellstände bleiben erhalten. Vier weitere Slots und das Laden aller Stände
findest du im Programmfenster unter **Speicherstände**, mit Datum, Uhrzeit und
Spielzeit jedes Stands. Beim Speichern und Laden steht das Spiel einige
Sekunden still.

Laden klappt am besten innerhalb derselben Szene eines Spiels. Ton und
Disc-Zugriff gehören nicht zum Speicherstand.

Im SAROO-Menü gibt es einen neuen Eintrag, **RetroAchievements**. Er zeigt die
vorbereiteten Spiele, einzelne lassen sich dort entfernen.

## Gut zu wissen

- Hardcore gibt es noch nicht. Jede Freischaltung wird als Softcore gezählt.
- Einige sehr große Achievement-Sets passen nicht hinein. Das Programm sagt es
  dir, und das Spiel läuft normal ohne Achievements.
- Das Programm gibt es auf Deutsch, Englisch, Spanisch, Portugiesisch,
  Französisch, Italienisch und Polnisch.
- Gibt es eine neue Version, meldet sich das Programm und kann sich selbst
  aktualisieren.

## Aufbau des Repositorys

In `tool/` liegt das Programm. In `docs/` liegen die Projektseite und die
Anschlussanleitung.

## Fehler und Rückmeldungen

Fehler bitte über [GitHub Issues](https://github.com/liquid-wq/raw-turn/issues)
melden, mit Spiel, Hardware und dem Protokoll aus dem Programmfenster. Nur
dort verfolge ich sie.

## Lizenz

RAW-TURN ist kostenlos nutzbar. Der Quelltext ist öffentlich zum Lesen und
Prüfen, aber nicht Open Source — siehe [LICENSE](LICENSE). Fremdkomponenten
stehen in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

Für andere Konsolen gibt es ebenfalls Fassungen:
[MEGA-RAW](https://github.com/liquid-wq/mega-raw) (Mega Drive),
[RAW-NES](https://github.com/liquid-wq/raw-nes) (NES),
[RAW-SNES](https://github.com/liquid-wq/raw-snes) (Super Nintendo) und
[DREAM-RAW](https://github.com/liquid-wq/dream-raw) (Dreamcast).

Liqui
