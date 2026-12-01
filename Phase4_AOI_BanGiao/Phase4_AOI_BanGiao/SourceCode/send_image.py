#!/usr/bin/env python3
"""Inject a 1080p RGB888 frame into STM32N6 over the ST-LINK VCP.

pip install pyserial Pillow
python send_image.py anh_test.jpg --port COM4
Press USER1 while the script waits; --trigger sends the console command 'c'.
"""
import argparse
import struct
import sys
import time
import zlib
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
    from PIL import Image, ImageOps
except ModuleNotFoundError as exc:
    package = "pyserial" if exc.name == "serial" else "Pillow" if exc.name == "PIL" else exc.name
    print(f"Missing dependency: {package}. Activate your .venv, then run:\n"
          "python -m pip install pyserial Pillow", file=sys.stderr)
    raise SystemExit(1) from None

COM_PORT = None  # e.g. "COM4"; None selects a unique ST-LINK port
BAUD_RATE = 921600
WIDTH, HEIGHT = 1920, 1080
CHUNK_SIZE = 4096
IMAGE_BYTES = WIDTH * HEIGHT * 3
MAX_ATTEMPTS = 5
DEFAULT_IMAGE = Path(__file__).resolve().with_name("anh_test2.jpg")


class TransferError(RuntimeError):
    pass


def choose_port(explicit):
    if explicit:
        return explicit
    ports = list(list_ports.comports())
    matches = [p for p in ports if "STLINK" in
               f"{p.description} {p.manufacturer} {p.product}".upper().replace("-", "")]
    if len(matches) == 1:
        return matches[0].device
    available = ", ".join(f"{p.device} ({p.description})" for p in ports) or "none"
    raise TransferError(f"Specify --port COMx. Available ports: {available}")


def prepare_image(path):
    with Image.open(path) as source:
        image = ImageOps.exif_transpose(source).convert("RGB")
        image = image.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
        data = image.tobytes()
    if len(data) != IMAGE_BYTES:
        raise TransferError("Unexpected RGB888 image length")
    return data


def write_all(port, data):
    # Check short writes too; never send the suffix as a fresh packet.
    sent = 0
    while sent < len(data):
        n = port.write(data[sent:])
        if not n:
            raise TransferError("UART write made no progress")
        sent += n
    port.flush()


class Replies:
    """Bounded line parser retaining partial lines across serial timeouts."""
    def __init__(self, port):
        self.port = port
        self.pending = bytearray()

    def line(self, deadline):
        while time.monotonic() < deadline:
            split = self.pending.find(b"\n")
            if split >= 0:
                raw = bytes(self.pending[:split]).rstrip(b"\r")
                del self.pending[:split + 1]
                return raw
            incoming = self.port.read(min(max(self.port.in_waiting, 1), 512))
            self.pending.extend(incoming)
            if len(self.pending) > 4096:
                raise TransferError("Overlong UART reply; check baud rate/firmware")
        return None


def synchronize(port, replies, wait_seconds):
    print("Waiting for board: press USER1 (or use --trigger from live mode).")
    deadline = time.monotonic() + wait_seconds
    while time.monotonic() < deadline:
        write_all(port, b"SYNC")
        attempt_end = min(deadline, time.monotonic() + 0.5)
        while time.monotonic() < attempt_end:
            line = replies.line(attempt_end)
            if line is None:
                break
            if line == b"ACK AOI1 6220800 4096":
                return
            if line.startswith(b"ABORT "):
                raise TransferError("Board aborted the session; press USER1 and retry")
            # Ignore pre-handshake boot/console logs, never substring-match ACK.
    raise TransferError("Handshake timed out; check USER1, COM port and firmware")


def send_packet(port, replies, seq, payload, crc=None, final=False):
    checksum = zlib.crc32(payload) if crc is None else crc
    packet = struct.pack("<4sIII", b"AOI1", seq, len(payload), checksum) + payload
    expected = f"{'DONE' if final else 'ACK'} {seq}".encode("ascii")
    for attempt in range(MAX_ATTEMPTS):
        write_all(port, packet)
        deadline = time.monotonic() + (0.5 if final else 5.0)
        while time.monotonic() < deadline:
            line = replies.line(deadline)
            if line is None:
                break
            if line == expected:
                return
            if line.startswith(b"ABORT "):
                raise TransferError(f"Board aborted at chunk {seq}")
            if line == f"ERR {seq}".encode("ascii"):
                break
            if line.startswith(b"ERR "):
                raise TransferError(f"Board/host sequence mismatch: {line!r}")
            # Ignore stale ACKs, e.g. a duplicate packet after a delayed ACK.
        print(f"\nRetry {attempt + 1}/{MAX_ATTEMPTS}: chunk {seq}", file=sys.stderr)
    raise TransferError(f"No valid {expected!r}; transfer stopped at chunk {seq}")


def transfer(port, data, handshake_timeout=60.0, trigger=False):
    port.reset_input_buffer()
    replies = Replies(port)
    if trigger:
        # Send once: 'c' toggles capture/resume. Never repeat automatically.
        write_all(port, b"c")
        time.sleep(0.3)
    synchronize(port, replies, handshake_timeout)
    started = time.monotonic()
    count = (len(data) + CHUNK_SIZE - 1) // CHUNK_SIZE
    for seq, offset in enumerate(range(0, len(data), CHUNK_SIZE)):
        chunk = data[offset:offset + CHUNK_SIZE]
        send_packet(port, replies, seq, chunk)
        sent = offset + len(chunk)
        elapsed = max(time.monotonic() - started, 0.001)
        print(f"\r{sent / len(data):6.2%}  {sent:,}/{len(data):,} bytes"
              f"  {sent / elapsed / 1024:.1f} KiB/s", end="", flush=True)
    send_packet(port, replies, count, b"", crc=zlib.crc32(data), final=True)
    print(f"\nImage verified by board in {time.monotonic() - started:.1f}s."
          " AI starts after the 3s completion window.")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", default=DEFAULT_IMAGE,
                        help="image file; defaults to anh_test.jpg beside this script")
    parser.add_argument("--port", default=COM_PORT, help="ST-LINK VCP, e.g. COM4")
    parser.add_argument("--list-ports", action="store_true")
    parser.add_argument("--trigger", action="store_true", help="send 'c' once; board must be in live mode")
    parser.add_argument("--handshake-timeout", type=float, default=60.0)
    args = parser.parse_args(argv)
    if args.list_ports:
        for port in list_ports.comports():
            print(f"{port.device}: {port.description}")
        return 0
    if args.handshake_timeout <= 0:
        parser.error("--handshake-timeout must be positive")
    try:
        data = prepare_image(args.image)
        name = choose_port(args.port)
        print(f"RGB888 {WIDTH}x{HEIGHT}: {len(data):,} bytes; {name}, {BAUD_RATE} 8N1")
        with serial.Serial(name, BAUD_RATE, bytesize=serial.EIGHTBITS,
                           parity=serial.PARITY_NONE, stopbits=serial.STOPBITS_ONE,
                           timeout=0.05, write_timeout=3.0,
                           xonxoff=False, rtscts=False, dsrdtr=False) as port:
            transfer(port, data, args.handshake_timeout, args.trigger)
        return 0
    except KeyboardInterrupt:
        print("\nCancelled. Board times out and releases UART; then press USER1 to retry.", file=sys.stderr)
        return 130
    except (OSError, ValueError, serial.SerialException, TransferError) as exc:
        print(f"\nTransfer failed: {exc}\nClose PuTTY/TeraTerm before opening the VCP."
              " Wait for board timeout before a new session.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
