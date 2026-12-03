"""Score the C++ transpose engines (tools/render) next to the Python reference (PLAN.md 8.1).

    python tools/eval/compare.py exact                  C++ varispeed against reference engine_a, sample by sample
    python tools/eval/compare.py scen [name] [engines=A,M,CA,CM,CS]
                                                        the guitar scenarios of reference/run_tests.py
Engines: A, M, L and O are the reference (varispeed alone, predictive, predictive looking ahead, offline), CA
CM and CO the same in C++, CS Signalsmith Stretch (the old Studio engine). Build tp_render first (scripts\\build.bat).
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "reference"))
args = sys.argv[1:]
sys.argv = sys.argv[:1]          # run_tests reads its own options from the command line
import run_tests as rt           # noqa: E402
from synth import guitar         # noqa: E402
from tp_ref import Params, engine_a  # noqa: E402
from wavio import read_wav, write_wav  # noqa: E402

EXE = os.path.join(ROOT, "build", "Release", "tools", "render", "tp_render.exe")
TMP = tempfile.mkdtemp()
FS = Params().fs
CPU = {}


def render(engine, x, st, block=64):
    a, b = os.path.join(TMP, "in.wav"), os.path.join(TMP, "out.wav")
    write_wav(a, x.astype(np.float32), int(FS))
    out = subprocess.run([EXE, engine, str(st), a, b, str(block)], capture_output=True, text=True, check=True).stdout
    CPU.setdefault(engine, []).append(float(out.split("cpu ")[1].split()[0]))
    y, _ = read_wav(b)
    return (y[:, 0] if y.ndim > 1 else y), int(out.split("latency ")[1].split()[0])


reference_run = rt.run


def run(engine, x, st):
    names = {"CA": "varispeed", "CM": "live", "CS": "studio", "CO": "offline"}
    return render(names[engine], x, st) if engine in names else reference_run(engine, x, st)


rt.run = run
rt.ENGINES = tuple(next((a.split("=")[1] for a in args if a.startswith("engines=")), "A,M,CA,CM").split(","))

if "exact" in args:
    print("== C++ varispeed against reference engine_a ==")
    for name, notes, dur, st, opt in rt.SCENARIOS:
        x = guitar(notes, FS, dur, 1.0, seed=7, **opt)
        yr, lr = engine_a(x, Params(), float(st))
        for block in (64, 37, 1):
            yc, lc = render("varispeed", x, st, block)
            err = np.sqrt(np.mean((yc - yr) ** 2)) / np.sqrt(np.mean(yr ** 2))
            print(f"  {name}  block {block:3d}  latency {lc}/{lr}  error {20 * np.log10(err + 1e-15):7.1f} dB")
if "scen" in args:
    rt.test_scenarios(next((a for a in args if a not in ("exact", "scen") and not a.startswith("engines=")), None))
for k, v in CPU.items():
    print(f"cpu {k}: mean {np.mean(v):.2f} %, most {np.max(v):.2f} % of one core")
