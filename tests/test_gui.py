import os
import shlex
import time
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
pytest.importorskip("PySide6.QtWidgets")

from PySide6.QtCore import QSettings
from PySide6.QtWidgets import QApplication, QFileDialog, QMessageBox

from amidecomp import cli, gui
from mkadf import Builder
from test_features import boot_disk


@pytest.fixture
def disk(tmp_path):
    b = Builder(True, "Probe")
    d = b.mkdir(880, "ordner", 1)
    b.file(d, "text", b"Hallo Amiga", 2)
    p = tmp_path / "eine disk.adf"
    p.write_bytes(b.d)
    return p


@pytest.fixture
def window(tmp_path):
    app = QApplication.instance() or QApplication([])
    s = QSettings(str(tmp_path / "gui.ini"), QSettings.Format.IniFormat)
    s.setValue("root", str(tmp_path / "root"))
    w = gui.Window(s)
    yield w
    if w.process:
        w.cancel()
        wait(w)
    w.deleteLater()
    app.processEvents()


def wait(w, seconds=30):
    end = time.monotonic() + seconds
    while w.process and time.monotonic() < end:
        QApplication.processEvents()
        time.sleep(0.01)
    assert w.process is None


def parse(cmd):
    assert cmd[:5] == gui.amidecomp()
    return cli.build_parser().parse_args(cmd[5:])


def test_commands_fit_the_parser(tmp_path):
    g = gui.Game([tmp_path / "a b.adf", tmp_path / "c.adf"], tmp_path / "spiel")
    opts = gui.Options(4, 8, True, True, 10)
    a = parse(g.learn_playing()[0])
    assert a.play and a.adf == [str(d) for d in g.disks] and a.out == str(g.folder)
    a = parse(g.bundle(tmp_path / "x", opts, pack=True))
    assert shlex.split(a.options) == opts.args() and a.pack == str(g.pack)
    assert parse(g.bundle(tmp_path / "x", gui.Options())).options == ""
    a = parse(g.bundle(tmp_path / "x", opts, target="rg350"))
    assert a.target == "rg350" and "--hd" not in a.options and "--aa" not in a.options and "--wide" in a.options
    assert g.play(opts)[0].endswith("/a_b") and "--wide" in g.play(opts)


def test_aga_commands(tmp_path):
    g = gui.Game([tmp_path / "a.adf"], tmp_path / "spiel", aga=True)
    build, learn, again = g.learn_playing()
    assert parse(build).learned is None
    assert parse(g.bundle(tmp_path / "x", gui.Options(), target="pi")).target == "pi"
    assert learn[0] == str(g.exe) and learn[2].endswith("aga/learn/000.txt")
    assert parse(again).learned == str(g.learned)
    Path(learn[2]).write_text("")
    g.exe.write_text("")
    assert g.learn_playing()[0][2].endswith("001.txt")


def test_disk_and_extract(window, disk):
    assert not window.learn_button.isEnabled()
    window.add_disks([disk, disk])
    assert window.disks() == [disk] and "Probe" in window.disk_info.text()
    assert window.content.topLevelItem(0).child(0).text(0) == "text"
    assert window.learn_button.isEnabled() and not window.play_button.isEnabled() and not window.wide.isEnabled()
    window.analyse("extract")
    assert not window.learn_button.isEnabled()
    wait(window)
    out = window.analysis_dir() / "dateien" / "files" / "ordner" / "text"
    assert out.read_bytes() == b"Hallo Amiga"
    assert "fertig" in window.status.text() and window.learn_button.isEnabled()


def test_translate_button(window, tmp_path):
    window.add_disks([boot_disk(tmp_path / "mein spiel (1990).adf")])
    window.seconds.setMinimum(1)
    window.seconds.setValue(1)
    assert "Noch nicht übersetzt" in window.learn_state.text() and window.translate_button.isEnabled() and not window.play_button.isEnabled()
    window.translate()                                               # ohne Lauf: lernt vorher kurz
    assert not window.translate_button.isEnabled()
    wait(window, 120)
    assert "<b>Übersetzt</b>" in window.learn_state.text() and window.play_button.isEnabled(), window.log.toPlainText()
    learn = window.game.folder / "learn" / "000.txt"
    later = window.game.exe.stat().st_mtime + 0.5                    # Lauf, nach dem abgebrochen wurde
    os.utime(learn, (later, later))
    window.refresh()
    assert "noch nicht übersetzt" in window.learn_state.text() and window.play_button.isEnabled()
    time.sleep(0.6)
    window.translate()
    wait(window, 120)
    assert "<b>Übersetzt</b>" in window.learn_state.text() and window.game.runs == 1, window.log.toPlainText()
    window.aga_check.setChecked(True)
    assert "aga" in window.game.translate(1)[0]


def test_bad_disk_and_failure(window, tmp_path):
    bad = tmp_path / "kaputt.adf"
    bad.write_bytes(b"x" * 100)
    window.add_disks([bad])
    assert "Nicht zerlegbar" in window.disk_info.text()
    window.analyse("extract")
    wait(window)
    assert "fehlgeschlagen" in window.status.text() and "Fehler:" in window.log.toPlainText()
    window.run([["/gibt/es/nicht"], ["/bin/false"]], "Test")
    wait(window)
    assert "fehlgeschlagen" in window.status.text() and window.queue == []


def test_cancel_ends_children(window, tmp_path):
    pidfile = tmp_path / "pid"
    window.run([["/bin/sh", "-c", f"sleep 60 & echo $! > {shlex.quote(str(pidfile))}; wait"], ["/bin/true"]], "Test")
    end = time.monotonic() + 10
    while not (pidfile.exists() and pidfile.read_text().strip()) and time.monotonic() < end:
        QApplication.processEvents()
    window.cancel()
    wait(window)
    assert "abgebrochen" in window.status.text()
    pid = pidfile.read_text().strip()
    end = time.monotonic() + 5
    alive = lambda: Path(f"/proc/{pid}/stat").exists() and Path(f"/proc/{pid}/stat").read_text().split()[2] != "Z"
    while alive() and time.monotonic() < end:
        time.sleep(0.02)
    assert not alive()


def test_order_and_folder(window, disk, tmp_path):
    second = tmp_path / "zwei.adf"
    second.write_bytes(disk.read_bytes())
    window.add_disks([disk, second])
    assert window.game.folder.name == "eine_disk"
    window.disk_list.setCurrentRow(1)
    window.move_disk(-1)
    assert window.disks() == [second, disk] and window.game.folder.name == "zwei"
    window.folder_edit.setText(str(tmp_path / "eigener"))
    window._folder_edited(window.folder_edit.text())
    window.move_disk(1)
    assert window.game.folder == tmp_path / "eigener"


def test_never_overwrites_needed_files(window, disk, monkeypatch):
    window.add_disks([disk])
    ran = []
    monkeypatch.setattr(window, "run", lambda *a, **k: ran.append(a))
    monkeypatch.setattr(QMessageBox, "warning", lambda *a: None)
    monkeypatch.setattr(QFileDialog, "getSaveFileName", lambda *a: (str(disk), ""))
    window.bundle()
    hd = window.game.pack_dir / "hd"
    hd.mkdir(parents=True)
    (hd / "1.png").write_bytes(b"")
    monkeypatch.setattr(QMessageBox, "question", lambda *a: QMessageBox.StandardButton.No)
    window.pack_auto()
    assert ran == []


def test_analysis_names_folder_and_never_nests(window, disk, tmp_path):
    window.add_disks([disk])
    window.folder_edit.setText(str(tmp_path / "spiel" / "zerlegt"))         # den Ergebnisordner selbst gewaehlt
    window._folder_edited(window.folder_edit.text())
    assert window.analysis_dir() == tmp_path / "spiel" / "zerlegt" / "eine_disk"
    window.analyse("sound")                                                 # nicht startfaehig: es wird nichts mitgeschnitten
    wait(window)
    assert "nichts gefunden" in window.status.text() and "kein Fehler" in window.log.toPlainText()
    assert (window.analysis_dir() / "klang").is_dir() and window.result_open.isEnabled()
    window.analyse("extract")
    wait(window)
    assert str(window.analysis_dir() / "dateien") in window.status.text()


def test_counter_and_recording_are_optional():
    assert gui.Options(fps=2, record=True).args() == ["--fps", "2", "--rec"]
    assert not {"--fps", "--rec"} & set(gui.Options().args())
