import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from wireless_smoke import POINTS, Radio, parse_status


class Uart:
    def __init__(self, replies):
        self.replies = iter(replies)
        self.data = b''
        self.writes = []
    @property
    def in_waiting(self): return len(self.data)
    def write(self, data):
        self.writes.append(data)
        self.data += next(self.replies)
    def read(self, size):
        size = min(size, 11)  # fragment every logical line
        data, self.data = self.data[:size], self.data[size:]
        return data


def frame(**updates):
    data = {key: 0 for key in ('ble', 'enabled', 'wifi', 'started', 'scanning', 'aps', 'hits',
                              'rev', 'reason', 'ble_err', *POINTS.values())}
    data.update(armed='none'); data.update(updates)
    return ('MPWL STATUS ' + ' '.join(f'{k}={v}' for k,v in data.items()) + '\r\n').encode()


class WirelessSmoke(unittest.TestCase):
    def test_requires_hil_status_and_does_not_trust_partial_frames(self):
        self.assertIsNone(parse_status('other firmware'))
        self.assertIsNone(parse_status('MPWL STATUS ble=2 wifi=2'))
        self.assertIsNone(parse_status(frame().decode().replace('rev=0', 'rev=x')))
        u = Uart([b'logs\n' + frame()]); self.assertEqual(Radio(u).identify()['armed'], 'none')
        self.assertEqual(u.writes, [b'\nMPWL STATUS\n'])

    def test_scan_needs_new_revision_and_completion_not_ack_or_ap_count(self):
        u = Uart([frame(wifi=2, started=1, rev=8), b'MPWL ACK WIFI_SCAN 0\r\n',
                  frame(wifi=2, started=1, rev=8), frame(wifi=3, started=1, scanning=1,rev=9),
                  frame(wifi=2, started=1, rev=10)])
        self.assertEqual(Radio(u).action('WIFI_SCAN')['aps'], 0)
        self.assertEqual(len(u.writes), 5)

    def test_ble_failure_is_not_success_and_failed_queue_is_reported(self):
        with self.assertRaises(RuntimeError):
            Radio(Uart([frame(), b'MPWL ACK BLE_ON 0\n',frame(ble=4,ble_err=-1)])).action('BLE_ON')
        with self.assertRaises(RuntimeError):
            Radio(Uart([b'MPWL ACK BLE_ON 263\n'])).query('BLE_ON')
        with self.assertRaises(RuntimeError):
            Radio(Uart([b'assert failed: in firmware\n'])).query('STATUS')

    def test_one_shot_needs_both_consumption_and_service_failure(self):
        u=Uart([frame(),b'MPWL ACK FAIL AIC 0\n',b'MPWL ACK BLE_ON 0\n',
                frame(ble=4,armed='AIC',ble_err=-1),frame(ble=4,hits=1,aic=1,ble_err=-1)])
        Radio(u).fault('AIC','BLE_ON')
        self.assertEqual(len(u.writes),5)

    def test_native_failure_before_injection_is_not_a_test_pass(self):
        u=Uart([frame(),b'MPWL ACK FAIL WIFI_IP 0\n',b'MPWL ACK WIFI_SCAN 0\n',
                frame(wifi=6,rev=2,aic=1,armed='WIFI_IP',reason=-1)])
        with self.assertRaisesRegex(RuntimeError, 'unconsumed'):
            Radio(u).fault('WIFI_IP','WIFI_SCAN')

    def test_reject_warm_test_start_without_any_mutation(self):
        u=Uart([frame(aic=1,started=1)])
        with self.assertRaises(RuntimeError): Radio(u).exercise('faults')
        self.assertEqual(u.writes,[b'\nMPWL STATUS\n'])
