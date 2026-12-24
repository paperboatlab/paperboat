"""Station requests and FastChannel calls that invoke sys.exit return an error instead of hanging."""

import ctypes
import json
import os
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'runtimes', 'python', 'lib'))

import paperboat_runtime  # noqa: E402

_LEN = struct.Struct('<I')


def _send(sock, msg):
    data = json.dumps(msg).encode()
    sock.sendall(_LEN.pack(len(data)) + data)


def _recv(sock):
    head = b''
    while len(head) < 4:
        chunk = sock.recv(4 - len(head))
        if not chunk:
            return None
        head += chunk
    size = _LEN.unpack(head)[0]
    body = b''
    while len(body) < size:
        chunk = sock.recv(size - len(body))
        if not chunk:
            return None
        body += chunk
    return json.loads(body)


class StationSystemExit(unittest.TestCase):
    def test_load_new_and_call_survive_system_exit(self):
        client, server = socket.socketpair()
        stop = threading.Event()
        thread = threading.Thread(
            target=paperboat_runtime._serve_connection,
            args=(server, 'station', None, stop),
            daemon=True,
        )
        thread.start()
        try:
            hello = _recv(client)
            self.assertEqual(hello['type'], 'hello')

            with tempfile.NamedTemporaryFile('w', suffix='.py', delete=False) as f:
                f.write('import sys\nsys.exit(3)\n')
                exit_file = f.name
            try:
                _send(client, {'id': 1, 'op': 'load', 'args': {'path': exit_file}})
                reply = _recv(client)
                self.assertFalse(reply['ok'])
                self.assertEqual(reply['error']['type'], 'SystemExit')
                self.assertEqual(reply['error']['message'], '3')
            finally:
                os.unlink(exit_file)

            class Exiting:
                def __init__(self):
                    sys.exit(4)

            class ExitingStep:
                def step(self):
                    sys.exit(5)

            paperboat_runtime.register('exiting_init', Exiting)
            paperboat_runtime.register('exiting_step', ExitingStep)

            _send(client, {'id': 2, 'op': 'new', 'args': {'type': 'exiting_init', 'params': {}}})
            reply = _recv(client)
            self.assertFalse(reply['ok'])
            self.assertEqual(reply['error']['type'], 'SystemExit')
            self.assertEqual(reply['error']['message'], '4')

            _send(client, {'id': 3, 'op': 'new', 'args': {'type': 'exiting_step', 'params': {}}})
            created = _recv(client)
            self.assertTrue(created['ok'])
            inst = created['result']['instance']

            _send(client, {'id': 4, 'op': 'call', 'args': {'instance': inst, 'method': 'step', 'args': []}})
            reply = _recv(client)
            self.assertFalse(reply['ok'])
            self.assertEqual(reply['error']['type'], 'SystemExit')
            self.assertEqual(reply['error']['message'], '5')

            # Connection stays alive after SystemExit.
            _send(client, {'id': 5, 'op': 'ping', 'args': {}})
            self.assertTrue(_recv(client)['ok'])
        finally:
            client.close()
            thread.join(timeout=2)

    def test_fast_channel_survives_system_exit(self):
        class FakeConn:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)

        class ExitingBlock:
            def step(self, vals):
                sys.exit(7)

        conn = FakeConn()
        station = paperboat_runtime.Station(conn)
        station.bound[1] = (ExitingBlock(), ExitingBlock().step)
        capacity = 2
        slot = (64 + 8 * capacity + 63) // 64 * 64
        with tempfile.NamedTemporaryFile(delete=False) as f:
            f.write(b'\x00' * (2 * slot))
            shm_path = f.name
        try:
            with mock.patch.object(paperboat_runtime, '_futex'):
                chan = paperboat_runtime.FastChannel(shm_path, capacity, station, conn)
                chan.start()
                chan.req_handle.value = 1
                chan.req_n.value = 1
                chan.req_vals[0] = 1.0
                chan.req_seq.value = 1
                deadline = time.monotonic() + 2
                while chan.rep_seq.value != 1 and time.monotonic() < deadline:
                    time.sleep(0.005)
                self.assertEqual(chan.rep_seq.value, 1)
                self.assertEqual(chan.rep_status.value, 1)
                self.assertEqual(chan.rep_n.value, 0)
                self.assertTrue(any(m.get('type') == 'fast_error' and 'SystemExit: 7' in m.get('message', '') for m in conn.messages))
                chan.req_seq.value = 0xFFFFFFFF
                chan.join(timeout=2)
                chan.mm.close()
        finally:
            os.unlink(shm_path)


if __name__ == '__main__':
    unittest.main()
