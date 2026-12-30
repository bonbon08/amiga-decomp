# Taking disks apart

[Deutsch](ANALYSIS.md) | **English** · [Back to the README](../README.en.md)

```sh
amidecomp info disk.adf             # overview: file system, boot block
amidecomp ls disk.adf               # list files
amidecomp extract disk.adf -o out   # extract boot block and files

amidecomp gfx disk.adf -o images    # all recognised images as PNG
amidecomp view file -o view.html    # browse raw bitplanes in the browser
amidecomp copper file               # search for copper lists (palettes)
amidecomp planes file -W 320 -H 256 -d 5 --offset 0x1234 -o image.png

amidecomp disasm disk.adf -o asm    # all programs and the boot block
amidecomp disasm --raw code.bin --base 0x40000 --entry 0x40010

amidecomp decompile disk.adf -o c --only name   # pseudo-C via Ghidra
```

`gfx` recognises IFF ILBM (including HAM, EHB and 24-bit), PBM, Workbench icons, the
LZHUF-packed PIK format of Space 1889, and ILBMs embedded in other data.
Raw bitplanes have no header. Use `view` to find their position, width and colour
depth; the viewer then shows the matching `planes` command.

## Music and sounds

```sh
amidecomp sound disk.adf -o sounds  # modules, samples, effects
```

Recognises ProTracker modules (saved as `.mod` plus single samples), IFF 8SVX and TFMX (notes, samples), also inside
other data. For Turrican II the game's own player plays every song and effect of the five worlds and is recorded as WAV
(needs `unicorn`, SDL2 and gcc). For any other translated game, `--dump-sounds DIR` saves each sound while you play, and
`--wav FILE` (with `--frames`) records the full audio.

If `sound` or `gfx` finds nothing readable on a bootable disk because the game is packed, the game runs without a window and is recorded: sounds go to
`klaenge/`, the full audio to `mitschnitt.wav`, graphics to `grafiken/`, screenshots to `bildschirm/`. Known games play their demo, others run for one minute
without input. Only what occurs in that time is captured. Add further disks with `--disk`, switch this off with `--no-play`.

## Unpackers

```sh
amidecomp unpack disk.adf -o out    # PowerPacker (PP20) and Imploder (IMP!)
```

`gfx`, `disasm` and `decompile` unpack such files automatically. Self-extracting
programs (with the unpacker built into the program) are not supported.

Game-specific packers can be handled with `amidecomp.emu`, which runs the original
unpacking routine in a 68000 emulator (`pip install -e '.[emu]'`). Turrican II support
is built on this: `extract` reads the file table on that disk and unpacks levels and
music. `MAIN` is the main code:

```sh
amidecomp extract turrican2.adf -o t2
amidecomp disasm --raw t2/files/MAIN --base 0xc0 -o t2/asm
```

## Disassembler

It follows the control flow from the program start, the symbols, the library tables
(RomTag) and relocated pointers. Everything it does not reach stays as data. Hardware
registers and OS calls are added as comments:

- `exec/OpenLibrary(...)`: the library is known from the data flow
- `... ?`: the library is guessed from a structure field
- `LVO -306 (Library unbekannt)`: the library could not be determined

Self-extracting programs are detected but not unpacked. Overlays are not analysed.
The output is meant for reading and has not been checked for reassembly.
`lvo.json` is generated from the FD files of
[amitools](https://github.com/cnvogelg/amitools).

## Pseudo-C via Ghidra

Requires [Ghidra](https://github.com/NationalSecurityAgency/ghidra/releases)
(tested with 12.2) and JDK 25 or newer. Ghidra is looked up in `--ghidra`,
`GHIDRA_INSTALL_DIR`, `.tools/ghidra_*` and `/opt/ghidra`.

Segments, functions, names, hardware registers and OS calls come from the project's own
analysis, so the result contains `exec_AllocMem(size, 0)` and `COLOR00 = 0xf00`. The code
is meant for reading: it does not compile as is, and names and types are only partly known.
BCPL programs (many AmigaDOS 1.x commands) and handwritten assembly produce C that is hard to read.
