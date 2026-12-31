# Grafische Oberfläche

**Deutsch** | [English](GUI.en.md) · [Zurück zur README](../README.md)

```sh
.venv/bin/pip install -e '.[gui]'      # einmalig, holt PySide6
amidecomp gui [disk1.adf ...]
```

![Fenster von amidecomp](img/gui.png)

Links stehen die Disketten eines Spiels in ihrer Reihenfolge (Knopf oder ins Fenster ziehen). Rohabtastungen (`.scp`) werden dabei in ADF umgewandelt und
unter `~/amidecomp/umgewandelt/` abgelegt.

| Seite | Inhalt |
|---|---|
| Spiel übersetzen | spielen und lernen, Bildoptionen wählen, starten, alles in eine Programmdatei packen; auch für AGA |
| Grafikpaket | Grafiken mitschneiden, vergrößern, Paket bauen |
| Diskette zerlegen | Inhalt ansehen; Dateien, Bilder, Klänge, Assembler und Pseudo-C herausholen, mit Vorschau |

- Jedes Spiel bekommt einen Ordner unter `~/amidecomp/`, änderbar im Feld „Ordner“. Wer dort den bisherigen Ausgabeordner von `amidecomp port` wählt, lernt darin weiter.
- Ergebnisse von „Diskette zerlegen“ liegen in `ORDNER/zerlegt/DISKETTE/`; der Pfad steht nach jedem Lauf unten, „Ordner öffnen“ führt hin. Bei gepackten Spielen werden Bilder und Klänge aus dem laufenden Spiel mitgeschnitten.
- „Übersetzen“ übersetzt ohne neuen Lauf alles bisher Gelernte, etwa nach einem Abbruch. Ohne jeden Lauf lernt es vorher kurz ohne Fenster. Nach dem Lernen geschieht das Übersetzen von selbst.
- Unten steht das Protokoll mit den ausgeführten Befehlen. „Abbrechen“ beendet auch Spiel und Compiler.
- **Beim Lernen das Spielfenster schließen, nicht „Abbrechen“ drücken**, sonst geht der Lauf verloren.
- „Ohne Fenster lernen“ benutzt bei bekannten Spielen deren Eingabeskript.
- Nur auf der Kommandozeile: `planes`, `copper`, `disasm --raw`, eigene Eingabeskripte und eigene Profile.
