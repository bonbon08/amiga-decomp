# amiga-decomp

Zerlegt Amiga-Disketten-Images (ADF): Dateien extrahieren, Grafik nach PNG
wandeln, 68000-Code disassemblieren und über Ghidra nach Pseudo-C übersetzen.

## Installation

```sh
python3 -m venv .venv
.venv/bin/pip install -e '.[dev]'
```

## Benutzung

```sh
amidecomp info disk.adf             # Überblick: Dateisystem, Bootblock
amidecomp ls disk.adf               # Dateien auflisten
amidecomp extract disk.adf -o out   # Bootblock und Dateien extrahieren
```

## Stand

- [x] 1. ADF lesen (OFS/FFS, Links, Prüfsummen, Bootblock, `.adz`)
- [ ] 2. Grafik: IFF/ILBM und rohe Bitplanes nach PNG
- [ ] 3. Hunk-Loader und Disassembler
- [ ] 4. Pseudo-C über Ghidra

Nicht unterstützt: Long-Filename-Disketten (DOS\6, DOS\7) und Extended ADF.

## Tests

```sh
.venv/bin/python -m pytest
```

Die Tests erzeugen eigene Mini-Disketten. Echte Disk-Images sind
urheberrechtlich geschützt und gehören nicht ins Repo.
