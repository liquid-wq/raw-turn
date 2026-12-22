# RAW-TURN

RetroAchievements on a real Sega Saturn. No emulator, no disc patch.

[Deutsche Fassung](README.de.md) · [Project page](https://liquid-wq.github.io/raw-turn/)

![An achievement unlocking while Sonic Jam runs on a real Saturn](docs/rawturn_unlock.gif)

RAW-TURN connects a real Sega Saturn, a SAROO cartridge and
RetroAchievements. A small addition to the SAROO firmware reads the values an
achievement set needs while the game runs and passes them to the PC over a
serial adapter. The program on the PC checks the achievements and unlocks them
on your RetroAchievements account. The game itself stays untouched.

When an achievement unlocks, a card appears at the edge of your screen. Under
Options you can show it inside the program window instead.

## What you need

- A SAROO cartridge. RAW-TURN is developed and tested on board revision
  V1.66 (STM32H750). Other revisions with the same chip and the J2 pads may
  work, but are untested. Older boards with an STM32F103 are not supported.
- An original Sega Saturn
- A USB-to-serial adapter set to 3.3 V
- Windows
- A free RetroAchievements account

The adapter goes onto the five pads marked `G C D T R` on the SAROO board,
called J2: G to ground, T to the adapter's RXD, R to the adapter's TXD. C and
D stay free. [docs/WIRING.md](docs/WIRING.md) shows where J2 is and how to
wire it.

![Wiring of the USB serial adapter to J2 on the SAROO](docs/j2_wiring.svg)

## Getting started

1. Download the latest release, unpack it and start `raw-turn.exe`. The setup
   wizard opens by itself and guides you through every step.
2. Leave the SD card in the SAROO, connect the USB adapter to the PC and
   switch the Saturn on. The program finds the SAROO by itself and installs
   the RAW-TURN firmware over USB. Then switch the Saturn off and on once.
3. Log in with your RetroAchievements account.
4. Click **Prepare all games over USB**. This takes a few minutes, and after
   that the achievements count from the first start of a game. You can skip
   this step. Each game then has to be started twice the first time.
5. Start a game. The program recognises it and shows its achievements.

Installing over USB needs the official SAROO firmware v0.9 on the cartridge.
You can also install with the SD card in the PC; the wizard offers both ways.

The program does not ship any SAROO firmware. It downloads the official
firmware v0.9 by tpunix from the SAROO project's release page, or takes it
from your card, and applies my patches to it on your PC. Only the two files
the SAROO loads from the card at every start are patched, the STM32 program
and the Saturn program. The FPGA stays the official one. Your games and saves
are not changed.

Under **Options** you can go back to the official firmware at any time.

## Popups on your TV (optional)

If you play through an OSSC, RAW-TURN can show achievement popups right in the
picture on your TV. The OK button on the OSSC remote opens the achievement
list of the running game. This needs an OSSC with the
[RAW-BEAM](https://github.com/liquid-wq/raw-beam) firmware and a USB-Blaster.
Switch it on in the last step of the setup wizard or under **Options**. The
[setup guide](https://liquid-wq.github.io/raw-beam/setup.html#blaster) shows
how to connect the USB-Blaster.

## Save states

L + R + Down on the pad saves a quick state at once. The last ten quick
states are kept. Four more slots, and loading of all states, are in the
program window under **Save states**, with date, time and play time of each
state. A save or load stops the game for a few seconds.

Loading works best within the same scene of a game. Sound and disc access
are not part of a save state.

The SAROO menu has a new entry, **RetroAchievements**. It lists the games
that are prepared and lets you remove single ones.

## Good to know

- Hardcore is not available yet. Every unlock is recorded as Softcore.
- A few very large achievement sets do not fit. The program tells you, and the
  game runs normally without achievements.
- The program is available in English, German, Spanish, Portuguese, French,
  Italian and Polish.
- When a new version is out, the program tells you and can update itself.

## Repository layout

`tool/` holds the program. `docs/` holds the project page and the wiring
guide.

## Bugs and feedback

Please report bugs through [GitHub Issues](https://github.com/liquid-wq/raw-turn/issues),
with the game, your hardware and the log from the program window. That is the
only place I track them.

## License

RAW-TURN is free to use. The source is public to read and audit, but it is
not open source — see [LICENSE](LICENSE). Third-party components are listed
in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

There are counterparts for other consoles too:
[MEGA-RAW](https://github.com/liquid-wq/mega-raw) (Mega Drive),
[RAW-NES](https://github.com/liquid-wq/raw-nes) (NES),
[RAW-SNES](https://github.com/liquid-wq/raw-snes) (Super Nintendo) and
[DREAM-RAW](https://github.com/liquid-wq/dream-raw) (Dreamcast).

Liqui
