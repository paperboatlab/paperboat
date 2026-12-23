# Writes the two dsres fixtures Import › MAT is tested on, in the layouts OpenModelica and Dymola write (MATLAB v4,
# Aclass "Atrajectory" 1.1): om_res.mat as OpenModelica's _res.mat (binTrans, doubles), dymola_dsres.mat as Dymola's
# older dsres.mat (binNormal, its data in singles). A small DC motor: the time, two variables over time, one stored as
# an alias of another negated, and two parameters. Run with python3 from anywhere; it needs nothing but the standard
# library. The files are committed; the expected .pbr beside them is what the importer makes of them.
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

# name, description, matrix, index (1-based; negative when negated)
VARIABLES = [
    ("time", "Simulation time [s]", 0, 1),
    ("motor.w", "Angular velocity [rad/s|rpm]", 2, 2),
    ("motor.i", "Current [A]", 2, 3),
    ("motor.tau", "Torque, the current negated [N.m]", 2, -3),
    ("motor.J", "Inertia [kg.m2]", 1, 2),
    ("motor.k", "Motor constant", 1, 3),
]
# Dymola repeats the time of an event: 0.25 twice.
TIMES = [0.0, 0.125, 0.25, 0.25, 0.375, 0.5]
W = [0.0, 1.5, 2.75, 2.75, 3.5, 3.875]
I = [10.0, 6.5, 4.25, -1.0, -0.5, -0.25]
DATA1 = [[0.0, 0.5], [0.0125, 0.0125], [0.05, 0.05]]  # time, J, k: at the start and the end


def matrix(name, rows, cols, values, precision, text=False):
    """A v4 matrix, little-endian: MOPT (M 0, O 0, P, T), rows, cols, imagf, namelen, the name, the data by column."""
    mopt = precision * 10 + (1 if text else 0)
    head = struct.pack("<5i", mopt, rows, cols, 0, len(name) + 1) + name.encode() + b"\0"
    fmt = {0: "d", 1: "f", 2: "i", 5: "B"}[precision]
    return head + struct.pack(f"<{len(values)}{fmt}", *values)


def chars(texts, transposed):
    width = max(len(t) for t in texts)
    padded = [t.ljust(width) for t in texts]
    if transposed:  # each text a column
        return width, len(texts), [ord(c) for t in padded for c in t]
    return len(texts), width, [ord(padded[i][k]) for k in range(width) for i in range(len(texts))]


def numbers(rows_of_vars, transposed):
    """`rows_of_vars[v][k]`: binTrans stores each variable as a row (data by column: one time at a time)."""
    nv, nk = len(rows_of_vars), len(rows_of_vars[0])
    if transposed:
        return nv, nk, [rows_of_vars[v][k] for k in range(nk) for v in range(nv)]
    return nk, nv, [rows_of_vars[v][k] for v in range(nv) for k in range(nk)]


def dsres(transposed, precision):
    out = b""
    aclass = ["Atrajectory", "1.1", "", "binTrans" if transposed else "binNormal"]
    r, c, v = chars(aclass, False)
    out += matrix("Aclass", r, c, v, 5, True)
    for key, texts in (("name", [x[0] for x in VARIABLES]), ("description", [x[1] for x in VARIABLES])):
        r, c, v = chars(texts, transposed)
        out += matrix(key, r, c, v, 5, True)
    info = [[x[2], x[3], 0, -1] for x in VARIABLES]
    r, c, v = numbers(info, not transposed)  # dataInfo is one row a variable in binNormal, one column in binTrans
    out += matrix("dataInfo", r, c, v, 2)
    r, c, v = numbers(DATA1, transposed)
    out += matrix("data_1", r, c, v, precision)
    r, c, v = numbers([TIMES, W, I], transposed)
    out += matrix("data_2", r, c, v, precision)
    return out


if __name__ == "__main__":
    (HERE / "om_res.mat").write_bytes(dsres(True, 0))
    (HERE / "dymola_dsres.mat").write_bytes(dsres(False, 1))
    sys.exit(0)
