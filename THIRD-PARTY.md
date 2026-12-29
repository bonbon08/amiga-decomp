# Third-party material

amidecomp itself is licensed under GPL-3.0-or-later (see [LICENSE](LICENSE)).

## Included in this repository

| What | Origin | Licence |
|---|---|---|
| `amidecomp/lvo.json` (names of Amiga OS functions) | generated from the FD files in [amitools](https://github.com/cnvogelg/amitools), Christian Vogelgsang and contributors | GPL-2.0-or-later |
| `amidecomp/unpack.py` (PowerPacker, Imploder) | written in Python from the format as documented in the source of [ancient](https://github.com/temisu/ancient), Teemu Suutari | BSD-2-Clause, [text](LICENSES/ancient-BSD-2-Clause.txt) |
| `amidecomp/runtime/font.h` (menu font) | rendered from DejaVu Sans Mono by `tools/make_font.py` | Bitstream Vera / Arev, [text](LICENSES/DejaVu.txt) |

## Used, but not included

| What | Purpose | Licence |
|---|---|---|
| [capstone](https://github.com/capstone-engine/capstone) | disassembling | BSD-3-Clause |
| [Pillow](https://github.com/python-pillow/Pillow) | images | MIT-CMU |
| [SDL 2](https://github.com/libsdl-org/SDL) | window, sound and input of built programs; `bundle` and `aga` download and link it statically | Zlib |
| [Unicorn](https://github.com/unicorn-engine/unicorn) | optional: tests and Turrican II sound export | GPL-2.0 |
| [PySide6 / Qt](https://doc.qt.io/qtforpython-6/) | optional: graphical interface | LGPL-3.0 |
| [Ghidra](https://github.com/NationalSecurityAgency/ghidra) | optional: pseudo-C | Apache-2.0 |

## Not included and not covered

No games, disk images, Kickstart ROMs or data taken from them. A program built from a disk contains the work of that game's
authors. The licence of this project does not give you any right to it: keep such programs to yourself.
Amiga, Turrican, Lotus, Pinball Dreams, Lemmings and other names belong to their owners. This project is not affiliated with them.
