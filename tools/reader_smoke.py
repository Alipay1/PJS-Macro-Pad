"""Windows HIL smoke test: FAT write -> direct reader exit -> HID -> re-export -> SHA256.

Use an MP_HIL_SETTINGS build and leave the board in keyboard mode. Only a new,
randomly named test file is written; macropad.yaml and other files are untouched.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import subprocess
import threading
import time

import serial


def ps(command):
    return subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', command],
                          check=True, capture_output=True, timeout=20).stdout.decode(errors='replace').strip()


def volume():
    # Scope every write/test to this product and serial, never assume E: is the TF card.
    letter = ps(r"""$ErrorActionPreference='Stop'; foreach ($d in (Get-CimInstance Win32_DiskDrive -Filter "InterfaceType='USB'")) {
        # Composite HID/UAC/MSC has an interface node between the disk and product.
        $id=$d.PNPDeviceID; $matched=$false
        for ($i=0; $i -lt 4 -and $id; $i++) {
            $id=(Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Parent -ErrorAction SilentlyContinue).Data
            if ($id -eq 'USB\VID_303A&PID_8238\MP4-0001') { $matched=$true; break }
        }
        if ($matched) {
            Get-Partition -DiskNumber $d.Index -ErrorAction SilentlyContinue | Get-Volume -ErrorAction SilentlyContinue |
                Where-Object { $_.FileSystem -in 'FAT','FAT32' -and $_.DriveLetter } | Select-Object -ExpandProperty DriveLetter
        }
    }; exit 0""")
    return Path(f'{letter}:/') if re.fullmatch('[A-Za-z]', letter) else None


class Board:
    def __init__(self, port):
        self.uart = serial.Serial(port=None, baudrate=115200, timeout=.15)
        self.uart.dtr = self.uart.rts = False
        self.uart.port = port
        self.uart.open()
        time.sleep(.2)  # CH340 line state must settle before the first command
        self.uart.reset_input_buffer()
        self.lines = []
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        buf = bytearray()
        while not self.stop.is_set():
            buf.extend(self.uart.read(self.uart.in_waiting or 1))
            while b'\n' in buf:
                line, _, buf = buf.partition(b'\n')
                self.lines.append(line.decode(errors='replace').strip())

    def wait(self, since, text, timeout=18):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if any(text in line for line in self.lines[since:]):
                return
            time.sleep(.1)
        raise RuntimeError(f'no {text!r} on UART: {self.lines[since:][-12:]}')

    def settings(self, key):
        start = len(self.lines)
        self.uart.write(f'\nMPSET {key}\n'.encode())
        self.uart.flush()
        self.wait(start, f'MPSET {key} ESP_OK')
        return start

    def enter(self):
        self.wait(self.settings('R'), 'card reader mode on')
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            try:
                drive = volume()
            except subprocess.TimeoutExpired:
                drive = None
            if drive:
                return drive
            time.sleep(.5)
        raise RuntimeError('reader has no identified, mounted FAT volume')

    def leave(self, drive):
        if drive != volume():
            raise RuntimeError('drive identity changed during test')
        # Deliberately do NOT eject the Windows volume. The file descriptor was
        # flushed and closed; the settings button must restore HID immediately.
        start = self.settings('R')
        self.wait(start, 'card reader mode off')
        self.wait(start, 'mp_hid: USB attached')
        return start

    def close(self):
        self.stop.set()
        self.thread.join(2)
        self.uart.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', required=True)
    parser.add_argument('--log', type=Path)
    parser.add_argument('--mib', type=int, choices=(1, 4, 8, 16, 32, 64),
                        help='time a sequential write of this many MiB instead of the 32 KiB smoke test')
    args = parser.parse_args()
    name = f'mp-verify-{secrets.token_hex(6)}.bin'
    payload = secrets.token_bytes(args.mib * 1024**2 if args.mib else 32768)
    b = Board(args.port)
    try:
        root = b.enter()
        if args.mib:
            print(next(line for line in b.lines if 'card reader mode on' in line))
        print(f'Writing {root / name}', flush=True)
        start = time.perf_counter()
        with (root / name).open('xb') as f:
            f.write(payload)
            f.flush()
            os.fsync(f.fileno())
        elapsed = time.perf_counter() - start
        b.leave(root)
        time.sleep(1)
        root = b.enter()
        if (root / name).read_bytes() != payload:
            raise RuntimeError('on-card data changed after reconnect')
        (root / name).unlink()
        b.leave(root)
        errors = [line for line in b.lines if re.search(
            r'READ\(10\).*failed|WRITE\(10\).*failed|Write failed|ESP_ERR_(INVALID_CRC|TIMEOUT)|'
            r'touch sample rejected|assert failed|Guru Meditation|panic\(\)', line)]
        if errors:
            raise RuntimeError(errors[:5])
        if args.mib:
            print(f'Write including flush/close: {args.mib} MiB in {elapsed:.3f} s, {args.mib / elapsed:.2f} MiB/s')
        print(f'{len(payload) // 1024} KiB survived direct exit and re-enumeration: {hashlib.sha256(payload).hexdigest()}; HID restored')
    finally:
        b.close()
        if args.log:
            args.log.write_text('\n'.join(b.lines), encoding='utf-8')


if __name__ == '__main__':
    main()
