#!/usr/bin/env python3
"""Capture one ESPP4-A boot. Passive by default; --en-ms pulses EN, not the supply."""
import argparse
from pathlib import Path
import re
import sys
import time


def summarize(raw):
    # Never combine the touch result of one boot with the card result of another.
    text = re.split(r'(?m)(?=^(?:ESP-ROM:|rst:0x[0-9a-fA-F]+))',
                    raw.decode('utf-8', errors='replace'))[-1]

    def match(pattern):
        m = re.search(pattern, text, re.MULTILINE)
        return m[1].strip() if m else None

    profiles = re.findall(r'mp_card: TF ((?:SDMMC|SDSPI) \d+-bit \d+ kHz: \w+)', text)
    return {
        'ROM': match(r'^(rst:.*)'),
        'splash submit + backlight (boot ms)': match(r'I \((\d+)\) macropad: boot splash submitted, backlight on'),
        'splash submit + backlight (app ms)': match(r'macropad: boot splash submitted, backlight on, app \+(\d+) ms'),
        'first keyboard frame (boot ms)': match(r'I \((\d+)\) mp_display: first keyboard frame submitted'),
        'TP_RST': match(r'mp_input: (TP_RST GPIO\d+ pad.*)'),
        'TF pads': match(r'mp_card: (TF gate GPIO\d+ off=.*|TF powered, idle pads: .*)'),
        'TF attempts': ' -> '.join(profiles) or None,
        'touch': match(r'ST7123: Firmware version: (.*)') or match(r'mp_input: (touch probe .*|touch controller did not answer[^\r\n]*)'),
        'config source': match(r'macropad: config: [^\r\n]*from (sdcard|flash)\b') or
                         ('firmware' if 'macropad: using firmware pages' in text else None),
        'card error': match(r'card config unavailable: ([^;\r\n]+)'),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('-p', '--port', required=True)
    ap.add_argument('-o', '--output', required=True, type=Path, help='raw UART log')
    ap.add_argument('--seconds', type=float, default=16, help='capture duration once opened')
    ap.add_argument('--wait-port', type=float, default=0, help='seconds to wait for a disconnected board')
    ap.add_argument('--en-ms', type=int, help='CH340 RTS pulse length; close any MSC volume first')
    args = ap.parse_args()
    if args.seconds <= 0 or args.wait_port < 0 or (args.en_ms is not None and args.en_ms <= 0):
        ap.error('invalid duration')
    import serial
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.dtr = uart.rts = False
        uart.port = args.port
        deadline = time.monotonic() + args.wait_port
        while True:
            try:
                uart.open()
                break
            except serial.SerialException:
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.2)
        if args.en_ms is not None:
            uart.rts = True  # DTR stays deasserted: GPIO35 remains in normal boot mode
            try:
                time.sleep(args.en_ms / 1000.0)
                uart.reset_input_buffer()
            finally:
                uart.rts = False
        data = bytearray()
        deadline = time.monotonic() + args.seconds
        while time.monotonic() < deadline:
            data += uart.read(min(8192, uart.in_waiting or 1))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    result = summarize(data)
    for key, value in result.items():
        if value is not None:
            print(f'{key}: {value}')
    print(f'{len(data)} bytes -> {args.output}')
    if result['config source'] is None:
        print('No complete configuration-load record; this is not a boot verdict.', file=sys.stderr)
        return 2
    return 0  # capture completed; flash fallback is an observation, not an SD pass


if __name__ == '__main__':
    sys.exit(main())
