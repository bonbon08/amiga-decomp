# Raspberry Pi, RG350M und Nintendo Switch

[English](DEVICES.en.md)

`bundle` und `aga` bauen mit `--target` für ein anderes Gerät. Gelernt wird wie immer am PC.

```
amidecomp bundle disk1.adf disk2.adf --learned out/port/spiel -o Spiel --target pi        →  Spiel_pi
amidecomp bundle disk1.adf disk2.adf --learned out/port/spiel -o Spiel --target rg350     →  Spiel.opk
amidecomp bundle disk1.adf disk2.adf --learned out/port/spiel -o Spiel --target switch    →  Spiel.nro
```

Die Werkzeuge holt das Programm beim ersten Mal selbst nach `~/.cache/amidecomp/geraete/`.

| Gerät | Voraussetzung auf dem PC | Auf dem Gerät |
|---|---|---|
| Raspberry Pi, 32 Bit | `clang`, `lld` | Raspberry Pi OS ab Bullseye, `sudo apt install libsdl2-2.0-0`. Läuft vom ersten Pi an (ARMv6). Datei ausführbar machen und starten |
| RG350M | `squashfs-tools` | OpenDingux. Datei nach `/media/sdcard/apps` oder `/media/data/apps` kopieren |
| Nintendo Switch | devkitPro mit `switch-dev` und `switch-sdl2`, oder Docker mit `devkitpro/devkita64` | Konsole mit Homebrew. Datei nach `/switch` auf der Speicherkarte kopieren, im Homebrew-Menü starten; am besten nicht aus dem Album, dort ist der Speicher knapp |

## Bedienung

| | RG350M | Switch |
|---|---|---|
| Menü | Start | + |
| Feuer, zweiter Knopf | A, B | B oder Y, X |
| Amiga-Leertaste, Escape | X, Select | A, − |
| Dauerfeuer | Y | R |
| Umschalttasten (Flipper) | L1, R1 | ZL, ZR |
| Stand sichern, laden | L2, R2 | im Menü |

F-Tasten, Ziffern und Buchstaben schickt im Menü „Amiga-Taste drücken“ ans Spiel: mit links und rechts wählen, dann bestätigen. Alles lässt sich umbelegen.

Schafft das Gerät keine 50 Bilder je Sekunde, lässt das Programm Bilder aus, statt das Spiel zu bremsen. Vergrößerung und Kantenglättung sind für die schwachen Geräte zu teuer; auf dem RG350M sind sie immer aus und fehlen im Menü.

Im Menü der Switch bestätigt A, und B geht zurück. Das Bild füllt dort immer den Bildschirm, in der Hand wie am Fernseher; „Vollbild“ gibt es nicht.

## Spielstände

Speicherstände sind auf allen Geräten gleich aufgebaut. „Export und Import“ im Startmenü (siehe [Mods und Spielstände](MODS.md)) bringt sie vom PC aufs Gerät und zurück.
Die ZIP-Datei liegt auf der Switch unter `/switch/amidecomp/`, auf dem RG350M im eigenen Ordner (`HOME`). Dort hinein kommt auch eine Datei zum Importieren.

## Grenzen

- Weiterlernen geht nur auf dem Pi, wenn dort `python3` und `gcc` installiert sind. Auf RG350M und Switch bleibt der Rest beim Interpreter.
- Geprüft sind Pi und RG350M mit QEMU und den Bibliotheken des Geräts: gleiche Bilder, gleiche Speicherstände wie am PC. Pi: Bubble Bobble, Dune II, Lemmings, Worms. RG350M: Bubble Bobble, Flashback, Lotus 2, Populous, Turrican 2 AGA. Das Tempo sagt QEMU nicht voraus. Beim RG350M gegen OpenDingux 2022-09-22 und die Firmware mit altem Kern von 2020-12-27.
- Auf echten Geräten ist diese Fassung noch nicht ausprobiert, die für die Switch nur gebaut. Steuerung und Bildgröße der Switch arbeiten wie im Schwesterprojekt [gba-decomp](https://github.com/bonbon08/gba-decomp), das auf einer echten Konsole läuft. Rückmeldungen sind willkommen.
