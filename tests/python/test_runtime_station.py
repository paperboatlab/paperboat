"""The Python runtime in station mode: code that ends the program is an answer, never a client left waiting."""

import json
import mmap
import os
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest

import own_folders  # noqa: F401  a run's own folders, never the person's
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'runtimes', 'python', 'lib'))

import paperboat_runtime  # noqa: E402

STATION = '''
import sys
import paperboat_runtime as pb

class Gain:
    def __init__(self, k=1.0):
        if k < 0:
            sys.exit('k must not be negative')
        self.k = k
    def step(self, u):
        if u[0] > 9:
            sys.exit(4)
        return [self.k * u[0]]

pb.register('gain', Gain)
'''


class Exits(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name
        self.client, server = socket.socketpair()
        self.addCleanup(self.client.close)
        self.client.settimeout(5)  # an answer that never comes fails the test, it does not hang it
        self.last = 0
        # `server` stays referenced here, as `accept` keeps the last socket it took: no end of the thread closes it
        self.server = server
        self.addCleanup(server.close)
        threading.Thread(target=paperboat_runtime._serve_connection, args=(server, 'station', None, threading.Event()), daemon=True).start()
        self.assertEqual(self.read()['type'], 'hello')

    def exactly(self, n):
        data = b''
        while len(data) < n:
            chunk = self.client.recv(n - len(data))
            self.assertTrue(chunk, 'the runtime closed the connection')
            data += chunk
        return data

    def read(self):
        return json.loads(self.exactly(struct.unpack('<I', self.exactly(4))[0]))

    def ask(self, op, **args):
        self.last += 1
        body = json.dumps({'id': self.last, 'op': op, 'args': args}).encode()
        self.client.sendall(struct.pack('<I', len(body)) + body)
        answer = self.read()
        self.assertEqual(answer['id'], self.last)
        return answer

    def file(self, name, text):
        path = os.path.join(self.folder, name)
        with open(path, 'w') as f:
            f.write(text)
        return path

    def test_a_file_that_exits_as_it_loads(self):
        for call, said in (('sys.exit(3)', 'sys.exit(3)'), ('sys.exit()', 'sys.exit()'), ("sys.exit('no camera')", "sys.exit('no camera')")):
            with self.subTest(call):
                answer = self.ask('load', path=self.file('station.py', f'import sys\n{call}\n'))
                self.assertFalse(answer['ok'])
                self.assertEqual(answer['error']['type'], 'SystemExit')
                self.assertEqual(answer['error']['message'], f"the station's file ended the program: {said}")
                self.assertIn('station.py", line 2', answer['error']['traceback'])
        self.assertTrue(self.ask('ping')['ok'])  # the runtime still serves

    def test_a_block_that_exits(self):
        self.assertTrue(self.ask('load', path=self.file('station.py', STATION))['ok'])
        made = self.ask('new', type='gain', params={'k': -1})
        self.assertEqual(made['error']['message'], "the station's file ended the program: sys.exit('k must not be negative')")
        gain = self.ask('new', type='gain', params={'k': 2})['result']['instance']
        stepped = self.ask('call', instance=gain, method='step', args=[[10]])
        self.assertEqual(stepped['error']['message'], "the station's file ended the program: sys.exit(4)")
        self.assertEqual(self.ask('call', instance=gain, method='step', args=[[3]])['result'], [6])

    @unittest.skipUnless(sys.platform == 'linux', 'the shared-memory channel waits on a futex')
    def test_a_block_that_exits_on_the_fast_path(self):
        self.assertTrue(self.ask('load', path=self.file('station.py', STATION))['ok'])
        gain = self.ask('new', type='gain')['result']['instance']
        slot = 128  # 64 + 8 for one value, rounded up to 64
        path = self.file('fast.shm', '\0' * 2 * slot)
        with open(path, 'r+b') as f, mmap.mmap(f.fileno(), 2 * slot) as shared:
            self.assertTrue(self.ask('shm', path=path, capacity=1)['ok'])
            handle = self.ask('bind', instance=gain, method='step')['result']['handle']
            for seq, value, status in ((1, 10.0, 1), (2, 3.0, 0)):  # one that exits, then one that doesn't
                shared[64:72] = struct.pack('<d', value)
                shared[4:12] = struct.pack('<II', handle, 1)
                shared[0:4] = struct.pack('<I', seq)
                until = time.monotonic() + 5
                while struct.unpack('<I', shared[slot : slot + 4])[0] != seq:
                    self.assertLess(time.monotonic(), until, 'no answer on the fast path')
                    time.sleep(0.01)
                self.assertEqual(struct.unpack('<I', shared[slot + 4 : slot + 8])[0], status)
            shared[0:4] = struct.pack('<I', 0xFFFFFFFF)  # closed, as a client closes it
        self.assertEqual(self.read()['message'], "SystemExit: the station's file ended the program: sys.exit(4) (station.py, line 12)")


if __name__ == '__main__':
    unittest.main()
