"""The Python runtime's hello: the transports a client may use (paperboat#1, the exec transport)."""

import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'runtimes', 'python', 'lib'))

import paperboat_runtime  # noqa: E402


class Hello(unittest.TestCase):
    def test_every_transport_by_default(self):
        with mock.patch.dict(os.environ, {}, clear=False):
            os.environ.pop('PAPERBOAT_TRANSPORTS', None)
            self.assertEqual(paperboat_runtime._hello('station')['transports'], ['shm', 'uds'])

    def test_only_those_paperboatd_names(self):
        # relayed through `exec` from a VM's container: no shared memory crosses it
        with mock.patch.dict(os.environ, {'PAPERBOAT_TRANSPORTS': 'uds'}):
            self.assertEqual(paperboat_runtime._hello('session')['transports'], ['uds'])
        with mock.patch.dict(os.environ, {'PAPERBOAT_TRANSPORTS': ' uds , shm '}):
            self.assertEqual(paperboat_runtime._hello('station')['transports'], ['shm', 'uds'])


if __name__ == '__main__':
    unittest.main()
