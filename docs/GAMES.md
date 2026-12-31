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
- **Suchen:** Aus Speicherabbildern des Messlaufs verfolgt `explore.py` zusätzlich alle Sprünge, Tabellen und Zeiger und übersetzt
  so auch Code, der noch nie an der Reihe war.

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

## Weitermachen und Weiterlernen

Beim Schließen (auch beim Wechsel ins Startmenü) sichert das Programm den Spielstand von selbst. Beim nächsten Start steht oben im Startmenü „Weitermachen“.
Die neun Plätze für F5/F9 bleiben davon unberührt. Wer ein neues Spiel beginnt und es nach weniger als 30 Sekunden wieder schließt, behält den alten Stand.
Netzwerkspiele werden nicht gesichert.

Was beim Spielen noch der Interpreter ausführen musste, merkt sich das Programm. Beim nächsten Start übersetzt es genau diesen Teil und lädt ihn dazu;
gibt es nichts Neues, entfällt der Schritt. Esc überspringt ihn. Dafür müssen `python3` (ab 3.11) und `gcc` oder `clang` installiert sein, sonst läuft das Spiel wie bisher.
Programmdatei und Spielstände ändern sich nicht: Alles Gelernte liegt daneben unter `~/.local/share/amidecomp/KENNUNG/gelernt/` und darf jederzeit gelöscht werden.
Es enthält Code aus dem Spiel, also nicht weitergeben. Abschalten: „Weiterlernen“ in den Einstellungen oder `--no-learn`. Im Netzwerkspiel gilt nur
der Code der Programmdatei, damit alle Rechner gleich laufen.

## Startmenü

Das fertige Programm beginnt mit einem Menü: Spielen, Stand laden, [Export und Import, Mods](MODS.md), Mehrspieler im Netzwerk, Einstellungen, Beenden. Dahinter läuft das Spiel als Vorführung.
Bringt ein Profil Varianten mit (Zeile `variant`), steht dort auch eine Auswahl, etwa die Tische von Pinball Fantasies. `--play` startet ohne Menü, dauerhaft geht
das mit „Startmenü beim Start“ in den Einstellungen. „Zum Startmenü“ im F12-Menü führt zurück.

Die Vorführung ist ein Eingabeskript aus `amidecomp/demos/` mit den Zeilen `BILD start` und `BILD end`. `bundle` und `aga` spielen beim Bauen bis `start` und legen den
Speicherstand ins Programm. Ohne Skript läuft das Spiel im Hintergrund ohne Eingaben von vorn.

## Mehrspieler im Netzwerk

Einer öffnet im Startmenü unter „Mehrspieler im Netzwerk“ ein Spiel, die anderen finden es im selben Netz in der Liste oder geben die Adresse ein. Bis zu vier Rechner
können mitspielen. Kennt das Spiel nur einen Spieler, steuern alle gemeinsam.

- Alle brauchen **dieselbe Programmdatei**; abweichende Fassungen werden abgelehnt.
- Auf jedem Rechner läuft das ganze Spiel, übertragen werden nur die Eingaben. Je nach Leitung kommen sie einige Bilder verzögert an. Alle 100 Bilder
  werden die Speicher verglichen; weicht einer ab, bekommt er den Stand des Gastgebers.
- Ein Netzwerkspiel beginnt immer von vorn, ohne Speicherstände und ohne eigene Spielstände auf Diskette.
- Übers Internet muss der Gastgeber TCP-Port 46464 weiterleiten. Die Suche in der Liste (UDP, gleiche Nummer) geht nur im eigenen Netz.
- Die Verbindung ist **nicht verschlüsselt** und hat kein Passwort. Nur mit Leuten spielen, denen du vertraust, und den Port danach wieder schließen.

Ohne Fenster: `--net-host ANZAHL`, `--net-join ADRESSE`, `--net-port PORT`. Getestet ist das bisher auf einem Rechner, auch mit künstlich verzögerter Leitung, aber noch nicht zwischen zwei Rechnern.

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
| `insert VON BIS BYTES DISKETTE [BILDER]` | Diskette von selbst einlegen; `@ADRESSE` statt der Nummer liest sie aus dem Speicher |
| `blankdisk`, `borrow VON BIS BYTES DISKETTE` | leere Diskette anhängen; Diskette nur so lange einlegen, wie das Spiel in diesem Bereich ist |
| `savedisk NAME` | Spielstanddiskette für Spiele, die über AmigaDOS speichern |
| `type TEXT` | Frage in der AmigaDOS-Konsole beantworten (je Zeile eine) |
| `os` | Spiel bootet ohne AmigaDOS, braucht aber Tasks, Interruptserver oder Systemgrafik |
| `nodisks` | niemand muss Disketten wechseln: Zeile im Menü entfällt |
| `variant REIHENFOLGE NAME` | Auswahl im Startmenü: Reihenfolge der Disketten, zum Beispiel `132` |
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

Ohne Skript geht es auch: Bewegungen beim Spielen [aufzeichnen und wieder abspielen](RECORDING.md).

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
hat keine Remaster-Optionen. Ohne `--learned` läuft alles im Interpreter; mit Messläufen (`./spiel --frames N --input lauf.txt --learn ORDNER/learn/1.txt`,
danach neu bauen mit `--learned ORDNER`) wird auch der 68020-Code übersetzt. Viele Läufe machen den Bau langsam und die Datei groß. Getestet mit Turrican 2 AGA 1.20 (alle fünf Welten).
