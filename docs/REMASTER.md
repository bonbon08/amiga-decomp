# Remaster-Optionen

**Deutsch** | [English](REMASTER.en.md) · [Zurück zur README](../README.md)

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

Breitbild braucht eine Profildatei mit den Adressen der Kachelkarte; bisher gibt es sie nur für Turrican II. Bei den anderen getesteten Spielen nennt das
Menü den Grund. Alle übrigen Zeilen eines Profils stehen unter [Spielprofile](GAMES.md#spielprofile).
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

Pakete enthalten Originalgrafik und dürfen nicht weitergegeben werden.
