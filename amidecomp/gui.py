"""Grafische Oberflaeche (PySide6). Jede Arbeit laeuft als eigener amidecomp-Prozess, abbrechbar und mit Protokoll."""
from __future__ import annotations

import os
import re
import shlex
import signal
import sys
import time
from dataclasses import dataclass, field, replace
from pathlib import Path

try:
    from PySide6.QtCore import QLibraryInfo, QLocale, QProcess, QProcessEnvironment, QSettings, Qt, QTimer, QTranslator, QUrl
    from PySide6.QtGui import QDesktopServices, QFontDatabase, QPixmap, QTextCursor
    from PySide6.QtWidgets import (
        QAbstractItemView, QApplication, QCheckBox, QComboBox, QFileDialog, QFileSystemModel, QFormLayout, QGroupBox,
        QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMessageBox, QPlainTextEdit,
        QProgressBar, QPushButton, QScrollArea, QSpinBox, QSplitter, QStackedWidget, QTabWidget, QTreeView,
        QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget)
except ImportError as e:
    raise ImportError("Die Oberflaeche braucht PySide6: pip install -e '.[gui]'") from e

from . import decompile, port
from .adf import FS_NAMES, Adf, AdfError

DISK_FILTER = "Disketten (*.adf *.adz *.scp *.ADF *.ADZ *.SCP);;Alle Dateien (*)"
IMAGES = {".png", ".gif", ".jpg", ".jpeg", ".bmp"}
TEXTS = {".txt", ".asm", ".c", ".h", ".s", ".md", ".html", ".json"}
TEXT_LIMIT = 1_000_000


# -- Befehle (ohne Fenster pruefbar) -----------------------------------------
def amidecomp(*args) -> list[str]:
    # -P: der Arbeitsordner darf keine Module unterschieben; der Paketordner kommt ueber PYTHONPATH
    return [sys.executable, "-u", "-P", "-m", "amidecomp", *map(str, args)]


@dataclass
class Options:
    hd: int = 1
    aa: int = 0
    wide: bool = False
    sky: bool = False
    autofire: int = 0
    fps: int = 0                                                        # Leistungsanzeige: 1 kurz, 2 ausfuehrlich
    record: bool = False

    def args(self) -> list[str]:
        out = []
        if self.hd > 1:
            out += ["--hd", str(self.hd)]
        if self.aa:
            out += ["--aa", str(self.aa)]
        if self.wide:
            out.append("--wide")
        if self.sky:
            out.append("--smooth-sky")
        if self.autofire:
            out += ["--autofire", str(self.autofire)]
        if self.fps:
            out += ["--fps", str(self.fps)]
        if self.record:
            out.append("--rec")
        return out


@dataclass
class Game:
    """Disketten und Ordner eines Spiels; liefert die Befehlszeilen."""
    disks: list[Path] = field(default_factory=list)
    folder: Path = Path()
    profile: Path | None = None
    aga: bool = False

    @property
    def learned(self) -> Path:
        return self.folder / "aga" if self.aga else self.folder     # 68000- und 68020-Laeufe nicht mischen

    @property
    def exe(self) -> Path:
        return self.learned / port.exe_name(self.disks[0])

    @property
    def pack_dir(self) -> Path:
        return self.folder / "grafikpaket"

    @property
    def pack(self) -> Path:
        return self.pack_dir / "pack.bin"

    @property
    def runs(self) -> int:
        return len(list((self.learned / "learn").glob("*.txt")))

    @property
    def translated(self) -> str:
        """"" = nur Interpreter, "alt" = es gibt Gelerntes, das noch nicht uebersetzt ist, "ja" = auf dem neuesten Stand"""
        learned = [p.stat().st_mtime for p in (self.learned / "learn").glob("*.txt") if p.stat().st_size]
        if not learned or not self.exe.is_file():
            return ""
        return "ja" if self.exe.stat().st_mtime >= max(learned) else "alt"

    def build_aga(self, out: Path | None = None, target: str = "") -> list[str]:
        learned = ["--learned", self.learned] if self.runs else []
        return amidecomp("aga", *self.disks, "-o", out or self.exe, *learned, *(["--target", target] if target else []))

    def learn_playing(self) -> list[list[str]]:
        if not self.aga:
            return [amidecomp("port", *self.disks, "-o", self.folder, "--play")]
        learn = self.learned / "learn"
        learn.mkdir(parents=True, exist_ok=True)
        n = 0
        while (learn / f"{n:03}.txt").exists():
            n += 1
        first = [] if self.exe.is_file() else [self.build_aga()]
        return [*first, [str(self.exe), "--learn", str(learn / f"{n:03}.txt")], amidecomp("aga", *self.disks, "-o", self.exe, "--learned", self.learned)]

    def learn_alone(self, seconds: int) -> list[list[str]]:
        demo = port.demo_for(self.disks[0], self.profile)
        script = ["--input", demo[0]] if demo else []
        return [amidecomp("port", *self.disks, "-o", self.folder, "--frames", seconds * 50, *script)]

    def translate(self, seconds: int) -> list[list[str]]:
        """Ohne neuen Lauf uebersetzen. Uebersetzt wird nur, was einmal gelaufen ist: Ohne jeden Lauf geht ein kurzer ohne Fenster voraus"""
        if self.aga:
            return [self.build_aga()]
        return [amidecomp("port", *self.disks, "-o", self.folder, "--translate")] if self.runs else self.learn_alone(seconds)

    def play(self, options: Options, pack: bool = False, dump: Path | None = None) -> list[str]:
        if self.aga:                                                # Disketten und Profil stecken im Programm
            return [str(self.exe)]
        return [str(self.exe), *map(str, self.disks), *(["--profile", str(self.profile)] if self.profile else []),
                *(["--pack", str(self.pack)] if pack else []), *options.args(), *(["--dump-gfx", str(dump)] if dump else [])]

    def bundle(self, out: Path, options: Options, pack: bool = False, target: str = "") -> list[str]:
        if self.aga:
            return self.build_aga(out, target)
        if target:                                                  # Vergroessern ist fuer die kleinen Geraete zu teuer
            options = replace(options, hd=1, aa=0)
        return amidecomp("bundle", *self.disks, "--learned", self.folder, "-o", out, *(["--pack", self.pack] if pack else []), *(["--target", target] if target else []),
                         f"--options={shlex.join(options.args())}")


def profile_lines(profile: Path | None) -> dict[str, str]:
    """Erste Angabe je Zeilenart eines Profils (name, info, nowide, map_ptr ...)."""
    out: dict[str, str] = {}
    for line in profile.read_text(encoding="utf-8").splitlines() if profile else []:
        key, _, rest = line.partition(" ")
        if key and not key.startswith("#"):
            out.setdefault(key, rest.strip())
    return out


def folder_name(name: str) -> str:
    return re.sub(r"[^\w.()+-]+", "_", name).strip("._") or "spiel"


def describe(adf: Adf) -> str:
    boot = "bootfähig" if adf.boot.bootable else "nicht bootfähig"
    if not adf.has_filesystem:
        return f"{len(adf.data) // 1024} KB, {boot}, kein Dateisystem (vermutlich eigener Lader)"
    files = [e for e in adf.walk() if e.kind == "file"]
    return (f"„{adf.volume_name}“, {FS_NAMES.get(adf.fstype, 'unbekanntes Dateisystem')}, {boot}, "
            f"{len(files)} Dateien, zusammen {-(-sum(e.size for e in files) // 1024)} KB")


# -- Fenster -----------------------------------------------------------------
def button(text: str, slot, tip: str = "") -> QPushButton:
    b = QPushButton(text)
    b.clicked.connect(lambda: slot())
    b.setToolTip(tip)
    return b


def row(*widgets, stretch: bool = True) -> QHBoxLayout:
    lay = QHBoxLayout()
    for w in widgets:
        lay.addWidget(w)
    if stretch:
        lay.addStretch(1)
    return lay


def hint(text: str = "") -> QLabel:
    lab = QLabel(text)
    lab.setWordWrap(True)
    lab.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
    return lab


def group(title: str, *parts) -> QGroupBox:
    box = QGroupBox(title)
    lay = QVBoxLayout(box)
    for p in parts:
        lay.addWidget(p) if isinstance(p, QWidget) else lay.addLayout(p)
    return box


class Preview(QStackedWidget):
    """Zeigt eine Ergebnisdatei: Bild, Text oder Klang."""

    def __init__(self):
        super().__init__()
        self.path: Path | None = None
        self.player = None
        self.empty = hint("Links eine Datei auswählen.")
        self.empty.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.image = QLabel(alignment=Qt.AlignmentFlag.AlignCenter)
        area = QScrollArea()
        area.setWidgetResizable(True)
        area.setWidget(self.image)
        self.text = QPlainTextEdit(readOnly=True, lineWrapMode=QPlainTextEdit.LineWrapMode.NoWrap)
        self.text.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        for w in (self.empty, area, self.text):
            self.addWidget(w)

    def message(self, text: str) -> None:
        self.empty.setText(text)
        self.setCurrentIndex(0)

    def show_file(self, path: Path) -> None:
        self.path = path
        if self.player:
            self.player.stop()
        kind = path.suffix.lower()
        if not path.is_file():
            self.message("Links eine Datei auswählen.")
        elif kind in IMAGES:
            pix = QPixmap(str(path))
            if pix.isNull():
                self.message(f"{path.name} ist nicht lesbar.")
                return
            zoom = max(1, min(4, 640 // max(1, pix.width()), 512 // max(1, pix.height())))
            self.image.setPixmap(pix.scaled(pix.size() * zoom))
            self.setCurrentIndex(1)
        elif kind in TEXTS:
            with path.open("rb") as f:
                data = f.read(TEXT_LIMIT + 1)
            more = "\n\n[gekürzt, „Extern öffnen“ zeigt alles]" if len(data) > TEXT_LIMIT else ""
            self.text.setPlainText(data[:TEXT_LIMIT].decode("utf-8", "replace") + more)
            self.setCurrentIndex(2)
        elif kind == ".wav" and self.play(path):
            self.message(f"{path.name} wird abgespielt.")
        else:
            self.message(f"{path.name}\n{path.stat().st_size} Bytes, keine Vorschau")

    def play(self, path: Path) -> bool:
        if not self.player:
            try:
                from PySide6.QtMultimedia import QAudioOutput, QMediaPlayer
            except ImportError:
                return False
            self.player = QMediaPlayer(self)
            self.output = QAudioOutput(self)
            self.player.setAudioOutput(self.output)
        self.player.setSource(QUrl.fromLocalFile(str(path)))
        self.player.play()
        return True


class Window(QMainWindow):
    def __init__(self, settings: QSettings | None = None):
        super().__init__()
        self.settings = settings or QSettings("amidecomp", "gui")
        self.queue: list[list[str]] = []
        self.done = None
        self.process: QProcess | None = None
        self.cancelled = False
        self.started = 0.0
        self.auto_folder = True
        self.game = Game()
        self.info: dict[str, str] = {}
        self.setWindowTitle("amidecomp")
        self.setAcceptDrops(True)

        self.tabs = QTabWidget()
        for page, title in ((self._game_page(), "Spiel übersetzen"), (self._pack_page(), "Grafikpaket"), (self._analysis_page(), "Diskette zerlegen")):
            area = QScrollArea(widgetResizable=True)
            area.setFrameShape(QScrollArea.Shape.NoFrame)
            area.setWidget(page)
            self.tabs.addTab(area, title)
        upper = QSplitter(Qt.Orientation.Horizontal)
        upper.addWidget(self._disk_panel())
        upper.addWidget(self.tabs)
        upper.setStretchFactor(1, 1)
        upper.setSizes([300, 760])
        split = QSplitter(Qt.Orientation.Vertical)
        split.addWidget(upper)
        split.addWidget(self._log_panel())
        split.setStretchFactor(0, 1)
        split.setSizes([590, 170])
        self.setCentralWidget(split)
        self.resize(1080, 800)
        if geometry := self.settings.value("geometry"):
            self.restoreGeometry(geometry)
        self.timer = QTimer(self, interval=1000)
        self.timer.timeout.connect(self._tick)
        self.disks_changed()

    # Aufbau
    def _disk_panel(self) -> QWidget:
        self.disk_list = QListWidget()
        self.disk_list.setDragDropMode(QAbstractItemView.DragDropMode.InternalMove)
        self.disk_list.setAccessibleName("Disketten")
        self.disk_list.model().rowsMoved.connect(lambda *_: self.disks_changed())
        self.disk_list.currentRowChanged.connect(lambda _: self.show_disk())
        self.add_button = button("Hinzufügen …", self.choose_disks)
        self.remove_button = button("Entfernen", self.remove_disk)
        self.up_button = button("Nach oben", lambda: self.move_disk(-1))
        self.down_button = button("Nach unten", lambda: self.move_disk(1))
        self.disk_info = hint()
        box = group("Disketten", hint("Alle Disketten eines Spiels, in der richtigen Reihenfolge. Dateien lassen sich auch ins Fenster ziehen."),
                    self.disk_list, row(self.add_button, self.remove_button), row(self.up_button, self.down_button), self.disk_info)
        self.disk_buttons = (self.add_button, self.remove_button, self.up_button, self.down_button)
        return box

    def _game_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.game_info = hint()
        self.folder_edit = QLineEdit()
        self.folder_edit.setAccessibleName("Spielordner")
        self.folder_edit.textEdited.connect(self._folder_edited)
        self.folder_button = button("Wählen …", self.choose_folder)
        self.folder_open = button("Öffnen", lambda: self.open_path(self.game.folder))
        self.aga_check = QCheckBox("Spiel für AGA-Amigas (68020, bis vier Disketten)")
        self.aga_check.toggled.connect(self.refresh)
        lay.addWidget(group("Spiel", self.game_info, row(QLabel("Ordner:"), self.folder_edit, self.folder_button, self.folder_open, stretch=False), self.aga_check))

        self.learn_state = hint()
        self.learn_button = button("Spielen und lernen", self.learn_playing, "Öffnet das Spiel im Fenster. Danach wird der gelaufene Code übersetzt.")
        self.alone_button = button("Ohne Fenster lernen", self.learn_alone, "Lässt das Spiel von selbst laufen, bei bekannten Spielen mit deren Eingabeskript.")
        self.translate_button = button("Übersetzen", self.translate, "Übersetzt sofort alles, was schon gelernt wurde. Gibt es noch keinen Lauf, wird vorher kurz ohne Fenster gelernt.")
        self.seconds = QSpinBox(minimum=10, maximum=3600, value=60, suffix=" s Spielzeit")
        self.seconds.setAccessibleName("Dauer ohne Fenster")
        lay.addWidget(group("1. Lernen und übersetzen", hint("Spiele möglichst viel vom Spiel und schließe dann sein Fenster. Danach wird von selbst übersetzt; jeder weitere Lauf ergänzt das Gelernte. "
                            "„Übersetzen“ holt das nach, etwa nach einem abgebrochenen Lauf."),
                            row(self.learn_button, self.alone_button, self.seconds), row(self.translate_button), self.learn_state))

        self.hd = QComboBox()
        for n in range(1, 7):
            self.hd.addItem("Original" if n == 1 else f"{n}-fach", n)
        self.aa = QComboBox()
        for n in (0, 2, 4, 8, 16):
            self.aa.addItem(f"{n}-fach" if n else "aus", n)
        self.autofire = QSpinBox(maximum=25, suffix=" Schüsse/s", specialValueText="aus")
        self.wide = QCheckBox("Breitbild")
        self.sky = QCheckBox("Stufenlose Farbverläufe")
        self.use_pack = QCheckBox("Grafikpaket verwenden")
        self.fps = QComboBox()
        for i, text in enumerate(("aus", "Bilder je Sekunde", "ausführlich")):
            self.fps.addItem(text, i)
        self.record = QCheckBox("Bewegungen aufzeichnen")
        self.record.setToolTip("Ansehen im Startmenü des Spiels unter „Aufzeichnungen“. Gespeichert werden nur die Eingaben, eine Stunde braucht meist unter einem Megabyte.")
        form = QFormLayout()
        form.addRow("Auflösung:", self.hd)
        form.addRow("Kantenglättung:", self.aa)
        form.addRow("Dauerfeuer:", self.autofire)
        form.addRow("Leistungsanzeige:", self.fps)
        form.addRow(row(self.wide, self.sky, self.use_pack))
        form.addRow(self.record)
        self.play_button = button("Spiel starten", self.play)
        self.play_note = hint("Wurden im Spiel mit F12 eigene Bildeinstellungen gespeichert, gehen sie diesen vor.")
        lay.addWidget(group("2. Einstellen und spielen", form, row(self.play_button), self.play_note))

        self.bundle_button = button("Programmdatei bauen …", self.bundle)
        self.target = QComboBox()
        for text, name in (("diesen PC", ""), ("Raspberry Pi (32 Bit)", "pi"), ("RG350M", "rg350"), ("Nintendo Switch (Homebrew)", "switch")):
            self.target.addItem(text, name)
        self.target.setToolTip("Voraussetzungen und Bedienung: docs/DEVICES.md. Vergrößerung und Kantenglättung bleiben auf den Geräten aus.")
        lay.addWidget(group("3. Alles in eine Datei packen", hint("Diskette, Profil, Einstellungen und SDL in einem Programm. Beim ersten Mal wird SDL geladen und gebaut. "
                            "Die Datei enthält das Spiel und darf nicht weitergegeben werden."), row(QLabel("Für:"), self.target, self.bundle_button)))
        lay.addStretch(1)
        return page

    def _pack_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.pack_state = hint()
        self.dump_button = button("Spielen und mitschneiden", self.dump_graphics)
        self.auto_button = button("4x-Fassung erzeugen", self.pack_auto, "Schreibt zu jeder Grafik eine vergrößerte Fassung nach hd/")
        self.pack_open = button("Bilderordner öffnen", lambda: self.open_path(self.game.pack_dir / "hd"))
        self.pack_button = button("Paket bauen", self.pack_build)
        lay.addWidget(self.pack_state)
        lay.addWidget(group("1. Grafiken mitschneiden", hint("Startet das übersetzte Spiel und sammelt die Grafiken, die es zeichnet. Danach das Spielfenster schließen."), row(self.dump_button)))
        lay.addWidget(group("2. Vergrößern und bearbeiten", hint("Die Bilder in hd/ lassen sich mit jedem Malprogramm bearbeiten. Name und Größe müssen gleich bleiben."), row(self.auto_button, self.pack_open)))
        lay.addWidget(group("3. Paket bauen", hint("Danach auf der Seite „Spiel übersetzen“ einschalten."), row(self.pack_button)))
        lay.addStretch(1)
        return page

    def _analysis_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.analysis_info = hint()
        lay.addWidget(self.analysis_info)
        self.analysis_buttons = {}
        jobs = (("extract", "Dateien", "Bootblock und Dateien herausholen"), ("gfx", "Bilder", "Erkannte Bilder als PNG"),
                ("sound", "Klänge", "Module, Samples und Effekte"), ("unpack", "Entpacken", "PowerPacker- und Imploder-Dateien"),
                ("disasm", "Assembler", "Programme und Bootblock disassemblieren"), ("decompile", "Pseudo-C", "Über Ghidra, kann lange dauern"))
        for cmd, title, tip in jobs:
            self.analysis_buttons[cmd] = button(title, lambda cmd=cmd: self.analyse(cmd), tip)
        lay.addLayout(row(*self.analysis_buttons.values()))
        try:
            decompile.find_ghidra()
            self.ghidra = True
        except decompile.GhidraError:
            self.ghidra = False
            self.analysis_buttons["decompile"].setToolTip("Ghidra wurde nicht gefunden (GHIDRA_INSTALL_DIR setzen)")

        self.content = QTreeWidget()
        self.content.setHeaderLabels(["Auf der Diskette", "Größe", "Datum"])
        self.content.setColumnWidth(0, 260)
        self.files = QFileSystemModel(self)
        self.results = QTreeView()
        self.results.setModel(self.files)
        for col in (2, 3):
            self.results.hideColumn(col)
        self.results.setColumnWidth(0, 200)
        self.results.selectionModel().currentChanged.connect(lambda new, _: self.preview.show_file(Path(self.files.filePath(new))))
        self.preview = Preview()
        self.view_button = button("Als Bitplanes ansehen", self.view_planes, "Durchsucht die gewählte Datei im Browser nach rohen Grafiken")
        self.extern_button = button("Extern öffnen", lambda: self.preview.path and self.open_path(self.preview.path))
        self.result_open = button("Ordner öffnen", lambda: self.open_path(self.analysis_dir()))
        lower = QSplitter(Qt.Orientation.Horizontal)
        lower.addWidget(self.results)
        lower.addWidget(self.preview)
        lower.setSizes([300, 420])
        box = group("Ergebnisse", lower, row(self.view_button, self.extern_button, self.result_open))
        split = QSplitter(Qt.Orientation.Vertical)
        split.addWidget(self.content)
        split.addWidget(box)
        split.setSizes([170, 330])
        lay.addWidget(split, 1)
        return page

    def _log_panel(self) -> QWidget:
        self.log = QPlainTextEdit(readOnly=True, maximumBlockCount=20000)
        self.log.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.log.setAccessibleName("Protokoll")
        self.status = QLabel("Bereit")
        self.progress = QProgressBar(maximum=0, textVisible=False, maximumWidth=160)
        self.progress.hide()
        self.cancel_button = button("Abbrechen", self.cancel)
        box = QWidget()
        lay = QVBoxLayout(box)
        lay.addLayout(row(self.progress, self.status))
        lay.itemAt(0).layout().addWidget(self.cancel_button)
        lay.addWidget(self.log)
        return box

    # Disketten
    def disks(self) -> list[Path]:
        return [Path(self.disk_list.item(i).data(Qt.ItemDataRole.UserRole)) for i in range(self.disk_list.count())]

    def choose_disks(self) -> None:
        names, _ = QFileDialog.getOpenFileNames(self, "Disketten wählen", self.settings.value("last_dir", str(Path.home())), DISK_FILTER)
        if names:
            self.settings.setValue("last_dir", str(Path(names[0]).parent))
            self.add_disks([Path(n) for n in names])

    def add_disks(self, paths: list[Path]) -> None:
        if self.process:
            return
        have, scps = set(self.disks()), []
        for p in (p.resolve() for p in paths):
            if p.suffix.lower() == ".scp":
                scps.append(p)
            elif p.is_file() and p not in have:
                item = QListWidgetItem(p.name)
                item.setData(Qt.ItemDataRole.UserRole, str(p))
                item.setToolTip(str(p))
                self.disk_list.addItem(item)
                have.add(p)
        if self.disk_list.currentRow() < 0:
            self.disk_list.setCurrentRow(0)
        self.disks_changed()
        if scps:
            self.convert_scp(scps)

    def convert_scp(self, scps: list[Path]) -> None:
        """Rohabtastungen werden zuerst zu ADF; schon umgewandelte werden wiederverwendet."""
        out = self.root() / "umgewandelt"
        target = {p: out / f"{p.stem}.adf" for p in scps}
        if len(set(target.values())) < len(scps):
            QMessageBox.warning(self, "Gleiche Namen", "Mehrere Abtastungen heißen gleich. Bitte vorher umbenennen.")
            return
        old = [p for p in scps if target[p].exists()]
        redo = bool(old) and QMessageBox.question(self, "Schon umgewandelt", "Diese Abtastungen wurden schon umgewandelt:\n" + "\n".join(p.name for p in old)
                                                  + "\n\nNeu umwandeln und die vorhandenen ADF-Dateien ersetzen?") == QMessageBox.StandardButton.Yes
        todo = scps if redo else [p for p in scps if p not in old]
        finish = lambda: self.add_disks(list(target.values()))
        if todo:
            self.run([amidecomp("flux", *todo, "-o", out, *(["--force"] if redo else []))], "Wandle Abtastung um", finish)
        else:
            finish()

    def remove_disk(self) -> None:
        if (i := self.disk_list.currentRow()) >= 0:
            self.disk_list.takeItem(i)
            self.disks_changed()

    def move_disk(self, step: int) -> None:
        i = self.disk_list.currentRow()
        if i >= 0 and 0 <= i + step < self.disk_list.count():
            self.disk_list.insertItem(i + step, self.disk_list.takeItem(i))
            self.disk_list.setCurrentRow(i + step)
            self.disks_changed()

    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasUrls() and not self.process:
            e.acceptProposedAction()

    def dropEvent(self, e) -> None:
        paths = [Path(u.toLocalFile()) for u in e.mimeData().urls() if u.isLocalFile()]
        self.add_disks([p for p in paths if p.suffix.lower() in (".adf", ".adz", ".scp")])
        e.acceptProposedAction()

    def disks_changed(self) -> None:
        disks = self.disks()
        first = self.game.disks[:1]
        self.game.disks = disks
        if disks[:1] != first:
            try:
                self.game.profile = port.profile_for(disks[0]) if disks else None
            except OSError:
                self.game.profile = None
            self.info = profile_lines(self.game.profile)
            self.aga_check.setChecked(bool(self.game.profile and self.game.profile.stem.endswith("_aga")))
            if self.auto_folder and disks:
                self.folder_edit.setText(str(self.root() / folder_name(self.game.profile.stem if self.game.profile else disks[0].stem)))
        self.show_disk()

    def show_disk(self) -> None:
        self.content.clear()
        p = self.current_disk()
        text = ""
        if p:
            try:
                adf = Adf.open(p)
                text = describe(adf)
                if adf.has_filesystem:
                    self._fill_content(adf)
                text += "".join(f"\nWarnung: {w}" for w in adf.warnings[:5])
            except (AdfError, OSError, EOFError, ValueError) as e:
                text = f"Nicht zerlegbar: {e}"
        self.disk_info.setText(text)
        self.analysis_info.setText(f"<b>{p.name}</b>" if p else "Links eine Diskette hinzufügen und auswählen.")
        self.refresh()

    def _fill_content(self, adf: Adf) -> None:
        nodes = {"": self.content.invisibleRootItem()}
        for e in adf.walk():
            parent, _, name = e.path.rpartition("/")
            size = "" if e.kind == "dir" else str(e.size)
            nodes[e.path] = QTreeWidgetItem(nodes.get(parent, nodes[""]), [name, size, f"{e.mtime:%d.%m.%Y %H:%M}" if e.mtime else ""])

    def current_disk(self) -> Path | None:
        item = self.disk_list.currentItem()
        return Path(item.data(Qt.ItemDataRole.UserRole)) if item else None

    # Ordner
    def root(self) -> Path:
        return Path(self.settings.value("root", str(Path.home() / "amidecomp")))

    def _folder_edited(self, text: str) -> None:
        self.auto_folder = not text.strip()
        self.refresh()

    def choose_folder(self) -> None:
        if name := QFileDialog.getExistingDirectory(self, "Ordner für dieses Spiel", str(self.root() if self.root().is_dir() else Path.home())):
            self.auto_folder = False
            self.folder_edit.setText(name)
            self.refresh()

    def analysis_dir(self) -> Path:
        p = self.current_disk()
        base = self.game.folder if self.game.folder.name == "zerlegt" else self.game.folder / "zerlegt"     # schon der Ergebnisordner gewaehlt
        return base / folder_name(p.stem) if p else self.game.folder

    def open_path(self, path: Path) -> None:
        if not path.exists() or not QDesktopServices.openUrl(QUrl.fromLocalFile(str(path))):
            self.status.setText(f"{path} lässt sich nicht öffnen")

    # Zustand der Bedienelemente
    def refresh(self) -> None:
        g, idle = self.game, self.process is None
        text = self.folder_edit.text().strip()
        g.folder = Path(text).expanduser().absolute() if text else Path()
        g.aga = self.aga_check.isChecked()
        ready = bool(g.disks and text) and all(p.suffix.lower() != ".adz" for p in g.disks) and len(g.disks) <= (4 if g.aga else 12)
        built = ready and g.exe.is_file()
        classic = not g.aga

        if not g.disks:
            info = "Noch keine Diskette ausgewählt."
        elif any(p.suffix.lower() == ".adz" for p in g.disks):
            info = "Gepackte Disketten (.adz) bitte zuerst zu .adf entpacken. Zerlegen lassen sie sich auch so."
        elif not ready:
            info = "Zu viele Disketten (AGA: vier, sonst zwölf) oder kein Ordner angegeben."
        elif g.profile:
            info = f"Erkannt: <b>{self.info.get('name', g.profile.stem)}</b><br>{self.info.get('info', '')}"
        else:
            info = "Kein Profil für diese Diskette. Ob das Spiel läuft, zeigt ein Versuch."
        self.game_info.setText(info)

        for w in (*self.disk_buttons, self.disk_list, self.folder_edit, self.folder_button, self.aga_check):
            w.setEnabled(idle)
        n = g.runs if ready else 0
        self.learn_state.setText(f"Bisherige Läufe: {n}. " + {"ja": "<b>Übersetzt</b>, alles Gelernte ist enthalten.", "alt": "<b>Neues gelernt, aber noch nicht übersetzt.</b>",
                                                                   "": "<b>Noch nicht übersetzt.</b>"}[g.translated if built else ""])
        self.translate_button.setEnabled(idle and ready)
        self.learn_button.setEnabled(idle and ready)
        self.alone_button.setEnabled(idle and ready and classic)
        self.seconds.setEnabled(idle and ready and classic)

        can_wide = classic and "map_ptr" in self.info
        self.wide.setEnabled(can_wide)
        self.wide.setToolTip("" if can_wide else self.info.get("nowide", "Braucht ein Profil mit Kachelkarte"))
        for w in (self.hd, self.aa, self.autofire, self.sky):
            w.setEnabled(classic)
        has_pack = ready and classic and g.pack.is_file()
        self.use_pack.setEnabled(has_pack)
        self.play_button.setEnabled(idle and built)
        self.bundle_button.setEnabled(idle and ready and (g.aga or n > 0))

        orig = ready and any((g.pack_dir / "orig").glob("*.png"))
        hd = ready and any((g.pack_dir / "hd").glob("*.png"))
        self.pack_state.setText("AGA-Spiele unterstützen keine Grafikpakete." if g.aga else "Zuerst das Spiel übersetzen." if not built
                                else f"Paket vorhanden: {g.pack}" if has_pack else "Noch kein Paket gebaut.")
        self.dump_button.setEnabled(idle and built and classic)
        self.auto_button.setEnabled(idle and orig)
        self.pack_open.setEnabled(hd)
        self.pack_button.setEnabled(idle and hd)

        disk = self.current_disk() is not None and bool(text)
        for cmd, b in self.analysis_buttons.items():
            b.setEnabled(idle and disk and (cmd != "decompile" or self.ghidra))
        self.folder_open.setEnabled(bool(text) and g.folder.is_dir())
        folder = self.analysis_dir()
        found = disk and folder.is_dir()
        self.results.setVisible(found)
        self.result_open.setEnabled(found)
        self.view_button.setEnabled(idle and found)
        self.extern_button.setEnabled(found)
        if found and self.files.rootPath() != str(folder):
            self.results.setRootIndex(self.files.setRootPath(str(folder)))
            self.preview.message("Links eine Datei auswählen.")
        elif not found:
            self.preview.path = None
            self.preview.message("Noch nichts herausgeholt. Oben auswählen, was gesucht wird.")
        self.cancel_button.setEnabled(not idle)
        self.progress.setVisible(not idle)

    def options(self) -> Options:
        return Options(self.hd.currentData(), self.aa.currentData(), self.wide.isEnabled() and self.wide.isChecked(), self.sky.isChecked(), self.autofire.value(),
                       self.fps.currentData(), self.record.isChecked())

    def with_pack(self) -> bool:
        return self.use_pack.isEnabled() and self.use_pack.isChecked()

    # Aktionen
    def learn_playing(self) -> None:
        self.run(self.game.learn_playing(), "Lerne und übersetze (Spielfenster schließen, wenn du fertig bist)")

    def learn_alone(self) -> None:
        self.run(self.game.learn_alone(self.seconds.value()), "Lerne und übersetze")

    def translate(self) -> None:
        self.run(self.game.translate(self.seconds.value()), "Übersetze" if self.game.runs or self.game.aga else "Lerne und übersetze")

    def play(self) -> None:
        self.run([self.game.play(self.options(), self.with_pack())], "Spiel läuft")

    def bundle(self) -> None:
        name = folder_name(self.info.get("name") or self.game.disks[0].stem) + "_komplett"
        path, _ = QFileDialog.getSaveFileName(self, "Programmdatei speichern", str(self.game.folder / name))
        if not path:
            return
        out = Path(path)
        if out.resolve() in {self.game.exe.resolve(), *(d.resolve() for d in self.game.disks)}:
            QMessageBox.warning(self, "Anderer Name nötig", "Diese Datei wird zum Bauen gebraucht. Bitte einen anderen Namen wählen.")
            return
        self.run([self.game.bundle(out, self.options(), self.with_pack(), self.target.currentData())], "Baue Programmdatei")

    def dump_graphics(self) -> None:
        d = self.game.pack_dir
        d.mkdir(parents=True, exist_ok=True)
        dump = d / "mitschnitt.bin"
        dump.unlink(missing_ok=True)
        self.run([self.game.play(self.options(), dump=dump), amidecomp("pack", d, "--dump", dump)], "Schneide Grafiken mit (danach Spielfenster schließen)")

    def pack_auto(self) -> None:
        d = self.game.pack_dir
        if any((d / "hd").glob("*.png")) and QMessageBox.question(
                self, "Bilder ersetzen?", "In hd/ liegen schon Bilder. Neu erzeugen überschreibt sie, auch von Hand bearbeitete. Fortfahren?") != QMessageBox.StandardButton.Yes:
            return
        self.run([amidecomp("pack", d, "--auto")], "Vergrößere Grafiken")

    def pack_build(self) -> None:
        self.run([amidecomp("pack", self.game.pack_dir)], "Baue Grafikpaket")

    def analyse(self, cmd: str) -> None:
        sub = {"extract": "dateien", "gfx": "bilder", "sound": "klang", "unpack": "entpackt", "disasm": "asm", "decompile": "c"}[cmd]
        disk, out = self.current_disk(), self.analysis_dir() / sub
        more = [x for d in self.disks()[1:] for x in ("--disk", d)] if cmd in ("gfx", "sound") and disk == self.disks()[0] else []
        out.mkdir(parents=True, exist_ok=True)

        def done() -> None:
            n = sum(p.is_file() for p in out.rglob("*"))
            self.status.setText(f"{self.analysis_buttons[cmd].text()} fertig: " + (f"{n} Dateien in {out}" if n else "nichts gefunden"))
            self._write(f"-> {n} Dateien in {out}\n" if n else "-> Nichts gefunden. Das ist kein Fehler: Die Diskette enthaelt nichts in einem bekannten Format.\n")
            self.results.setCurrentIndex(self.files.index(str(out)))
            self.results.expand(self.files.index(str(out)))
        self.run([amidecomp(cmd, disk, "-o", out, *more)], f"{self.analysis_buttons[cmd].text()}: {disk.name}", done)

    def view_planes(self) -> None:
        src = self.preview.path
        if not src or not src.is_file():
            self.status.setText("Zuerst eine Datei in den Ergebnissen auswählen")
            return
        out = self.analysis_dir() / "bitplanes.html"
        self.run([amidecomp("view", src, "-o", out)], "Erzeuge Ansicht", lambda: self.open_path(out))

    # Prozesse
    def run(self, commands: list[list[str]], title: str, done=None) -> None:
        if self.process:
            return
        self.queue, self.done, self.cancelled = list(commands), done, False
        self.title, self.started = title, time.monotonic()
        self.timer.start()
        self._next()

    def _next(self) -> None:
        cmd = self.queue.pop(0)
        self._write(f"$ {shlex.join(['amidecomp', *cmd[5:]] if cmd[:5] == amidecomp() else cmd)}\n")
        p = self.process = QProcess(self)
        env = QProcessEnvironment.systemEnvironment()
        package = str(Path(__file__).resolve().parent.parent)
        env.insert("PYTHONPATH", os.pathsep.join(filter(None, [package, env.value("PYTHONPATH")])))
        env.insert("PYTHONIOENCODING", "utf-8")
        p.setProcessEnvironment(env)
        p.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        params = QProcess.UnixProcessParameters()
        params.flags = QProcess.UnixProcessFlag.CreateNewSession         # eigene Gruppe: Abbrechen trifft auch Spiel und Compiler
        p.setUnixProcessParameters(params)
        p.readyReadStandardOutput.connect(lambda: self._write(bytes(p.readAllStandardOutput()).decode("utf-8", "replace")))
        p.finished.connect(lambda code, status: self._finished(code if status == QProcess.ExitStatus.NormalExit else -1))
        p.errorOccurred.connect(lambda err: err == QProcess.ProcessError.FailedToStart and self._failed_start())
        p.start(cmd[0], cmd[1:])
        self._tick()
        self.refresh()

    def _failed_start(self) -> None:
        self._write(f"{self.process.errorString()}\n")
        self._finished(-1)

    def _finished(self, code: int) -> None:
        self._write(bytes(self.process.readAllStandardOutput()).decode("utf-8", "replace"))
        self.process.deleteLater()
        self.process = None
        if code == 0 and not self.cancelled and self.queue:
            self._next()
            return
        self.queue.clear()
        self.timer.stop()
        result = "abgebrochen" if self.cancelled else "fertig" if code == 0 else "fehlgeschlagen, siehe Protokoll"
        self.status.setText(f"{self.title}: {result}")
        self.refresh()
        done, self.done = self.done, None
        if code == 0 and not self.cancelled and done:
            done()

    def cancel(self) -> None:
        if self.process and self.process.processId():
            self.cancelled = True
            self._kill(signal.SIGTERM)
            QTimer.singleShot(3000, self.process, lambda: self._kill(signal.SIGKILL))

    def _kill(self, sig: int) -> None:
        if self.process and (pid := self.process.processId()):
            try:
                os.killpg(pid, sig)
            except (ProcessLookupError, PermissionError):
                self.process.kill()

    def _tick(self) -> None:
        s = int(time.monotonic() - self.started)
        self.status.setText(f"{self.title} … {s // 60}:{s % 60:02}")

    def _write(self, text: str) -> None:
        if text:
            self.log.moveCursor(QTextCursor.MoveOperation.End)
            self.log.insertPlainText(text)
            self.log.moveCursor(QTextCursor.MoveOperation.End)

    def closeEvent(self, e) -> None:
        if self.process:
            if QMessageBox.question(self, "Beenden?", "Es läuft noch etwas. Abbrechen und beenden?") != QMessageBox.StandardButton.Yes:
                e.ignore()
                return
            if self.process:                                        # kann waehrend der Frage fertig geworden sein
                self.cancelled = True
                self.queue.clear()
                process = self.process
                self._kill(signal.SIGTERM)
                if not process.waitForFinished(3000):
                    self._kill(signal.SIGKILL)
                    process.waitForFinished(1000)
        self.settings.setValue("geometry", self.saveGeometry())
        e.accept()


def main(disks: list[str] | None = None) -> int:
    app = QApplication.instance() or QApplication(sys.argv[:1])
    app.setApplicationName("amidecomp")
    app.setDesktopFileName("amidecomp")
    german = QTranslator(app)                       # Knoepfe und Spalten von Qt wie der Rest auf Deutsch
    if german.load(QLocale("de"), "qtbase", "_", QLibraryInfo.path(QLibraryInfo.LibraryPath.TranslationsPath)):
        app.installTranslator(german)
    w = Window()
    w.show()
    if disks:
        w.add_disks([Path(d) for d in disks])
    return app.exec()
