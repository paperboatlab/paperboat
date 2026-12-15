#!/usr/bin/env bash
# usage: scripts/macos-podman-test.sh : paperboat#1's Mac rules on this Mac, against its podman machine, which must be
# stopped first (it is started by the paperboatd under test, and left stopped). With no PAPERBOAT_BACKENDS, as a user
# has it: the machine started for a session and stopped at the idle exit; a machine the user started left running;
# venv-linux beside the Mac's venv, and what the Mac's has named; the folder check (a shared folder, an empty one, and
# one podman's machine doesn't share). Prints what it finds; its output goes in the PR. CI runs the same rules on Linux
# with stand-in engines (manager_test.cpp).
set -euo pipefail
cd "$(dirname "$0")/.."
daemon=${PAPERBOATD:-$PWD/build/paperboatd}
[ -x "$daemon" ] || { echo "no $daemon: build first" >&2; exit 2; }
machine=$(podman machine list --format '{{.Name}} {{.Running}}' | awk '$1 ~ /\*$/ || NR == 1 {sub(/\*$/, "", $1); print $1; exit}')
[ -n "$machine" ] || { echo "podman has no machine" >&2; exit 2; }
[ "$(podman machine inspect --format '{{.State}}' "$machine")" = stopped ] || { echo "stop $machine first: podman machine stop" >&2; exit 2; }
mkdir -p build
work=$(mktemp -d "$PWD/build/macos-podman-test.XXXXXX")  # under /Users: shared with the machine
unshared=$(mktemp -d /opt/homebrew/var/pb-unshared.XXXXXX)  # outside /Users, /private and /var/folders: not shared
run=$(mktemp -d /tmp/pb-mac.XXXXXX)
trap 'rm -rf "$work" "$unshared" "$run"' EXIT
echo "$(sw_vers -productName) $(sw_vers -productVersion), $(uname -m); $(podman --version); machine $machine (stopped)"
python3 -u - "$daemon" "$PWD/runtimes" "$work" "$unshared" "$run/control.sock" "$machine" <<'PY'
import json, os, socket, struct, subprocess, sys, time

daemon, runtimes, root, unshared, sock, machine = sys.argv[1:7]
state = os.path.join(root, "state")
L = struct.Struct("<I")


class Control:
    def __init__(s, path):
        s.s = socket.socket(socket.AF_UNIX); s.s.connect(path); s.f = s.s.makefile("rwb"); s.id = 0; s.events = []

    def call(s, op, **args):
        s.id += 1; s.f.write((json.dumps({"id": s.id, "op": op, "args": args}) + "\n").encode()); s.f.flush()
        while True:
            m = json.loads(s.f.readline())
            if "event" in m: s.events.append(m); continue
            if m.get("id") == s.id:
                if not m.get("ok"): raise RuntimeError(m.get("error"))
                return m["result"]

    def saw(s, name): return [e for e in s.events if e["event"] == name]

    def close(s): s.f.close(); s.s.close()


def runtime_eval(path, code, timeout=120):
    t0 = time.time()
    while True:
        r = socket.socket(socket.AF_UNIX)
        try:
            r.connect(path); break
        except OSError:
            r.close()
            if time.time() - t0 > timeout: raise
            time.sleep(0.05)
    f = r.makefile("rb")
    def recv():
        n = L.unpack(f.read(4))[0]; return json.loads(f.read(n))
    recv()
    d = json.dumps({"id": 1, "op": "eval", "args": {"code": code}}).encode(); r.sendall(L.pack(len(d)) + d)
    while True:
        m = recv()
        if m.get("id") == 1 and "ok" in m:
            r.close(); return m["result"]["data"]["text/plain"] if m["ok"] else m


def running():
    return subprocess.run(["podman", "machine", "inspect", "--format", "{{.State}}", machine], capture_output=True, text=True).stdout.strip()


def start(idle):
    log = open(os.path.join(root, "daemon.log"), "a")
    env = {k: v for k, v in os.environ.items() if k not in ("PAPERBOAT_BACKENDS",)}
    d = subprocess.Popen([daemon, "--socket", sock, "--state", state, "--runtimes", runtimes, "--idle-exit", str(idle)],
                         env=env, stdout=log, stderr=log, stdin=subprocess.DEVNULL)
    for _ in range(100):
        if os.path.exists(sock): break
        time.sleep(0.1)
    c = Control(sock); c.call("subscribe")
    return d, c


def gone(d, limit):
    try:
        d.wait(timeout=limit); return True
    except subprocess.TimeoutExpired:
        return False


# 1. the machine stopped: started for the session, said; venv-linux; the Mac's own packages named
user = os.path.join(state, "deps", "python-3-12", "user")
os.makedirs(user, exist_ok=True)
subprocess.run(["/opt/homebrew/bin/python3.12", "-m", "venv", os.path.join(user, "venv")], check=True)
os.makedirs(os.path.join(user, "venv", "lib", "python3.12", "site-packages", "numpy-2.3.0.dist-info"))  # as if pip added it natively
project = os.path.join(root, "project"); os.makedirs(project); open(os.path.join(project, "a.py"), "w").write("1\n")
d, c = start(idle=8)
try:
    t = time.time(); lease = c.call("acquire", runtime="python", mode="session", project=project, owner="macos-podman-test"); ta = time.time() - t
    print(f"1. session, machine stopped: backend {lease['backend']}, acquire {ta:.1f} s; events "
          f"{[e['event'] for e in c.events if e['event'].startswith('engine.')]}; machine {running()}; "
          f"machine.json {json.load(open(os.path.join(state, 'machine.json')))['machine']}")
    sock_path = os.path.join(lease["ipc"], "runtime.sock")
    print("   in the container: /work/user/venv holds", runtime_eval(sock_path, "import os; sorted(os.listdir('/work/user/venv'))"),
          "; on the Mac venv/ holds", sorted(os.listdir(os.path.join(user, "venv"))), "and venv-linux/", sorted(os.listdir(os.path.join(user, "venv-linux"))))
    print("   checked", lease["checked"], "; project entries", sorted(os.listdir(project)))
    time.sleep(0.5)
    print("   packages.native_only:", [e["message"] for e in c.saw("packages.native_only")])
    # 2. an empty folder: a probe, gone once checked
    empty = os.path.join(root, "empty"); os.makedirs(empty)
    e = c.call("acquire", runtime="python", mode="session", project=empty, policy={"writable_project": True}, owner="macos-podman-test")
    print("2. empty folder: checked", e["checked"], "; left in it", os.listdir(empty), "; answers", runtime_eval(os.path.join(e["ipc"], "runtime.sock"), "1+1"))
    c.call("release", lease=e["id"])
    # 3. a folder the machine doesn't share
    open(os.path.join(unshared, "model.py"), "w").write("1\n")
    try:  # podman's machine refuses it when the container is made; Colima would mount it empty, and the check exits 86
        u = c.call("acquire", runtime="python", mode="session", project=unshared, owner="macos-podman-test")
        for _ in range(50):
            p = [x for x in c.call("ps") if x["id"] == u["id"]]
            if p and p[0]["state"] != "running": break
            time.sleep(0.2)
        print(f"3. unshared folder: state {p[0]['state']}: {p[0]['error']}")
        c.call("release", lease=u["id"])
    except RuntimeError as e:
        print(f"3. unshared folder: refused: {e}")
    c.call("release", lease=lease["id"])
    c.close()
    # 4. the idle exit stops the machine paperboatd started
    t = time.time(); exited = gone(d, 60)
    print(f"4. idle exit: paperboatd exited {exited} after {time.time() - t:.0f} s; machine {running()}; machine.json left {os.path.exists(os.path.join(state, 'machine.json'))}")
finally:
    if d.poll() is None: d.terminate(); d.wait(timeout=60)

# 5. a machine the user started is left running
subprocess.run(["podman", "machine", "start", machine], capture_output=True, check=True)
d, c = start(idle=8)
try:
    lease = c.call("acquire", runtime="python", mode="session", owner="macos-podman-test")
    print(f"5. machine running when paperboatd found it: events {[e['event'] for e in c.events if e['event'].startswith('engine.')]}")
    c.call("release", lease=lease["id"]); c.close()
    exited = gone(d, 60)
    print(f"   idle exit {exited}: machine {running()}")
finally:
    if d.poll() is None: d.terminate(); d.wait(timeout=60)
    subprocess.run(["podman", "machine", "stop", machine], capture_output=True)
    print(f"   stopped by this script: machine {running()}")
PY
