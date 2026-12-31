# amidecomp

[Deutsch](README.md) | **English**

Takes Amiga disks apart and translates games that bring their own loader into native Linux programs:

- **Translate:** 68000 code becomes C and runs on a purpose-built Amiga runtime, without a Kickstart ROM. Samples can be verified against the interpreter.
- **Refresh:** higher resolution, edge smoothing, your own graphics packs and, with a matching profile, widescreen.
- **Play:** start menu with a running demo, save states, up to eight controllers, network multiplayer.
- **Take apart:** files, graphics (PNG), music and sounds (WAV, MOD), assembly and pseudo-C via Ghidra.
- **Originals:** also reads raw flux dumps (`.scp`).

> This project contains **no games, disks or ROMs**. You need disks of your own. It is an unofficial fan project and not affiliated with the
> rights holders.

![The amidecomp window](docs/img/gui.png)

## Installation

Linux with Python 3.11 or newer. Translating games also needs `gcc` and SDL 2; single-file programs need `cmake` as well.

```sh
python3 -m venv .venv
.venv/bin/pip install -e .
```

## Three steps to your own program

```sh
amidecomp port game.adf -o out/port --play              # play; the tool learns from it, then translates
out/port/game game.adf --hd 4 --smooth                  # start the translated game, F12 = settings
amidecomp bundle game.adf --learned out/port -o game    # put everything into one file
```

Prefer a window? `amidecomp gui` walks you through the same steps and also takes disks apart, see [Graphical interface](docs/GUI.en.md).

Code that was not reached while playing is run by the interpreter. Further runs with the same folder add to what was learned.
**Not every game runs:** AmigaDOS is recreated only as far as the tested games need it; Workbench programs do not run. See [Tested games](docs/COMPATIBILITY.en.md).

## Documentation

| Page | Contents |
|---|---|
| [Graphical interface](docs/GUI.en.md) | everything with the mouse: translating, graphics packs, taking disks apart |
| [Performance display and recordings](docs/RECORDING.en.md) | frames per second, record and replay games without video |
| [Translating games to C](docs/GAMES.en.md) | translator, controls, network play, several disks, originals, single file, AGA |
| [Pi, RG350M, Switch](docs/DEVICES.en.md) | building games for Raspberry Pi (32 bit), RG350M and Nintendo Switch |
| [Mods and saves](docs/MODS.en.md) | using and making mods, exporting and importing saves |
| [Remaster options](docs/REMASTER.en.md) | resolution, smoothing, graphics packs, widescreen profiles |
| [Taking disks apart](docs/ANALYSIS.en.md) | files, graphics, sound, unpackers, assembly, pseudo-C |
| [Tested games](docs/COMPATIBILITY.en.md) | what runs and what does not |
| [Contributing](CONTRIBUTING.md) | bug reports, tests |

Program messages and the settings menu are in German.

## Licence and legal notes

Copyright © 2026 bonbon08. The program code is licensed under the [GNU GPL, version 3 or later](LICENSE). It comes **without any warranty or
liability**, to the extent permitted by law. Third-party parts and their licences are listed in [THIRD-PARTY.md](THIRD-PARTY.md).

The licence does not cover games. A program you build contains code and data of the game and **must not be passed on**; the same goes for
generated C, graphics packs and sounds. Whether you may convert your disk depends on the law of your country.
