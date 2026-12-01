"""Host protocol tests against an independent stop-and-wait board simulator.

Run: python -m unittest discover -s tests -v
These tests do not execute STM32 HAL code or validate real UART timing.
"""
import contextlib
import io
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import send_image as host
from PIL import Image


class Board:
    def __init__(self, fail=None):
        self.output = bytearray()
        self.image = bytearray()
        self.expected = 0
        self.attempts = {}
        self.fail = fail
        self.done = False

    @property
    def in_waiting(self):
        return len(self.output)

    def reset_input_buffer(self):
        self.output.clear()

    def flush(self):
        pass

    def read(self, n):
        # Force fragmented replies, including split ACK/sequence/newline.
        n = min(n, 2)
        result = bytes(self.output[:n])
        del self.output[:n]
        return result

    def reply(self, text):
        self.output.extend(text.encode() + b"\n")

    def write(self, packet):
        if packet == b"SYNC":
            self.reply("noise ACK is not a handshake")
            self.reply("ACK AOI1 6220800 4096")
            return len(packet)
        magic, seq, n, checksum = struct.unpack("<4sIII", packet[:16])
        assert magic == b"AOI1" and len(packet) == n + 16
        payload = packet[16:]
        self.attempts[seq] = self.attempts.get(seq, 0) + 1
        if not n:
            assert seq == self.expected
            assert checksum == zlib.crc32(self.image)
            self.done = True
            if self.fail != "lost_done" or self.attempts[seq] > 1:
                self.reply(f"DONE {seq}")
            return len(packet)
        if self.fail == "abort":
            self.reply(f"ABORT {self.expected}")
            return len(packet)
        if self.fail == "crc_once" and seq == 0 and self.attempts[seq] == 1:
            # Corrupt one bit on the simulated wire, preserving the header CRC.
            payload = bytes([payload[0] ^ 1]) + payload[1:]
        if zlib.crc32(payload) != checksum or self.fail == "always_err":
            self.reply(f"ERR {seq}")
            return len(packet)
        if seq == self.expected:
            self.image.extend(payload)
            self.expected += 1
        else:
            assert seq == self.expected - 1
        if self.fail != "lost_ack" or seq != 0 or self.attempts[seq] > 1:
            self.reply(f"ACK {seq}")
        return len(packet)


class ProtocolTests(unittest.TestCase):
    def run_transfer(self, fail=None):
        data = bytes(range(256)) * 33 + b"last"  # 4096 + 4096 + 260
        board = Board(fail)
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            host.transfer(board, data)
        self.assertEqual(bytes(board.image), data)
        self.assertTrue(board.done)
        return board

    def test_chunk_tail_and_fragmented_replies(self):
        self.assertEqual(self.run_transfer().expected, 3)

    def test_crc_retry(self):
        self.assertEqual(self.run_transfer("crc_once").attempts[0], 2)

    def test_lost_ack_does_not_duplicate_image(self):
        # Speed up timeout without changing protocol behavior.
        with patch.object(host.time, "monotonic", side_effect=iter(x * 0.001 for x in range(100000))):
            self.assertEqual(self.run_transfer("lost_ack").attempts[0], 2)

    def test_lost_done_is_retried(self):
        with patch.object(host.time, "monotonic", side_effect=iter(x * 0.001 for x in range(100000))):
            self.assertEqual(self.run_transfer("lost_done").attempts[3], 2)

    def test_retries_are_bounded(self):
        board = Board("always_err")
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(host.TransferError):
            host.send_packet(board, host.Replies(board), 0, b"payload")
        self.assertEqual(board.attempts[0], host.MAX_ATTEMPTS)

    def test_abort(self):
        board = Board("abort")
        with self.assertRaises(host.TransferError):
            host.send_packet(board, host.Replies(board), 0, b"payload")
        self.assertEqual(board.attempts[0], 1)

    def test_image_converts_and_resizes(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "gray.png"
            Image.new("L", (17, 13), 91).save(path)
            raw = host.prepare_image(path)
        self.assertEqual(len(raw), 6220800)
        self.assertEqual(raw[:3], bytes([91, 91, 91]))

    def test_full_1080p_transfer(self):
        data = bytes(range(256)) * 24300
        board = Board()
        with contextlib.redirect_stdout(io.StringIO()):
            host.transfer(board, data)
        self.assertEqual(board.image, data)
        self.assertEqual(board.expected, 1519)


if __name__ == "__main__":
    unittest.main()
