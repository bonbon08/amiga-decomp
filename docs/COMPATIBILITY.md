# Getestete Spiele

**Deutsch** | [English](COMPATIBILITY.en.md) · [Zurück zur README](../README.md)

Stand: 29. Dezember 2026. Geprüft wurde ohne Fenster mit Eingabeskripten und anhand der Bilder, nicht durchgespielt. „Geprüft“ heißt: Der übersetzte
Code wurde stichprobenweise Block für Block gegen den Interpreter gerechnet, ohne eine Abweichung. Das gilt für die Rechenergebnisse;
Blenden und Ladezeiten können sich gegenüber dem Interpreter um einige Bilder verschieben.

| Spiel | Vorlage | Ergebnis | Nach C übersetzt |
|---|---|---|---|
| Turrican II | ADF und Original (erweitertes ADF) | läuft, alle fünf Welten, mit Breitbild | ja, geprüft |
| Turrican 2 AGA 1.20 | 3 ADF | läuft, alle fünf Welten | nein, nur Interpreter |
| Lotus Esprit Turbo Challenge | Original (SCP) | läuft bis ins Rennen | ja, geprüft |
| Lotus Turbo Challenge 2 | ADF | läuft bis ins Rennen | ja, geprüft |
| Lotus 3 | 2 ADF | Menüs, Auto- und Streckenwahl; Rennen nicht geprüft. Diskette 2 im F12-Menü einlegen | ja, geprüft |
| Pinball Dreams | 2 ADF | läuft bis an den Tisch | ja, geprüft |
| Pinball Fantasies | 3 ADF | läuft bis an den Tisch, lädt so langsam wie das Original | nicht geprüft |
| Lemmings | Original (2 SCP) | Vorspann und Titel, danach schwarz: Kopierschutz | nein |
| Lemmings 2 | Original (3 SCP) | lädt sein Programm, stürzt dann ab | nein |
| Dune | 3 ADF | startet nicht: braucht AmigaDOS | nein |
| Dune II | 5 ADF | startet nicht: braucht AmigaDOS | nein |
| Formula 1 Grand Prix (Tynesoft) | ADF | startet nicht: braucht AmigaDOS | nein |
| Bubble Bobble | ADF | startet nicht: braucht AmigaDOS | nein |

## Was zu erwarten ist

- **Gute Aussichten:** Spiele mit eigenem Lader, die Kickstart nach dem Start nicht mehr brauchen.
- **Läuft nicht:** alles, was Dateien über AmigaDOS lädt oder Workbench braucht. `amidecomp info` zeigt, ob eine Diskette ein Dateisystem hat;
  das ist ein Hinweis, aber kein Beweis.
- **Läuft nicht:** Kopierschutz, der Bitlaufzeiten misst oder den Einzelschrittmodus der CPU benutzt (Copylock).
- Speichern auf Diskette wird nur quittiert. Kollisionsregister fehlen.
