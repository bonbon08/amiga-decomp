# Mitmachen / Contributing

**Deutsch.** Fehlerberichte bitte mit Spiel, Fassung, Befehlszeile und Ausgabe von `amidecomp info`. **Keine Disketten, ROMs, Bildpakete,
Mitschnitte oder erzeugtes C hochladen**, das ist fremdes Material. Beiträge stehen unter GPL-3.0-or-later. Vor einem Pull Request:

```sh
.venv/bin/pip install -e '.[dev]'
.venv/bin/python -m pytest
```

Einige Tests brauchen eigene Disketten und werden sonst übersprungen: `TURRICAN_ADF` und `TURRICAN_ORIGINAL` nennen den Pfad.
Nach Änderungen an der Laufzeit ein Spiel mit `--verify 50` laufen lassen; erwartet werden 0 Abweichungen.

**English.** Please report bugs with the game, its version, the command line and the output of `amidecomp info`. **Do not upload disks, ROMs,
graphics packs, recordings or generated C**; that material belongs to others. Contributions are licensed under GPL-3.0-or-later. Run the commands
above before a pull request. Some tests need your own disks and are skipped otherwise (`TURRICAN_ADF`, `TURRICAN_ORIGINAL`). After changing the
runtime, run a game with `--verify 50` and expect 0 deviations ("Abweichungen").
