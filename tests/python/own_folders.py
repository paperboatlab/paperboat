"""A test's own folders, never the person's: the rule of scripts/own-folders.mts, for the Python tests. Importing this
moves what would be the person's to a folder of this run's own (scripts/sandbox.sh's folders are its own already, and
stay), and fails the test where something of the person's is left. Windows has other variables and runs no tests in CI."""

import atexit
import contextlib
import os
import shutil
import signal
import subprocess
import tempfile
import time

GIVEN = {'HOME': 'home', 'PAPERBOAT_HOME': 'paperboat', 'PAPERBOAT_RUNTIME_DIR': 'run/paperboat', 'XDG_RUNTIME_DIR': 'run'}
# a program or a checkout of the person's, which a test reads
KEPT = ('PAPERBOATD', 'PAPERBOAT_BIN', 'PAPERBOAT_EXAMPLES_DIR', 'PAPERBOAT_DOWNLOADS')
# XDG_ names that hold the person's folders whole
WHOLE = {'XDG_CONFIG_HOME': '.config', 'XDG_DATA_HOME': '.local/share', 'XDG_STATE_HOME': '.local/state',
         'XDG_DOCUMENTS_DIR': 'Documents'}


def _inside(path, folder):
    return path == folder or path.startswith(folder + os.sep)


def _theirs(name, value):
    import pwd
    home, uid = pwd.getpwuid(os.getuid()).pw_dir, os.getuid()
    path, runtime = os.path.realpath(value), f'/run/user/{uid}'
    if name == 'HOME':
        return path == os.path.realpath(home)
    if _inside(path, runtime):
        return not _inside(path, f'{runtime}/pb-sandbox')
    if name in WHOLE:
        return path == os.path.realpath(os.path.join(home, WHOLE[name]))
    theirs = [os.path.join(home, d) for d in ('.local/share/paperboat', '.config/paperboat', 'Documents/paperboat')]
    return any(_inside(path, os.path.realpath(d)) for d in theirs + [f'/tmp/paperboat-{uid}'])


def personal(env):
    """What of `env` is the person's, by name. Unset is theirs too: the platform falls back to their folders."""
    given = [name for name in GIVEN if not env.get(name) or _theirs(name, env[name])]
    others = [name for name, value in env.items()
              if name.startswith(('XDG_', 'PAPERBOAT_')) and name not in GIVEN and name not in KEPT
              and value.startswith('/') and _theirs(name, value)]
    return given + others


def _naming(run):
    """What still runs of a run: the programs that name `run` in their command line, which is this run's alone, and the
    pause process podman keeps for the run's runtime folder, which names nothing and has its number written there."""
    pause = 0
    with contextlib.suppress(OSError, ValueError), open(f'{run}/run/libpod/tmp/pause.pid') as file:
        pause = int(file.read())
    listed = subprocess.run(['ps', '-axww', '-o', 'pid=,args='], capture_output=True, text=True, check=False).stdout
    lines = [(int(line.split()[0]), line) for line in listed.splitlines()]
    return [pid for pid, line in lines if run + '/' in line or pid == pause]


def _end(run):
    """Stops what the tests' programs left running, a paperboatd above all, waits a few seconds at most until it is gone
    (or it would write the folder again), and removes the folder."""
    for pid in _naming(run):
        with contextlib.suppress(ProcessLookupError):
            os.kill(pid, signal.SIGTERM)
    for _ in range(100):
        if not _naming(run):
            break
        time.sleep(0.02)
    shutil.rmtree(run, ignore_errors=True)


def _move():
    move = personal(os.environ)
    if move:
        run = tempfile.mkdtemp(prefix='pb-test-', dir='/tmp')  # not the temporary folder: too long for a socket
        atexit.register(_end, run)
        if 'HOME' in move:  # no container from a run outside a sandbox: its image would be pulled into this run's folder
            os.environ.setdefault('PAPERBOAT_BACKENDS', 'native')
        for name in move:
            if name in GIVEN:
                folder = os.path.join(run, GIVEN[name])
                os.makedirs(folder, mode=0o700, exist_ok=True)
                os.environ[name] = folder
            else:
                del os.environ[name]
    left = personal(os.environ)
    if left:
        raise RuntimeError(f'this test would run with your own folders ({", ".join(left)}): see tests/python/own_folders.py')


if os.name == 'posix':
    _move()
