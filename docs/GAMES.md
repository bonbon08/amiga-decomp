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

**Nur Tastatur:** „Rollen“ (Scroll Lock) oder die Menüzeile „Eingabe“ wechselt zwischen Tastatur + Controller, nur Tastatur (als Joystick; angesteckte
Controller zählen nicht) und Amiga-Tastatur (alle Tasten gehen unverändert ans Spiel, als wäre kein Joystick da). „Richtungen steuern: Mauszeiger“ bewegt
die Amiga-Maus mit Pfeiltasten oder Controller.

**Mehrere Spieler:** Bis zu acht Controller. Ab zwei Controllern bekommt bei Spielen für zwei jeder seinen eigenen Anschluss, sonst steuern alle dieselbe Figur
(reihum spielen). „Spieler gleichzeitig“ stellt 1 bis 4 fest ein, „Geräte verteilen“ ordnet jedes Gerät einem Spieler zu, auch eine zweite Tastaturbelegung
(W A S D, Tab = Feuer). Spieler 3 und 4 sitzen am Vier-Spieler-Adapter des Druckeranschlusses; den muss das Spiel kennen, und mit keinem der getesteten Spiele
wurde er bisher benutzt. Die Steuerung merkt sich das Programm je Spiel.

Grenzen: Startet eine Diskette über AmigaDOS, übernimmt ein kleiner Nachbau (Dateien, Startdatei, Fenster- und Grafikaufrufe, soweit die getesteten Spiele sie brauchen). Workbench-Programme laufen nicht. OCS/PAL, 1 MB Chip-RAM, CPU-Zeit auf Rasterzeilen genau, keine Kollisionsregister.

## Speichern auf Diskette

Was ein Spiel auf Diskette schreibt (Spielstände, Bestenlisten), landet in `~/.local/share/amidecomp/<Kennung>/` und ist beim nächsten Start wieder da. Das
Abbild selbst bleibt unverändert; wer den Ordner löscht, hat wieder die ursprüngliche Diskette. Verlangt ein Spiel eine eigene Spielstanddiskette, stellt
das Profil eine leere bereit und legt sie im richtigen Moment ein.

## Spielprofile

`amidecomp/profiles/` enthält für jedes getestete Spiel eine Textdatei. `port`, `bundle` und `aga` wählen sie an der ersten Diskette (Zeile `disk`) selbst aus.
Adressen und Bytes sind hexadezimal. Regeln mit Adressen gelten nur, solange der Prozessor in diesem Bereich arbeitet und dort genau diese Bytes liegen.

| Zeile | Bedeutung |
|---|---|
| `name TEXT`, `info TEXT` | Fenstertitel; Bedienhinweis nach dem Start |
| `disk KENNUNG` | Diskette, zu der das Profil gehört (mehrfach möglich); so heißt auch der Ordner mit den Spielständen |
| `input joystick\|mouse\|keys`, `port 1\|2`, `players N` | Vorgaben der Steuerung |
| `hint VON BIS BYTES TEXT` | Hinweis einblenden |
| `press VON BIS BYTES maus\|maus2\|feuer\|leer\|return\|escape BILDER` | nach so vielen Bildern von selbst drücken |
| `insert VON BIS BYTES DISKETTE [BILDER]` | Diskette von selbst einlegen |
| `blankdisk`, `borrow VON BIS BYTES DISKETTE` | leere Diskette anhängen; Diskette nur so lange einlegen, wie das Spiel in diesem Bereich ist |
| `savedisk NAME` | Spielstanddiskette für Spiele, die über AmigaDOS speichern |
| `type TEXT` | Frage in der AmigaDOS-Konsole beantworten (je Zeile eine) |
| `nodisks` | niemand muss Disketten wechseln: Zeile im Menü entfällt |
| `nowide TEXT` | warum es kein Breitbild gibt |

Die Zeilen für Breitbild stehen unter [Remaster-Optionen](REMASTER.md).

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
amidecomp bundle spiel.adf --learned out/port -o spiel --options='--wide --smooth-sky --hd 4 --smooth'
./spiel                    # braucht weder Diskette noch Profil noch installiertes SDL
```

`--learned` ist der Ausgabeordner von `amidecomp port`. Ein eigenes Profil gibt man mit `--profile DATEI` an. Mit `--pack pack.bin` kommt ein Grafikpaket dazu. SDL wird beim
ersten Mal geladen (feste Prüfsumme) und statisch gebaut, dafür ist `cmake` nötig. Eigene Optionen beim Start ergänzen
oder überstimmen die eingebauten. Die Datei läuft auf Linux-Systemen, deren glibc mindestens so neu ist wie die des
Baurechners. Sie enthält das Spiel selbst und darf deshalb nicht weitergegeben werden.

## AGA-Spiele

```sh
amidecomp aga disk1.adf disk2.adf disk3.adf -o spiel     # eine Programmdatei, Disketten in DF0 bis DF3
```

Nachgebildet wird ein Amiga 1200 mit 68020, 2 MB Chip- und 8 MB Fast-RAM, 8 Bitebenen und 24-Bit-Farben. Diese Variante
läuft im Interpreter, ohne Übersetzung nach C und ohne Remaster-Optionen. Getestet mit Turrican 2 AGA 1.20 (alle fünf Welten).
