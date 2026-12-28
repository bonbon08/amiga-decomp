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

amidecomp gfx disk.adf -o bilder    # alle erkannten Bilder als PNG
amidecomp view datei -o view.html   # rohe Bitplanes im Browser durchsuchen
amidecomp copper datei              # Copperlisten (Paletten) suchen
amidecomp planes datei -W 320 -H 256 -d 5 --offset 0x1234 -o bild.png
```

`gfx` erkennt IFF-ILBM (auch HAM, EHB, 24 Bit), PBM, Workbench-Icons und das
LZHUF-gepackte PIK-Format von Space 1889, dazu ILBMs mitten in anderen Daten.
Rohe Bitplanes haben keinen Kopf: Position, Breite und Farbtiefe findet man mit
`view`, der Viewer zeigt dann den passenden `planes`-Befehl an.

## Stand

- [x] 1. ADF lesen (OFS/FFS, Links, Prüfsummen, Bootblock, `.adz`)
- [x] 2. Grafik: IFF/ILBM und rohe Bitplanes nach PNG
- [ ] 3. Hunk-Loader und Disassembler
- [ ] 4. Pseudo-C über Ghidra

Nicht unterstützt: Long-Filename-Disketten (DOS\6, DOS\7) und Extended ADF.

## Tests

```sh
.venv/bin/python -m pytest
```

Die Tests erzeugen eigene Mini-Disketten. Echte Disk-Images sind
urheberrechtlich geschützt und gehören nicht ins Repo.
