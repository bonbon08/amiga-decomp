# amiga-decomp

**Deutsch** | [English](README.en.md)

Zerlegt Amiga-Disketten-Images (ADF): Dateien extrahieren, Grafik nach PNG
wandeln, 68000-Code disassemblieren und über Ghidra nach Pseudo-C übersetzen.

## Installation

```sh
python3 -m venv .venv
.venv/bin/pip install -e '.[dev]'
```

## Benutzung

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

### Musik und Klänge

```sh
amidecomp sound disk.adf -o klang   # Module, Samples, Effekte
```

Erkannt werden ProTracker-Module (als `.mod` und einzelne Samples), IFF 8SVX und TFMX (Noten, Samples), auch mitten in
anderen Daten. Bei Turrican II spielt der Original-Abspieler des Spiels alle Lieder und Effekte der fünf Welten ab und
wird als WAV aufgenommen (braucht `unicorn`, SDL2 und gcc). Bei allen anderen übersetzten Spielen schreibt
`--dump-sounds DIR` während des Spielens jeden Klang mit, `--wav DATEI` (mit `--frames`) den ganzen Ton.

### Entpacker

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

### Disassembler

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

### Pseudo-C über Ghidra

Benötigt [Ghidra](https://github.com/NationalSecurityAgency/ghidra/releases)
(getestet mit 12.2) und ein JDK ab 25. Gesucht wird in `--ghidra`,
`GHIDRA_INSTALL_DIR`, `.tools/ghidra_*` und `/opt/ghidra`.

Segmente, Funktionen, Namen, Hardware-Register und OS-Aufrufe kommen aus der
eigenen Analyse, so steht im Ergebnis `exec_AllocMem(size, 0)` und
`COLOR00 = 0xf00`. Der Code ist zum Lesen und Verstehen gedacht: Er lässt sich
nicht direkt kompilieren, und Namen und Typen sind nur teilweise bekannt.
BCPL-Programme (viele Befehle aus AmigaDOS 1.x) und handgeschriebener Assembler
ergeben schwer lesbares C.

### Spiele nach C übersetzen

```sh
amidecomp port spiel.adf -o out/port --play        # selbst spielen, dabei lernen, dann übersetzen
amidecomp port spiel.adf --input lauf.txt --frames 5000   # ohne Fenster mit Eingabeskript
```

Das Ergebnis ist ein Linux-Programm (SDL2) samt lesbarem `code.c`. Kickstart wird nicht gebraucht.

- **Übersetzer** (`m68k2c.py`, `recomp.py`): Jeder 68000-Befehl ist einmal beschrieben. Daraus entstehen
  sowohl der übersetzte Code als auch ein Interpreter.
- **Allgemeine Laufzeit** (`runtime/`): Copper, Bitplanes, Sprites, Blitter, Paula, CIA, Laufwerk (MFM) und ein
  Mini-Ersatz für die exec-Aufrufe von Bootblöcken. Kein Code für einzelne Spiele.
- **Kein Sonderfall für nachgeladenen oder selbstverändernden Code:** Übersetzte Stücke gelten nur, solange
  der Speicher genau die Bytes enthält, aus denen sie entstanden sind. Sonst springt der Interpreter ein.
- **Lernen:** Ein Messlauf schreibt mit, welche Befehle ausgeführt wurden. Weitere Läufe mit demselben
  Ausgabeordner ergänzen das Gelernte.

Optionen des fertigen Programms: `--frames N` (ohne Fenster), `--shots DIR --every N`, `--wav DATEI`,
`--dump-sounds DIR`, `--no-picture`, `--save-state DATEI`, `--load-state DATEI`, `--autofire N` (Schüsse je Sekunde),
`--input DATEI`, `--interpret`, `--verify N` (jeden N-ten Block gegen den Interpreter rechnen), `--real-disk`.

**Bedienung:** Pfeile, Strg oder Enter = Feuer, Umschalt links (Controller: RB) = Dauerfeuer, F5/F9 = Stand sichern/laden
(neun Plätze, Auswahl im Menü, Ablage in `~/.local/share/amidecomp`), F11 = Vollbild, **F12 = Einstellungen** (am Controller Start). Dort lassen sich
Tastatur und Controller frei belegen (zwei Tasten je Aktion, Belegung je Controllermodell), Eingabegerät, Seitenverhältnis, Vollbild,
Remaster-Optionen, Lautstärke und Tonausgabe wählen. Controller dürfen im Betrieb ein- und ausgesteckt werden. Gespeichert wird in
`~/.config/amidecomp/einstellungen.txt`; die Bildoptionen dort gehen denen der Befehlszeile vor.

Getestet mit Turrican II (alle fünf Welten) und drei Trackloader-Demos, alle ohne Anpassung am Code.

Grenzen: Disketten, die AmigaDOS oder Workbench brauchen, laufen nicht. OCS/PAL, 1 MB Chip-RAM, CPU-Zeit auf Rasterzeilen genau, keine Kollisionsregister, Schreiben auf
Diskette wird nur quittiert.

### Remaster-Optionen

Die übersetzten Programme verstehen zusätzlich (frei kombinierbar; nur `--wide` greift über das Profil ins Spiel ein, siehe unten):

| Option | Wirkung |
|---|---|
| `--wide --profile amidecomp/profiles/turrican2.txt` | 16:9 mit zusätzlich sichtbaren Levelteilen statt Streckung |
| `--smooth-sky` | Copper-Farbstufen werden ein stufenloser Verlauf |
| `--hd N` | N-fache Auflösung |
| `--aa N`, `--smooth` | Kantenglättung 2x, 4x, 8x oder 16x (`--smooth` = 4x). Feiner als die Auflösung heißt: weiche statt harte Kanten |
| `--pack pack.bin` | eigene HD-Grafiken |
| `--dump-gfx DATEI` | benutzte Grafiken für ein Paket mitschneiden |

Grafikpaket anlegen:

```sh
out/port/spiel spiel.adf --dump-gfx g.bin          # spielen, danach Fenster schließen
amidecomp pack meinpaket --dump g.bin --auto       # orig/*.png und automatische 4x-Fassung in hd/
# hd/*.png bearbeiten (gleicher Name, einheitliches Vielfaches der Größe), dann:
amidecomp pack meinpaket
out/port/spiel spiel.adf --pack meinpaket/pack.bin
```

Die Laufzeit verfolgt durch jeden Blit, aus welcher Quellgrafik ein Pixel stammt. Pakete funktionieren deshalb
ohne Wissen über das Spiel, solange es mit dem Blitter zeichnet; Masken, Überdeckung und Farbblenden bleiben
erhalten. Hardware-Sprites (in Turrican II die Spielfigur) und mit der CPU Gezeichnetes werden nicht ersetzt.

Breitbild braucht eine Profildatei mit den Adressen der Kachelkarte (`hint` darin blendet einen Bedienhinweis ein).
Das Originalspiel zeichnet Gegner nur im alten Bildausschnitt und lässt sie erst an dessen Rand entstehen. Das Profil
gleicht das aus:

| Zeile | Bedeutung |
|---|---|
| `objects`, `shots`, `fine`, `frame` | Objektliste, Schüsse, Feinverschiebung, Bildwechsel: Gegner und Schüsse werden in den Randstreifen nachgezeichnet |
| `bullets`, `shake`, `ring` | gegnerische Kugeln; Erschütterung des Bildes; Ringpuffer (für animierte Kacheln) |
| `drawn ADRESSE LINKS` | Merker, ob das Spiel gerade Figuren zeichnet (bei Tod und Überblendung nicht), und kleinstes x, das seine Zeichenroutine verträgt; weiter links zeichnet die Laufzeit |
| `patch ADRESSE ALT NEU`, `code ADRESSE NEU` | Eingriff an fester Adresse, nur wenn alle alten Bytes stimmen |
| `level VON BIS`, `find ALT NEU` | Befehlsfolge im nachgeladenen Levelcode suchen und ersetzen, sobald ein Level läuft |

In Turrican II werden Gegner dadurch im Breitbild etwas früher aktiv als im Original. Wird das Breitbild abgeschaltet,
stellt die Laufzeit den Originalcode wieder her. Das Grafikformat der nachgezeichneten Figuren ist das von Turrican II.

### Alles in einer Datei

```sh
amidecomp bundle spiel.adf --learned out/port -o spiel \
    --profile amidecomp/profiles/turrican2.txt --options='--wide --smooth-sky --hd 4 --smooth'
./spiel                    # braucht weder Diskette noch Profil noch installiertes SDL
```

`--learned` ist der Ausgabeordner von `amidecomp port`. Mit `--pack pack.bin` kommt ein Grafikpaket dazu. SDL wird beim
ersten Mal geladen (feste Prüfsumme) und statisch gebaut, dafür ist `cmake` nötig. Eigene Optionen beim Start ergänzen
oder überstimmen die eingebauten. Die Datei läuft auf Linux-Systemen, deren glibc mindestens so neu ist wie die des
Baurechners. Sie enthält das Spiel selbst und darf deshalb nicht weitergegeben werden.

Pakete enthalten Originalgrafik und gehören nicht ins Repo.

## Stand

- [x] 1. ADF lesen (OFS/FFS, Links, Prüfsummen, Bootblock, `.adz`)
- [x] 2. Grafik: IFF/ILBM und rohe Bitplanes nach PNG
- [x] 3. Hunk-Loader und Disassembler
- [x] 4. Pseudo-C über Ghidra
- [x] 5. Entpacker: PowerPacker, Imploder, Turrican II
- [x] 6. Übersetzer 68000 → C mit allgemeiner Amiga-Laufzeit
- [x] 7. Remaster-Optionen: Breitbild, HD, Verläufe, Grafikpakete

### AGA-Spiele

```sh
amidecomp aga disk1.adf disk2.adf disk3.adf -o spiel     # eine Programmdatei, Disketten in DF0 bis DF3
```

Nachgebildet wird ein Amiga 1200 mit 68020, 2 MB Chip- und 8 MB Fast-RAM, 8 Bitebenen und 24-Bit-Farben. Diese Variante
läuft im Interpreter, ohne Übersetzung nach C und ohne Remaster-Optionen. Getestet mit Turrican 2 AGA 1.20 (alle fünf Welten).

Extended ADF (`UAE--ADF`) versteht die Laufzeit samt roher Spuren; Dateien holt das Werkzeug daraus nur bei Turrican II.
Nicht unterstützt: Long-Filename-Disketten (DOS\6, DOS\7) und die neuere Form `UAE-1ADF`.

## Tests

```sh
.venv/bin/python -m pytest
```

Die Tests erzeugen eigene Mini-Disketten. Echte Disk-Images sind
urheberrechtlich geschützt und gehören nicht ins Repo.

## Quellen

Der Aufbau von PowerPacker- und Imploder-Dateien ist im Quelltext von
[ancient](https://github.com/temisu/ancient) (Teemu Suutari, BSD-2-Clause)
dokumentiert, die Entpacker hier sind danach in Python geschrieben.
