# Mods und Spielstände mitnehmen

[English](MODS.en.md)

## Spielstände exportieren und importieren

Startmenü → „Export und Import“. „Exportieren“ schreibt eine ZIP-Datei in den Ordner für Downloads. Sie enthält die Speicherplätze, den Stand von „Weitermachen“ und alles,
was das Spiel selbst auf Diskette gespeichert hat. Auf dem anderen Rechner die Datei in den Downloads-Ordner legen und „Importieren“ wählen oder sie ins Startmenü ziehen.

- Vor jedem Import wird das Vorhandene gesichert: `~/.local/share/amidecomp/KENNUNG/sicherung-DATUM.zip`. Diese Datei lässt sich genauso wieder importieren.
- Gleich nummerierte Speicherplätze werden ersetzt, andere bleiben. Der Stand auf Diskette (Bestenlisten, eigene Speicherfunktion des Spiels) wird als Ganzes ersetzt.
- Angenommen werden nur Stände derselben Diskettenfassung. Speicherplätze enthalten den Arbeitsspeicher des Spiels: nicht veröffentlichen.
- Ohne Fenster: `./Spiel --export-saves stand.zip`, `./Spiel --import-saves stand.zip`.

## Mods benutzen

Ordner oder ZIP ins Startmenü ziehen, oder `./Spiel --install-mod mein_mod.zip`. Unter „Mods“ schaltet Enter jeden Mod an oder aus; beim Verlassen der Seite lädt das Spiel neu.
Mods liegen in `~/.local/share/amidecomp/KENNUNG/mods/`. Bei Widersprüchen gilt der alphabetisch letzte Ordner. `--no-mods` startet ohne, `--mod ORDNER` probiert einen Mod aus.

Programmdatei und Disketten bleiben unverändert. Spielstände gelten mit und ohne Mod; Änderungen an Disketten wirken oft erst in einem neu begonnenen Spiel,
weil ein Speicherstand das schon Geladene enthält. Im Netzwerkspiel müssen alle dieselben Speicher- und Diskettenänderungen eingeschaltet haben.
Mods enthalten keine Programme für den Rechner, nur Daten für das nachgebildete Spiel.

## Mods machen

```
mein_mod/
  mod.txt             Pflicht
  diskette1.patch     Änderungen an Diskette 1 (2, 3, …)
  klaenge/*.wav       Ersatzklänge
  pack.bin            Grafikpaket (nicht bei AGA-Spielen)
```

`amidecomp mod mein_mod --disk Original.adf --name "Mein Mod"` legt den Ordner an, `amidecomp mod mein_mod --zip` packt ihn.

**mod.txt** – eine Angabe je Zeile, Zahlen hexadezimal, `#` leitet eine Bemerkung ein:

| Zeile | Wirkung |
|---|---|
| `name Unendlich Leben` | Name im Menü |
| `info Leben bleiben bei 9` | erscheint beim Einschalten |
| `disk 8832f24ffdd027f1` | Kennung der ersten Diskette, mehrere Zeilen für mehrere Fassungen; ohne sie gilt der Mod überall |
| `poke 7f2a1 09` | schreibt diese Bytes jedes Bild |
| `poke 7f2a1 09 wenn 400 4ef9` | nur solange an der zweiten Adresse diese Bytes stehen |
| `patch 5a3c 5339 4e71` | ersetzt ALT durch NEU, sobald ALT dort steht; gut für Programmcode |

Höchstens 64 Bytes je Zeile. Adressen findet man, indem man mit `--dump DATEI` den Speicher zu zwei Zeitpunkten sichert und vergleicht.

**Disketten** – eine Kopie des Abbilds mit beliebigem Werkzeug ändern (gleiche Größe), dann
`amidecomp mod mein_mod --disk Original.adf --changed Geaendert.adf`. Die Datei enthält nur die geänderten Bytes, nicht das Spiel. Weitere Disketten: beide Optionen
wiederholen, in derselben Reihenfolge.

**Klänge** – `./Spiel --dump-sounds klaenge` schreibt beim Spielen jeden Klang als WAV, benannt nach seinem Inhalt. Eigene WAV-Datei (8 oder 16 Bit, mono oder stereo, beliebige Rate)
unter demselben Namen nach `klaenge/` legen, die übrigen löschen. Der Ersatz läuft genau so lange wie das Original und folgt dessen Tonhöhe. Musik, die ihre Klänge laufend neu berechnet, lässt sich so nicht ersetzen.

**Grafik** – siehe [Remaster-Optionen](REMASTER.md); das fertige `pack.bin` in den Mod legen. Es ersetzt ein eingebautes Paket.

Nur eigene Inhalte weitergeben, keine Dateien aus dem Spiel.
