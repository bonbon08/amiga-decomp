# Spiele nach C übersetzen

**Deutsch** | [English](GAMES.en.md) · [Zurück zur README](../README.md)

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

Grenzen: Startet eine Diskette über AmigaDOS, übernimmt ein kleiner Nachbau (Dateien, Startdatei, Fenster- und Grafikaufrufe, soweit die getesteten Spiele sie brauchen). Workbench-Programme laufen nicht. OCS/PAL, 1 MB Chip-RAM, CPU-Zeit auf Rasterzeilen genau, keine Kollisionsregister, Schreiben auf
Diskette wird nur quittiert.

## Mehrere Disketten und Originale

```sh
amidecomp port disk1.adf disk2.adf -o out/port --play     # die ersten vier liegen in DF0 bis DF3
amidecomp flux original.scp -o disketten                  # SuperCard-Pro-Abtastung in ADF umwandeln
```

Verlangt ein Spiel eine Diskette in DF0, wechselt man sie im F12-Menü unter „Diskette in DF0“. Im Eingabeskript geht das mit
`BILD disk NUMMER 0`. Bis zu zwölf Disketten sind möglich.

`flux` nimmt je Spur die sauberste Umdrehung. Spuren im AmigaDOS-Format werden zu Sektoren, alle anderen bleiben bitgenau erhalten
(`UAE-1ADF`, das auch andere Emulatoren lesen). Schwankt die Bitdichte einer Spur absichtlich (etwa bei Copylock), steht ihr Verlauf in einem Anhang der Datei, und die Laufzeit liest die Spur in echter Geschwindigkeit.

## Eingabeskripte

Eine Zeile je Ereignis: `BILD joy1 BITS`, `BILD key CODE 1|0`, `BILD mouse DX DY`, `BILD disk NUMMER 0`. Fünfzig Bilder sind eine Sekunde.
Joystick-Bits: 1 hoch, 2 runter, 4 links, 8 rechts, 16 Feuer, 32 zweiter Knopf; `joy0` ist der Mausanschluss. Tastencodes sind die des Amiga.

## Alles in einer Datei

```sh
amidecomp bundle spiel.adf --learned out/port -o spiel \
    --profile amidecomp/profiles/turrican2.txt --options='--wide --smooth-sky --hd 4 --smooth'
./spiel                    # braucht weder Diskette noch Profil noch installiertes SDL
```

`--learned` ist der Ausgabeordner von `amidecomp port`. Mit `--pack pack.bin` kommt ein Grafikpaket dazu. SDL wird beim
ersten Mal geladen (feste Prüfsumme) und statisch gebaut, dafür ist `cmake` nötig. Eigene Optionen beim Start ergänzen
oder überstimmen die eingebauten. Die Datei läuft auf Linux-Systemen, deren glibc mindestens so neu ist wie die des
Baurechners. Sie enthält das Spiel selbst und darf deshalb nicht weitergegeben werden.

## AGA-Spiele

```sh
amidecomp aga disk1.adf disk2.adf disk3.adf -o spiel     # eine Programmdatei, Disketten in DF0 bis DF3
```

Nachgebildet wird ein Amiga 1200 mit 68020, 2 MB Chip- und 8 MB Fast-RAM, 8 Bitebenen und 24-Bit-Farben. Diese Variante
läuft im Interpreter, ohne Übersetzung nach C und ohne Remaster-Optionen. Getestet mit Turrican 2 AGA 1.20 (alle fünf Welten).
