# Getestete Spiele

**Deutsch** | [English](COMPATIBILITY.en.md) · [Zurück zur README](../README.md)

Stand: 29. Dezember 2026. Geprüft wurde ohne Fenster mit Eingabeskripten und anhand der Bilder, nicht durchgespielt. „Geprüft“ heißt: Der übersetzte
Code wurde stichprobenweise Block für Block gegen den Interpreter gerechnet, ohne eine Abweichung. Das gilt für die Rechenergebnisse;
Blenden und Ladezeiten können sich gegenüber dem Interpreter um einige Bilder verschieben.

| Spiel | Vorlage | Ergebnis | Nach C übersetzt |
|---|---|---|---|
| Turrican II | ADF und Original (erweitertes ADF) | läuft, alle fünf Welten, mit Breitbild | ja, geprüft |
| Turrican 2 AGA 1.20 | 3 ADF | läuft, alle fünf Welten | ja, geprüft |
| Lotus Esprit Turbo Challenge | Original (SCP) | läuft bis ins Rennen | ja, geprüft |
| Lotus Turbo Challenge 2 | ADF | läuft bis ins Rennen | ja, geprüft |
| Lotus 3 | 2 ADF | läuft nach der Frage nach einem Wort im Handbuch bis ins Rennen; Diskette 2 kommt von selbst | ja, geprüft |
| Pinball Dreams | 2 ADF | läuft bis an den Tisch | ja, geprüft |
| Pinball Fantasies | 3 ADF | läuft bis an den Tisch, lädt so langsam wie das Original | ja, geprüft |
| Lemmings | Original (2 SCP) | läuft bis in den Level, Kopierschutz (Copylock) wird mit nachgebildet | ja, geprüft |
| Lemmings 2 | Original (3 SCP) | läuft bis in den Level; Speichern und Laden geprüft | ja, geprüft |
| Dune | 3 ADF | Vorspann, danach die Frage nach einer Seite im Handbuch; weiter nicht geprüft, auch das Speichern nicht | ja, geprüft |
| Dune II | 5 ADF | läuft bis aufs Schlachtfeld; Speichern und Laden geprüft | ja, geprüft |
| Formula 1 Grand Prix (Tynesoft) | ADF | läuft bis ins Rennen | ja, geprüft |
| Bubble Bobble | ADF | läuft, auch zu zweit. Vorspann geht von selbst weiter. F1 ist Pause | ja, geprüft |

## Wie viel übersetzt ist

Gemessen mit Zufallsspielern, deren Eingaben beim Lernen nie vorkamen, vier bis zehn Läufe je Spiel, bei Turrican in der ausgelieferten Einstellung mit Breitbild. Gezählt sind die Befehle, die noch der Interpreter ausführt:

| Spiel | Interpretierte Befehle je Lauf |
|---|---|
| Bubble Bobble, Dune, Formula 1, Lemmings, Lotus 1, Lotus 2, Pinball Fantasies | 0 |
| Dune II | höchstens 27 |
| Turrican II (ADF und Original) | höchstens 216 |
| Lotus 3 | höchstens 11 |
| Pinball Dreams | höchstens 509 |
| Lemmings 2 | meist 0, einmal 4.142 |
| Turrican 2 AGA | bis etwa 11.000 von rund 800 Millionen |

Das ist keine Garantie: Wer weiter kommt als die Messläufe, kann auf Code treffen, der noch nie im Speicher lag. Den führt der Interpreter aus, im Spiel
merkt man davon nichts. Weitere Messläufe übersetzen auch ihn. Gelernt werden sollte mit denselben Optionen und mit Bild (ohne `--no-picture`): Das Breitbildprofil ändert
Code des Spiels. Ausgenommen ist die gecrackte Turrican-II-Diskette nach „GAME OVER“: Ihr fehlt eine Datei, und das Spiel bleibt dort hängen. Das Original läuft weiter.

## Was zu erwarten ist

- **Gute Aussichten:** Spiele mit eigenem Lader, die Kickstart nach dem Start nicht mehr brauchen.
- **Kommt darauf an:** Spiele, die über AmigaDOS laden. Nachgebildet ist, was die Spiele oben brauchen. Fehlende Aufrufe stehen in der Konsole
  („nicht nachgebildet“).
- **Kopierschutz auf der Diskette** braucht ein Abbild des Originals (SCP), das `amidecomp flux` umwandelt. Geprüft ist nur der von Lemmings.
- **Läuft nicht:** Workbench-Programme und Spiele, die eine Festplatte brauchen.
- Speichern auf Diskette bleibt erhalten (siehe [Spiele nach C übersetzen](GAMES.md)). Kollisionsregister fehlen.
- Abfragen aus dem Handbuch bleiben bestehen; sie werden nicht umgangen.
