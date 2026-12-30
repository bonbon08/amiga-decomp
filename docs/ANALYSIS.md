# Disketten zerlegen

**Deutsch** | [English](ANALYSIS.en.md) · [Zurück zur README](../README.md)

```sh
amidecomp info disk.adf             # Überblick: Dateisystem, Bootblock
amidecomp ls disk.adf               # Dateien auflisten
amidecomp extract disk.adf -o out   # Bootblock und Dateien extrahieren

amidecomp gfx disk.adf -o bilder    # alle erkannten Bilder als PNG
amidecomp view datei -o view.html   # rohe Bitplanes im Browser durchsuchen
amidecomp copper datei              # Copperlisten (Paletten) suchen
amidecomp planes datei -W 320 -H 256 -d 5 --offset 0x1234 -o bild.png

amidecomp disasm disk.adf -o asm    # alle Programme und den Bootblock
amidecomp disasm --raw code.bin --base 0x40000 --entry 0x40010

amidecomp decompile disk.adf -o c --only name   # Pseudo-C über Ghidra
```

`gfx` erkennt IFF-ILBM (auch HAM, EHB, 24 Bit), PBM, Workbench-Icons und das
LZHUF-gepackte PIK-Format von Space 1889, dazu ILBMs mitten in anderen Daten.
Rohe Bitplanes haben keinen Kopf: Position, Breite und Farbtiefe findet man mit
`view`, der Viewer zeigt dann den passenden `planes`-Befehl an.

## Musik und Klänge

```sh
amidecomp sound disk.adf -o klang   # Module, Samples, Effekte
```

Erkannt werden ProTracker-Module (als `.mod` und einzelne Samples), IFF 8SVX und TFMX (Noten, Samples), auch mitten in
anderen Daten. Bei Turrican II spielt der Original-Abspieler des Spiels alle Lieder und Effekte der fünf Welten ab und
wird als WAV aufgenommen (braucht `unicorn`, SDL2 und gcc). Bei allen anderen übersetzten Spielen schreibt
`--dump-sounds DIR` während des Spielens jeden Klang mit, `--wav DATEI` (mit `--frames`) den ganzen Ton.

Findet `sound` oder `gfx` auf einer startfähigen Diskette nichts Offenes, weil das Spiel gepackt ist, läuft das Spiel ohne Fenster und wird mitgeschnitten:
Klänge nach `klaenge/`, der ganze Ton nach `mitschnitt.wav`, Grafiken nach `grafiken/`, Bildschirmfotos nach `bildschirm/`. Bekannte Spiele spielen dabei ihre
Vorführung, andere laufen eine Minute ohne Eingaben. Es kommt nur heraus, was in dieser Zeit vorkommt. Weitere Disketten mit `--disk`, abschalten mit `--no-play`.

## Entpacker

```sh
amidecomp unpack disk.adf -o out    # PowerPacker (PP20) und Imploder (IMP!)
```

`gfx`, `disasm` und `decompile` entpacken solche Dateien automatisch. Selbst
entpackende Programme (Entpacker im Programm eingebaut) werden nicht unterstützt.

Spieleigene Packer lassen sich mit `amidecomp.emu` lösen: Es führt die originale
Entpackroutine in einem 68000-Emulator aus (`pip install -e '.[emu]'`). Darauf
baut die Unterstützung für Turrican II auf: `extract` liest dort die Dateitabelle
und entpackt Level und Musik. `MAIN` ist der Hauptcode:

```sh
amidecomp extract turrican2.adf -o t2
amidecomp disasm --raw t2/files/MAIN --base 0xc0 -o t2/asm
```

## Disassembler

Er folgt dem Kontrollfluss ab dem Programmstart, den Symbolen, den
Library-Tabellen (RomTag) und relozierten Zeigern. Alles nicht Erreichte bleibt
als Daten stehen. Hardware-Register und OS-Aufrufe stehen als Kommentar dahinter:

- `exec/OpenLibrary(...)`: die Library ist aus dem Datenfluss bekannt
- `... ?`: die Library ist aus einem Strukturfeld geraten
- `LVO -306 (Library unbekannt)`: nicht bestimmbar

Selbst entpackende Programme werden erkannt, aber nicht entpackt. Overlays werden nicht
analysiert. Die Ausgabe ist zum Lesen gedacht und nicht auf Reassemblierung
geprüft. `lvo.json` ist aus den FD-Dateien von
[amitools](https://github.com/cnvogelg/amitools) erzeugt.

## Pseudo-C über Ghidra

Benötigt [Ghidra](https://github.com/NationalSecurityAgency/ghidra/releases)
(getestet mit 12.2) und ein JDK ab 25. Gesucht wird in `--ghidra`,
`GHIDRA_INSTALL_DIR`, `.tools/ghidra_*` und `/opt/ghidra`.

Segmente, Funktionen, Namen, Hardware-Register und OS-Aufrufe kommen aus der
eigenen Analyse, so steht im Ergebnis `exec_AllocMem(size, 0)` und
`COLOR00 = 0xf00`. Der Code ist zum Lesen und Verstehen gedacht: Er lässt sich
nicht direkt kompilieren, und Namen und Typen sind nur teilweise bekannt.
BCPL-Programme (viele Befehle aus AmigaDOS 1.x) und handgeschriebener Assembler
ergeben schwer lesbares C.
