# Graphical interface

[Deutsch](GUI.md) | **English** · [Back to the README](../README.en.md)

```sh
.venv/bin/pip install -e '.[gui]'      # once, fetches PySide6
amidecomp gui [disk1.adf ...]
```

![The amidecomp window](img/gui.png)

The interface is in German. The disks of a game are listed on the left in their order (use the button or drop them on the window). Raw flux dumps
(`.scp`) are converted to ADF and stored in `~/amidecomp/umgewandelt/`.

| Page | Contents |
|---|---|
| Spiel übersetzen (translate a game) | play and learn, choose picture options, start, put everything into one program file; AGA too |
| Grafikpaket (graphics pack) | record graphics, enlarge them, build the pack |
| Diskette zerlegen (take a disk apart) | browse the contents; get files, pictures, sounds, assembly and pseudo-C, with preview |

- Each game gets a folder below `~/amidecomp/`; change it in the field "Ordner". Choose an existing output folder of `amidecomp port` to continue learning in it.
- Results of "Diskette zerlegen" are in `FOLDER/zerlegt/DISK/`; the path is shown below after each run, and "Ordner öffnen" opens it. For packed games, pictures and sounds are recorded from the running game.
- "Übersetzen" (translate) translates everything learned so far without a new run, for example after a cancelled one. Without any run it first learns briefly without a window. After learning, translation happens by itself.
- The log at the bottom shows the commands being run. "Abbrechen" (cancel) also ends the game and the compiler.
- **While learning, close the game window instead of pressing "Abbrechen"**, otherwise the run is lost.
- "Ohne Fenster lernen" (learn without a window) uses the input script of known games.
- Command line only: `planes`, `copper`, `disasm --raw`, your own input scripts and your own profiles.
