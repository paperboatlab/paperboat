#!/usr/bin/env bash
# usage: scripts/macos-vm-test.sh [podman|docker]... : the exec transport (paperboat#1) on this Mac, against the engines
# given (default: each of podman and docker whose `info` answers: podman machine, Colima or Docker Desktop). For each,
# a paperboatd of its own (build/paperboatd, or $PAPERBOATD) with PAPERBOAT_BACKENDS=<engine>, a Python and a Julia
# session through the relay: open, round trip, a 50 MB result, 8 clients, interrupt, a client gone during a cell,
# release, and paperboatd killed with 3 clients. Prints what it measures; its output goes in the PRs of paperboat#1.
# GitHub's Mac runners can't run a VM: CI runs the same transport on Linux (PAPERBOAT_RUNTIME_TRANSPORT=exec).
set -euo pipefail
cd "$(dirname "$0")/.."
daemon=${PAPERBOATD:-$PWD/build/paperboatd}
[ -x "$daemon" ] || { echo "no $daemon: build first (cmake -S . -B build -G Ninja && ninja -C build)" >&2; exit 2; }
engines=("$@")
if [ ${#engines[@]} -eq 0 ]; then
  for e in podman docker; do
    command -v "$e" >/dev/null && "$e" info >/dev/null 2>&1 && engines+=("$e")
  done
fi
[ ${#engines[@]} -gt 0 ] || { echo "no engine runs: start podman machine, Colima or Docker Desktop" >&2; exit 2; }
# under the checkout, not $TMPDIR: Colima shares only the home folder with its VM, and a folder it doesn't share mounts
# empty (the runtime's library with it)
mkdir -p build
work=$(mktemp -d "$PWD/build/macos-vm-test.XXXXXX")
run=$(mktemp -d /tmp/pb-vm.XXXXXX)  # the control socket: a short path (a socket's holds 104 bytes on a Mac)
trap 'rm -rf "$work" "$run"' EXIT
echo "$(sw_vers -productName 2>/dev/null) $(sw_vers -productVersion 2>/dev/null), $(uname -m); paperboatd $("$daemon" --version 2>/dev/null || echo "$daemon")"
for e in "${engines[@]}"; do
  echo "== $e: $("$e" version --format '{{.Server.Version}}' 2>/dev/null || "$e" --version)"
  python3 -u - "$daemon" "$PWD/runtimes" "$work/$e" "$e" "$run/$e.sock" <<'PY'
import json, os, signal, socket, statistics as st, struct, subprocess, sys, time

daemon, runtimes, root, engine, sock = sys.argv[1:6]
L = struct.Struct("<I")


class Control:
    def __init__(s, path):
        s.s = socket.socket(socket.AF_UNIX); s.s.connect(path); s.f = s.s.makefile("rwb"); s.id = 0

    def call(s, op, **args):
        s.id += 1; s.f.write((json.dumps({"id": s.id, "op": op, "args": args}) + "\n").encode()); s.f.flush()
        while True:
            m = json.loads(s.f.readline())
            if m.get("id") == s.id:
                if not m.get("ok"): raise RuntimeError(m.get("error"))
                return m["result"]


class Runtime:
    def __init__(s, path, timeout=180):
        t0 = time.perf_counter(); s.id = 0
        while True:
            s.s = socket.socket(socket.AF_UNIX)
            try:
                s.s.connect(path); break
            except OSError:
                s.s.close()
                if time.perf_counter() - t0 > timeout: raise
                time.sleep(0.05)
        s.hello = s.recv(); s.open_ms = (time.perf_counter() - t0) * 1e3

    def exact(s, n):
        b = bytearray()
        while len(b) < n:
            c = s.s.recv(min(n - len(b), 1 << 20))
            if not c: raise EOFError
            b += c
        return bytes(b)

    def recv(s): return json.loads(s.exact(L.unpack(s.exact(4))[0]))

    def send(s, op, **args):
        s.id += 1; d = json.dumps({"id": s.id, "op": op, "args": args}).encode(); s.s.sendall(L.pack(len(d)) + d); return s.id

    def call(s, op, on=None, **args):
        i = s.send(op, **args)
        while True:
            m = s.recv()
            if m.get("id") == i and "ok" in m: return m
            if on: on(m)


def execs(name=""):
    return len(subprocess.run(["pgrep", "-f", f"{engine} exec -i pb-{name}"], capture_output=True, text=True).stdout.split())


def start():
    os.makedirs(root, exist_ok=True)
    log = open(os.path.join(root, "daemon.log"), "a")
    d = subprocess.Popen([daemon, "--socket", sock, "--state", os.path.join(root, "state"), "--runtimes", runtimes, "--idle-exit", "0"],
                         env=dict(os.environ, PAPERBOAT_BACKENDS=engine), stdout=log, stderr=log, stdin=subprocess.DEVNULL)
    for _ in range(100):
        if os.path.exists(sock): break
        time.sleep(0.1)
    return d, Control(sock)


d, c = start()
try:
    for rt in ("python", "julia"):
        jl = rt == "julia"
        t = time.perf_counter(); lease = c.call("acquire", runtime=rt, mode="session", owner="macos-vm-test"); ta = time.perf_counter() - t
        path = os.path.join(lease["ipc"], "runtime.sock")
        r = Runtime(path)
        print(f"{rt}: acquire {ta:.2f} s, first hello {r.open_ms:.0f} ms, transports {r.hello['transports']}")
        opens = []
        for _ in range(10):
            x = Runtime(path); opens.append(x.open_ms); x.s.close()
        pings = []
        for _ in range(200):
            t = time.perf_counter(); r.call("ping"); pings.append((time.perf_counter() - t) * 1e3)
        evals = []
        for _ in range(50):
            t = time.perf_counter(); r.call("eval", code="6*7"); evals.append((time.perf_counter() - t) * 1e3)
        print(f"  open {st.median(opens):.0f} ms, ping {st.median(pings):.2f} ms, eval 6*7 {st.median(evals):.2f} ms (medians)")
        big = 's = repeat("x", 50_000_000); print(s); length(s)' if jl else "s = 'x' * 50_000_000\nprint(s, end='')\nlen(s)"
        r.call("eval", code=big)
        n = [0]
        t = time.perf_counter(); r.call("eval", code=big, on=lambda m: n.__setitem__(0, n[0] + len(m.get("text", "")))); t50 = time.perf_counter() - t
        t = time.perf_counter(); many = [Runtime(path) for _ in range(8)]; t8 = (time.perf_counter() - t) * 1e3
        p8 = []
        for x in many:
            t = time.perf_counter(); x.call("ping"); p8.append((time.perf_counter() - t) * 1e3)
        e8 = execs()
        for x in many: x.s.close()
        time.sleep(2.5)
        print(f"  50 MB printed: {t50:.2f} s ({n[0]} bytes); 8 clients open in {t8:.0f} ms, ping {st.median(p8):.2f} ms; execs {e8}, 2.5 s after they closed {execs()}")
        busy = "while true; sleep(0.01); end" if jl else "import time\nwhile True: time.sleep(0.01)"
        i = r.send("eval", code=busy); time.sleep(1.5)
        t = time.perf_counter(); res = c.call("interrupt", lease=lease["id"]); ti = (time.perf_counter() - t) * 1e3
        while True:
            m = r.recv()
            if m.get("id") == i and "ok" in m: break
        print(f"  interrupt: delivered {res['delivered']} in {ti:.0f} ms, the cell ended with {m.get('error', {}).get('type')},"
              f" then 1+1 = {r.call('eval', code='1+1')['result']['data']['text/plain']}")
        x = Runtime(path); x.send("eval", code="sleep(3)" if jl else "time.sleep(3)"); time.sleep(0.5); before = execs(); x.s.close(); time.sleep(1.5)
        print(f"  a client gone during a 3 s cell: execs {before} -> {execs()} 1.5 s later")
        t = time.perf_counter(); c.call("release", lease=lease["id"]); tr = time.perf_counter() - t; time.sleep(1)
        left = subprocess.run([engine, "ps", "-aq", "--filter", "label=paperboat.lease=" + lease["id"]], capture_output=True, text=True).stdout.split()
        try:
            r.call("ping"); eof = "still answers"
        except (EOFError, OSError):
            eof = "reads EOF"
        print(f"  release {tr:.2f} s: the client {eof}; containers left {len(left)}, execs {execs()}")
    # paperboatd killed with 3 clients: its cleaner removes the container, and with it the execs
    lease = c.call("acquire", runtime="python", mode="session", owner="macos-vm-test")
    path = os.path.join(lease["ipc"], "runtime.sock")
    three = [Runtime(path) for _ in range(3)]
    d.send_signal(signal.SIGKILL); d.wait(); t0 = time.perf_counter()

    def ended(x):
        try:
            x.s.settimeout(5); x.call("ping"); return False
        except (EOFError, OSError):
            return True

    alive, deadline = list(three), t0 + 30
    while alive and time.perf_counter() < deadline:
        alive = [x for x in alive if not ended(x)]
        if alive: time.sleep(0.2)
    took = time.perf_counter() - t0
    while execs() and time.perf_counter() < deadline: time.sleep(0.2)
    print(f"paperboatd SIGKILL with 3 clients: {3 - len(alive)} read EOF within {took:.1f} s; execs left {execs()}")
finally:
    if d.poll() is None:
        d.terminate(); d.wait(timeout=60)
PY
done
