"""Netzwerkspiel im Gleichschritt, zwei bis vier Prozesse auf diesem Rechner; Vorfuehrung und Wegwerfordner."""
import re
import shutil
import socket
import subprocess
import threading
import time
from pathlib import Path

import pytest

from amidecomp import port
from test_features import boot_disk

pytestmark = pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
END = re.compile(r"Netz: Platz (\d) von (\d), Bild (\d+), Verzoegerung (\d+), Abgleiche (\d+), Speicher (\w+)")


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("bau") / "spiel"
    port.build(p, [])
    return p


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("", 0))
        return s.getsockname()[1]


def play(exe, tmp_path, scripts, disks, frames=700, via=None):
    """scripts[0] ist der Gastgeber; via: Anschluss, ueber den die Mitspieler gehen"""
    p, procs = free_port(), []
    if via:
        via = via(p)
    for i, text in enumerate(scripts):
        f = tmp_path / f"{i}.txt"
        f.write_text(text)
        who = ["--net-host", str(len(scripts) - 1)] if not i else ["--net-join", f"127.0.0.1:{via or p}"]
        procs.append(subprocess.Popen([str(exe), str(disks[i % len(disks)]), "--frames", str(frames), "--input", str(f), "--net-port", str(p), *who],
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True))
        if not i:
            time.sleep(.3)
    try:
        out = [q.communicate(timeout=60) for q in procs]
    finally:
        for q in procs:
            q.kill()
    return [(END.search(o), e, q.returncode) for (o, e), q in zip(out, procs)]


def test_four_players_stay_equal(exe, tmp_path):
    keys = [f"{20 + 7 * i} joy1 {1 << i}\n{90 + i} joy1 16\n{200 + 11 * i} joy1 {16 * (i == 2)}\n{120 + i} mouse {5 + i} -3\n{130 + i} key {0x20 + i} 1\n{150 + i} key {0x20 + i} 0\n" for i in range(4)]
    got = play(exe, tmp_path, keys, [boot_disk(tmp_path / "a.adf")])
    assert all(m and rc == 0 for m, _, rc in got), got
    assert {m[1] for m, *_ in got} == set("0123")
    assert len({m[6] for m, *_ in got}) == 1 and all(m[5] == "0" for m, *_ in got)
    alone = play(exe, tmp_path, ["", ""], [tmp_path / "a.adf"])
    assert alone[0][0][6] != got[0][0][6]            # die Eingaben haben gewirkt


def slow_line(delay):
    """Weiterleitung, die jede Richtung um `delay` Sekunden verzoegert"""
    def start(to):
        srv = socket.create_server(("127.0.0.1", 0))

        def pump(a, b):
            queue = []
            a.settimeout(.002)
            try:
                while True:
                    try:
                        d = a.recv(65536)
                        if not d:
                            break
                        queue.append((time.monotonic() + delay, d))
                    except TimeoutError:
                        pass
                    while queue and queue[0][0] <= time.monotonic():
                        b.sendall(queue.pop(0)[1])
            except OSError:
                pass
            b.close()

        def serve():
            c, _ = srv.accept()
            s = socket.create_connection(("127.0.0.1", to))
            for x, y in ((c, s), (s, c)):
                threading.Thread(target=pump, args=(x, y), daemon=True).start()
        threading.Thread(target=serve, daemon=True).start()
        return srv.getsockname()[1]
    return start


def test_slow_line(exe, tmp_path):
    got = play(exe, tmp_path, ["30 joy1 8\n", "50 joy1 1\n"], [boot_disk(tmp_path / "a.adf")], 400, slow_line(.03))
    assert got[0][0][6] == got[1][0][6] and got[0][0][5] == "0"


def test_difference_is_repaired(exe, tmp_path):
    # der Mitspieler verfaelscht nur seinen Speicher; spaetestens nach 100 Bildern bekommt er den Stand des Gastgebers
    got = play(exe, tmp_path, ["", "150 poke 0x70000 85\n"], [boot_disk(tmp_path / "a.adf")], 600)
    assert [m[5] for m, *_ in got] == ["1", "1"]


def test_other_disk_is_refused(exe, tmp_path):
    p = free_port()
    a, b = boot_disk(tmp_path / "a.adf"), boot_disk(tmp_path / "b.adf", 1)
    host = subprocess.Popen([str(exe), str(a), "--frames", "50", "--net-port", str(p), "--net-host", "1"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        time.sleep(.3)
        with socket.create_connection(("127.0.0.1", p)) as s:          # Unsinn darf den Gastgeber nicht stoeren
            s.sendall(b"\xff" * 5000)
        r = subprocess.run([str(exe), str(b), "--frames", "50", "--net-port", str(p), "--net-join", "127.0.0.1"], capture_output=True, text=True, timeout=30)
        assert r.returncode and "andere Fassung" in r.stderr
        assert host.poll() is None
        r = subprocess.run([str(exe), str(a), "--frames", "50", "--net-port", str(p), "--net-join", "127.0.0.1"], capture_output=True, text=True, timeout=30)
        assert r.returncode == 0 and host.wait(20) == 0
    finally:
        host.kill()


def test_demo_is_built_in(tmp_path, monkeypatch):
    """bundle spielt bis "start" und legt den Speicherstand samt Skript ins Programm."""
    monkeypatch.setattr(port, "DEMOS", tmp_path)
    disk = boot_disk(tmp_path / "a.adf")
    script = tmp_path / f"{port.disk_id(disk)}.txt"
    script.write_text("40 start\n90 end\n10 joy1 8\n")
    assert port.demo_for(disk, None) == (script, 40)
    seen = []
    port._with_demo(tmp_path / "spiel", disk, None, {"@/a.adf": disk}, ["@/a.adf"], lambda text: (seen.append(text), port.build(tmp_path / "spiel", [], text)), lambda *_: None)
    assert len(seen) == 2 and "--demo-state" in seen[1] and "--demo-state" not in seen[0]
    r = subprocess.run([str(tmp_path / "spiel"), "--load-state", "@/demo/anfang.bin", "--frames", "1", "--save-state", str(tmp_path / "x")], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr


def test_shipped_demos_have_bounds():
    files = sorted((Path(port.__file__).parent / "demos").glob("*.txt"))
    assert len(files) >= 14
    for p in files:
        rows = [z.split() for z in p.read_text().splitlines() if z and z[0] != "#"]
        start, end = (next(int(z[0]) for z in rows if z[1] == w) for w in ("start", "end"))
        assert 0 < start < end and len(rows) < 4096, p.name
