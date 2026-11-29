#!/usr/bin/env python3
"""ESPP4-A local UART startup acceptance. No credentials, connection or HID input.

A successful command ACK is only queue admission. A pass requires the real BLE
advertising/HID connection state or a completed scan, not the ACK or AP count.
"""
import argparse
from contextlib import contextmanager
from pathlib import Path
import sys
import time


POINTS = {'AIC': 'aic', 'WIFI_IP': 'ip', 'WIFI_START': 'sta', 'SCAN': 'scan',
          'BLE_PORT': 'port', 'BLE_HID': 'hid', 'BLE_TASK': 'task', 'ADV': 'adv'}


def parse_status(line):
    if not line.startswith('MPWL STATUS '):
        return None
    try:
        fields = dict(part.split('=', 1) for part in line[12:].split())
        values = {k: (v if k == 'armed' else int(v)) for k, v in fields.items()}
        needed = {'ble', 'enabled', 'wifi', 'started', 'scanning', 'aps', 'hits', 'armed', 'rev', 'reason', 'ble_err', *POINTS.values()}
        return values if needed <= values.keys() else None
    except ValueError:
        return None


class Radio:
    def __init__(self, uart, log=None, timeout=25):
        self.uart, self.log, self.timeout = uart, log, timeout
        self.tail = bytearray()

    def line(self, deadline):
        while time.monotonic() < deadline:
            if b'\n' in self.tail:
                raw, _, self.tail = self.tail.partition(b'\n')
                line = raw.decode(errors='replace').strip()
                if 'Guru Meditation' in line or 'assert failed:' in line or 'Stack canary watchpoint triggered' in line:
                    raise RuntimeError('target panic: ' + line)
                return line
            data = self.uart.read(min(self.uart.in_waiting or 1, 8192))
            self.tail.extend(data)
            if self.log:
                self.log.write(data)
                self.log.flush()
        raise TimeoutError('no expected UART reply')

    def query(self, cmd, identity=False):
        self.uart.write(('\nMPWL ' + cmd + '\n').encode('ascii'))
        stop = time.monotonic() + (2 if identity else min(self.timeout, 6))
        while True:
            line = self.line(stop)
            if cmd == 'STATUS':
                values = parse_status(line)
                if values is not None:
                    return values
            elif line.startswith('MPWL ACK ' + cmd + ' '):
                err = int(line.rsplit(' ', 1)[1])
                if err:
                    raise RuntimeError(f'{cmd} not accepted: {err}')
                return
            if line.startswith('MPWL ERR '):
                raise RuntimeError(line)

    def identify(self):
        stop = time.monotonic() + self.timeout
        while time.monotonic() < stop:
            try:
                return self.query('STATUS', identity=True)
            except TimeoutError:
                pass
        raise RuntimeError('no compatible wireless HIL firmware on this UART')

    def wait(self, description, predicate, failure=None):
        stop = time.monotonic() + self.timeout
        last = None
        while time.monotonic() < stop:
            last = self.query('STATUS')
            if predicate(last):
                return last
            if failure and failure(last):
                raise RuntimeError(f'{description}: {last}')
            time.sleep(.17)
        raise TimeoutError(f'{description}: last status {last}')

    def action(self, cmd):
        before = self.query('STATUS')
        self.query(cmd)
        if cmd == 'BLE_ON':
            return self.wait(cmd, lambda s: s['enabled'] and s['ble'] in (2, 3),
                             lambda s: s['ble'] == 4 and not s['enabled'])
        if cmd == 'BLE_OFF':
            return self.wait(cmd, lambda s: s['ble'] == 0 and not s['enabled'])
        return self.wait(cmd, lambda s: s['rev'] != before['rev'] and s['wifi'] in (2, 5)
                         and s['started'] and not s['scanning'] and not s['reason'],
                         lambda s: s['rev'] != before['rev'] and not s['scanning'] and s['reason'] != 0)

    def fault(self, point, cmd):
        before = self.query('STATUS')
        self.query('FAIL ' + point)
        self.query(cmd)
        def service_failed(s):
            return ((s['ble'] == 4 and not s['enabled'] and s['ble_err'] != 0) if cmd == 'BLE_ON'
                    else (s['wifi'] == 6 and not s['scanning'] and s['reason'] != 0))
        def failed(s):
            return (s['hits'] == before['hits'] + 1 and s[POINTS[point]] == before[POINTS[point]] + 1
                    and s['armed'] == 'none' and service_failed(s))
        def failed_earlier(s):
            progressed = (s['rev'] != before['rev'] if cmd == 'WIFI_SCAN' else
                          any(s[k] != before[k] for k in POINTS.values()))
            return progressed and service_failed(s) and s['armed'] == point and s['hits'] == before['hits']
        status = self.wait('one-shot ' + point + ' (unconsumed means an earlier stage failed)', failed, failed_earlier)
        print(f'fault {point}: returned to retryable error (hits={status["hits"]})', flush=True)

    def exercise(self, scenario):
        initial = self.identify()
        if initial['aic'] or initial['started'] or initial['port'] or initial['enabled'] or initial['armed'] != 'none':
            raise RuntimeError('scenario needs a freshly booted HIL image; no radio command sent')
        try:
            if scenario == 'error-path':
                # Does not need a working radio: all three attempts fail *before*
                # the vendor call. Report containment/retry, never radio success.
                for cmd in ('BLE_ON', 'WIFI_SCAN', 'BLE_ON'):
                    self.fault('AIC', cmd)
                s = self.query('STATUS')
                if s['hits'] != 3 or s['aic'] != 3 or s['started'] or s['port']:
                    raise RuntimeError('unexpected progression on injected failure: ' + str(s))
                print('error-path: shared failure contained; a second BLE request retried. RF not tested.', flush=True)
                return
            if scenario == 'faults':
                # Each fault advances to the next uncommitted stage. AIC is
                # shared; Wi-Fi registration must not duplicate on retry.
                for p in ('AIC', 'WIFI_IP', 'WIFI_START', 'SCAN'):
                    self.fault(p, 'WIFI_SCAN')
                w = self.action('WIFI_SCAN')
                for p in ('BLE_PORT', 'BLE_HID', 'BLE_TASK', 'ADV'):
                    self.fault(p, 'BLE_ON')
                b = self.action('BLE_ON')
            elif scenario == 'ble-first':
                b = self.action('BLE_ON'); w = self.action('WIFI_SCAN')
            elif scenario == 'wifi-first':
                w = self.action('WIFI_SCAN'); b = self.action('BLE_ON')
            else:  # back-to-back requests on the two independent workers
                self.query('BLE_ON'); self.query('WIFI_SCAN')
                b = w = self.wait('both radios', lambda s: s['enabled'] and s['ble'] in (2, 3)
                                  and s['rev'] != initial['rev'] and s['started'] and not s['scanning']
                                  and s['wifi'] in (2, 5) and not s['reason'],
                                  lambda s: s['ble'] == 4 or s['wifi'] == 6)
            self.action('BLE_OFF'); again = self.action('BLE_ON')
            if again['aic'] != (2 if scenario == 'faults' else 1) or again['hid'] != b['hid'] or again['task'] != b['task']:
                raise RuntimeError('radio/HID host initialized more than once: ' + str(again))
            print(f'{scenario}: BLE state {b["ble"]}, STA scan complete ({w["aps"]} networks); shared init calls={again["aic"]}', flush=True)
        finally:
            self.query('CLEAR')
            self.action('BLE_OFF')


@contextmanager
def connect(args):
    import serial
    with serial.Serial(port=None, baudrate=115200, timeout=.12, write_timeout=2) as uart:
        uart.dtr = uart.rts = False
        uart.port = args.port
        uart.open()
        if args.reset:
            uart.rts = True
            try:
                time.sleep(.15)
                uart.reset_input_buffer()
            finally:
                uart.rts = False
        if args.log:
            args.log.parent.mkdir(parents=True, exist_ok=True)
            with args.log.open('wb') as log:
                yield Radio(uart, log, args.timeout)
        else:
            yield Radio(uart, timeout=args.timeout)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('-p', '--port', required=True)
    p.add_argument('scenario', choices=['status', 'ble-first', 'wifi-first', 'both', 'faults', 'error-path'])
    p.add_argument('--reset', action='store_true', help='pulse EN (do not use while exporting the TF card)')
    p.add_argument('--log', type=Path, help='optional raw UART log; may contain nearby SSIDs')
    p.add_argument('--timeout', type=float, default=30, help='seconds per startup stage')
    args = p.parse_args()
    if args.timeout <= 0: p.error('timeout must be positive')
    with connect(args) as radio:
        if args.scenario == 'status': print(radio.identify())
        else: radio.exercise(args.scenario)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, RuntimeError) as exc:
        sys.exit(str(exc))
