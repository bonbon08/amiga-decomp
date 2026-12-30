# Mods and moving saves

[Deutsch](MODS.md)

## Export and import saves

Start menu → "Export und Import". "Exportieren" writes a ZIP file to your downloads folder. It holds the save slots, the "Weitermachen" (continue) state and everything the game
itself saved to disk. On the other computer put the file in the downloads folder and choose "Importieren", or drag it onto the start menu.

- Existing saves are backed up before every import: `~/.local/share/amidecomp/ID/sicherung-DATE.zip`. You can import that file in the same way.
- Slots with the same number are replaced, others stay. What the game saved to disk (high scores, its own save function) is replaced as a whole.
- Only saves of the same disk version are accepted. Slots contain the memory of the game: do not publish them.
- Without a window: `./Game --export-saves saves.zip`, `./Game --import-saves saves.zip`.

## Using mods

Drag a folder or ZIP onto the start menu, or run `./Game --install-mod my_mod.zip`. On the "Mods" page Enter switches a mod on or off; the game reloads when you leave the page.
Mods live in `~/.local/share/amidecomp/ID/mods/`. If they conflict, the alphabetically last folder wins. `--no-mods` starts without them, `--mod FOLDER` tries one out.

The program file and disks do not change. Saves work with and without a mod; disk changes often only show in a newly started game, because a save already contains what was
loaded. In network games everyone needs the same memory and disk changes. Mods contain no programs for your computer, only data for the recreated game.

## Making mods

```
my_mod/
  mod.txt             required
  diskette1.patch     changes to disk 1 (2, 3, …)
  klaenge/*.wav       replacement sounds
  pack.bin            graphics pack (not for AGA games)
```

`amidecomp mod my_mod --disk Original.adf --name "My mod"` creates the folder, `amidecomp mod my_mod --zip` packs it.

**mod.txt** – one entry per line, numbers in hexadecimal, `#` starts a comment:

| Line | Effect |
|---|---|
| `name Endless lives` | name in the menu |
| `info Lives stay at 9` | shown when switched on |
| `disk 8832f24ffdd027f1` | ID of the first disk, several lines for several versions; without it the mod fits everywhere |
| `poke 7f2a1 09` | writes these bytes every frame |
| `poke 7f2a1 09 wenn 400 4ef9` | only while the second address holds these bytes (`wenn` = if) |
| `patch 5a3c 5339 4e71` | replaces OLD with NEW as soon as OLD is there; good for program code |

At most 64 bytes per line. To find addresses, save the memory at two moments with `--dump FILE` and compare.

**Disks** – change a copy of the image with any tool (same size), then run `amidecomp mod my_mod --disk Original.adf --changed Changed.adf`. The file holds only the changed
bytes, not the game. For more disks repeat both options in the same order.

**Sounds** – `./Game --dump-sounds klaenge` writes every sound as WAV while you play, named after its content. Put your own WAV (8 or 16 bit, mono or stereo, any rate) into
`klaenge/` under the same name and delete the rest. The replacement lasts exactly as long as the original and follows its pitch. Music that keeps recalculating its sounds cannot be replaced this way.

**Graphics** – see [Remaster options](REMASTER.en.md); put the finished `pack.bin` into the mod. It replaces a built-in pack.

Only share your own content, no files from the game.
