# amidecomp

**Deutsch** | [English](README.en.md)

Zerlegt Amiga-Disketten und übersetzt Spiele mit eigenem Lader in native Linux-Programme:

- **Übersetzen:** 68000-Code wird zu C und läuft mit einer eigenen Amiga-Laufzeit, ohne Kickstart-ROM. Stichproben lassen sich gegen den Interpreter prüfen.
- **Auffrischen:** höhere Auflösung, Kantenglättung, eigene Grafikpakete und mit passendem Profil Breitbild.
- **Spielen:** Startmenü mit laufender Vorführung, Speicherstände, bis zu acht Controller, Mehrspieler im Netzwerk.
- **Zerlegen:** Dateien, Grafik (PNG), Musik und Klänge (WAV, MOD), Assembler und Pseudo-C über Ghidra.
- **Originale:** liest auch Rohabtastungen (`.scp`).

> Dieses Projekt enthält **keine Spiele, Disketten oder ROMs**. Du brauchst eigene Disketten. Es ist ein inoffizielles Fanprojekt ohne Verbindung zu
> den Rechteinhabern.

![Fenster von amidecomp](docs/img/gui.png)

## Installation

Linux mit Python ab 3.11. Zum Übersetzen von Spielen zusätzlich `gcc` und SDL 2, für Programme aus einer einzigen Datei auch `cmake`.

```sh
python3 -m venv .venv
.venv/bin/pip install -e .
```

## In drei Schritten zum eigenen Programm

```sh
amidecomp port spiel.adf -o out/port --play              # spielen; dabei wird gelernt, danach übersetzt
out/port/spiel spiel.adf --hd 4 --smooth                 # übersetztes Spiel starten, F12 = Einstellungen
amidecomp bundle spiel.adf --learned out/port -o spiel   # alles in eine Datei packen
```

Lieber mit Fenster? `amidecomp gui` führt durch dieselben Schritte und zerlegt auch Disketten, siehe [Grafische Oberfläche](docs/GUI.md).

Was beim Spielen nicht erreicht wurde, führt der Interpreter aus. Weitere Läufe mit demselben Ordner ergänzen das Gelernte.
**Nicht jedes Spiel läuft:** AmigaDOS ist nur so weit nachgebaut, wie die getesteten Spiele es brauchen; Workbench-Programme laufen nicht. Siehe [Getestete Spiele](docs/COMPATIBILITY.md).

## Dokumentation

| Seite | Inhalt |
|---|---|
| [Grafische Oberfläche](docs/GUI.md) | alles mit der Maus: übersetzen, Grafikpakete, zerlegen |
| [Leistungsanzeige und Aufzeichnungen](docs/RECORDING.md) | Bilder je Sekunde, Spiele ohne Video aufzeichnen und abspielen |
| [Spiele nach C übersetzen](docs/GAMES.md) | Übersetzer, Bedienung, Netzwerkspiel, mehrere Disketten, Originale, Einzeldatei, AGA |
| [Pi, RG350M, Switch](docs/DEVICES.md) | Spiele für Raspberry Pi (32 Bit), RG350M und Nintendo Switch bauen |
| [Mods und Spielstände](docs/MODS.md) | Mods benutzen und machen, Spielstände exportieren und importieren |
| [Remaster-Optionen](docs/REMASTER.md) | Auflösung, Glättung, Grafikpakete, Breitbildprofile |
| [Disketten zerlegen](docs/ANALYSIS.md) | Dateien, Grafik, Klang, Entpacker, Assembler, Pseudo-C |
| [Getestete Spiele](docs/COMPATIBILITY.md) | was läuft und was nicht |
| [Mitmachen](CONTRIBUTING.md) | Fehlerberichte, Tests |

Meldungen des Programms und das Einstellungsmenü sind deutsch.

## Lizenz und Rechtliches

Copyright © 2026 bonbon08. Der Programmcode steht unter der [GNU GPL, Version 3 oder neuer](LICENSE). Er wird **ohne jede Gewährleistung und Haftung**
bereitgestellt, soweit das Gesetz es zulässt. Fremde Bestandteile und ihre Lizenzen stehen in [THIRD-PARTY.md](THIRD-PARTY.md).

Die Lizenz gilt nicht für Spiele. Ein gebautes Programm enthält Code und Daten des Spiels und **darf nicht weitergegeben werden**; dasselbe gilt für
erzeugtes C, Grafikpakete und Klänge. Ob du deine Diskette umwandeln darfst, richtet sich nach dem Recht deines Landes.
