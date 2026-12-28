"""Uebergibt analysierte Programme an Ghidra (headless) und erhaelt Pseudo-C."""
from __future__ import annotations

import base64
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

from .disasm import Analysis, looks_packed, s16
from .hardware import CUSTOM, CUSTOM_BASE, lvo_name, register_name

OS_BASE = 0xF0000000


class GhidraError(Exception):
    pass


def find_ghidra(explicit: str | None = None) -> Path:
    """Ghidra-Ordner: Option, GHIDRA_INSTALL_DIR, .tools/ im Projekt, PATH."""
    here = Path(__file__).resolve().parent.parent / ".tools"
    candidates = [explicit, os.environ.get("GHIDRA_INSTALL_DIR"), *sorted(here.glob("ghidra_*"), reverse=True),
                  "/opt/ghidra"]
    if explicit:
        candidates = [explicit]
    for c in candidates:
        if c and (Path(c) / "support" / "analyzeHeadless").is_file():
            return Path(c)
    exe = shutil.which("analyzeHeadless")
    if exe and not explicit:
        return Path(exe).resolve().parent.parent
    raise GhidraError("Ghidra nicht gefunden. Mit --ghidra oder GHIDRA_INSTALL_DIR angeben.")


def describe(a: Analysis, name: str, out: Path, dump: Path | None = None) -> dict:
    p = a.prog
    os_funcs: dict[tuple[str, int], dict] = {}
    calls = []
    for addr, call in a.calls.items():
        lib, off = call
        hit = lvo_name(lib, off)
        if hit is None:
            continue
        f = os_funcs.get(call)
        if f is None:
            prefix = re.sub(r"\W", "_", lib.split(".")[0])
            f = os_funcs[call] = {"addr": OS_BASE + 4 * len(os_funcs),
                                  "name": f"{prefix}_{hit[0]}", "args": hit[1]}
        calls.append([addr, f["addr"]])
    regs = {CUSTOM_BASE + o: n for o, n in CUSTOM.items()}
    for base in (0xBFE001, 0xBFD000):
        for i in range(16):
            n = register_name(base + i * 256)
            if n:
                regs[base + i * 256] = n
    code = set(a.functions)
    for t, (base, n) in a.tables.items():
        code |= {base + s16(p.u16(t + 2 * k)) for k in range(n)}
    header = [f"/* {name}", " *", " * Pseudo-C aus Ghidra, zum Lesen gedacht und nicht direkt kompilierbar.",
              " * Namen mit Unterstrich wie exec_OpenLibrary() sind AmigaOS-Aufrufe,",
              " * COLOR00, DMACON usw. sind Hardware-Register."]
    if looks_packed(p):
        header.append(" * WARNUNG: vermutlich gepackt, zu sehen ist nur der Entpacker.")
    header += [f" * WARNUNG: {w.replace('*/', '')}" for w in p.warnings] + [" */"]
    m = {
        "name": Path(name).name, "out": str(out.resolve()), "header": "\n".join(header).replace("\0", "") + "\n",
        "segments": [{"index": i, "kind": s.kind, "base": s.base, "size": len(s.data),
                      "data": base64.b64encode(bytes(s.data)).decode()} for i, s in enumerate(p.segments)],
        "labels": {str(k): v for k, v in a.labels.items()},
        "registers": {str(k): v for k, v in regs.items()},
        "functions": sorted(f for f in a.functions if f in a.insns),
        "code": sorted(c for c in code if c in a.insns),
        "pointers": sorted(r for r in p.relocs if r not in a.insns),
        "os": list(os_funcs.values()), "calls": calls,
    }
    if a.a4 is not None:
        m["a4"] = a.a4
    if dump:
        m["dump"] = str(dump.resolve())
    return m


def decompile(items: list[tuple[str, Analysis, Path]], ghidra: Path, verbose: bool = False,
              dump: bool = False) -> list[str]:
    """Schreibt fuer jedes (Name, Analyse, Ziel) eine C-Datei, liefert Statuszeilen."""
    with tempfile.TemporaryDirectory(prefix="amidecomp-") as t:
        tmp = Path(t)
        listing = []
        for n, (name, a, out) in enumerate(items):
            f = tmp / f"{n}.json"
            f.write_text(json.dumps(describe(a, name, out, out.with_suffix(".insns") if dump else None)),
                         encoding="utf-8")
            listing.append(str(f))
        (tmp / "liste.txt").write_text("\n".join(listing), encoding="utf-8")
        (tmp / "leer.bin").write_bytes(b"\x4e\x75")  # Ghidra verlangt irgendeinen Import
        # Skript kopieren, damit Ghidra nichts im Paketordner ablegt
        scripts = tmp / "scripts"
        scripts.mkdir()
        shutil.copy(Path(__file__).parent / "ghidra" / "AmigaDecompile.java", scripts)
        cmd = [str(ghidra / "support" / "analyzeHeadless"), str(tmp), "amidecomp",
               "-import", str(tmp / "leer.bin"), "-loader", "BinaryLoader",
               "-processor", "68000:BE:32:MC68020", "-noanalysis",
               "-scriptPath", str(scripts), "-postScript", "AmigaDecompile.java", str(tmp / "liste.txt")]
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        log = r.stdout + r.stderr
        if verbose:
            print(log)
        status = [l[l.index("AMIDECOMP"):] for l in log.splitlines() if "AMIDECOMP" in l]
        if not status:
            raise GhidraError("Ghidra lieferte kein Ergebnis:\n" + "\n".join(log.splitlines()[-25:]))
        return status
