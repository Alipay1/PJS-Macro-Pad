import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from boot_probe import summarize


class BootProbe(unittest.TestCase):
    def test_real_probes_not_synthetic_frames(self):
        good = (b'ESP-ROM:p4\r\nrst:0x1 (POWERON),boot:0x20f (SPI_FAST_FLASH_BOOT)\r\n'
                b'I (0) mp_card: TF gate GPIO4 off=0 on=0 (expected 1/0); idle pads: CMD=1 D0=1 D3=1 CD=0\r\n'
                b'I (1) ST7123: Firmware version: 2(1.73.1.6), Max.X: 480, Max.Y: 854, Max.Touchs: 5\r\n'
                b'I (2) macropad: config: 45 pages, 445 buttons, rotation 90, from sdcard\r\n')
        summary = summarize(good)
        self.assertIn('Max.Touchs: 5', summary['touch'])
        self.assertIn('0x20f', summary['ROM'])
        self.assertIn('off=0 on=0', summary['TF pads'])
        self.assertEqual(summary['config source'], 'sdcard')
        bad = good + (b'ESP-ROM:p4\r\nW (3) mp_input: touch probe 0x55: ESP_ERR_NOT_FOUND, SCL=1 SDA=1\r\n'
                      b'W (4) mp_config: card config unavailable: ESP_ERR_INVALID_SIZE; trying flash\r\n'
                      b'I (5) macropad: config: 45 pages, 445 buttons, rotation 90, from flash\r\n')
        summary = summarize(bad)
        self.assertNotIn('Max.Touchs', summary['touch'])
        self.assertEqual(summary['config source'], 'flash')
        self.assertEqual(summary['card error'], 'ESP_ERR_INVALID_SIZE')
        incomplete = summarize(good + b'ESP-ROM:p4\r\nI (6) macropad: touches 5/1, touch bus errors 0\r\n')
        self.assertIsNone(incomplete['touch'])
        self.assertIsNone(incomplete['config source'])
        reset_only = summarize(good + b'rst:0xc (SW_CPU_RESET),boot:0xf\r\n')
        self.assertIsNone(reset_only['touch'])
        self.assertIsNone(reset_only['config source'])

    def test_recovery_profiles_belong_to_the_current_boot(self):
        first = b'I (10) mp_card: TF SDMMC 4-bit 10000 kHz: ESP_OK\r\n'
        last = (b'rst:0x1 (POWERON)\r\n'
                b'I (40) mp_card: TF SDMMC 1-bit 5000 kHz: ESP_ERR_TIMEOUT\r\n'
                b'I (80) mp_card: TF SDSPI 1-bit 20000 kHz: ESP_OK\r\n')
        record = summarize(first + last)
        self.assertEqual(record['TF attempts'],
                         'SDMMC 1-bit 5000 kHz: ESP_ERR_TIMEOUT -> SDSPI 1-bit 20000 kHz: ESP_OK')
        self.assertIsNone(record['config source'])  # A good probe alone is not a loaded profile.

    def test_builtin_fallback_is_not_a_card_mount(self):
        self.assertEqual(summarize(b'W (6) macropad: using firmware pages (...)')['config source'], 'firmware')

    def test_boot_frame_timing_resets_with_the_board(self):
        data = (b'ESP-ROM:esp32p4\r\n'
                b'I (2300) macropad: boot splash submitted, backlight on, app +700 ms\r\n'
                b'I (4301) mp_display: first keyboard frame submitted\r\n')
        sample = summarize(data)
        self.assertEqual(sample['splash submit + backlight (boot ms)'], '2300')
        self.assertEqual(sample['splash submit + backlight (app ms)'], '700')
        self.assertEqual(sample['first keyboard frame (boot ms)'], '4301')
        sample = summarize(data + b'ESP-ROM:esp32p4\r\nI (2500) macropad: boot splash submitted, backlight on, app +702 ms\r\n')
        self.assertIsNone(sample['first keyboard frame (boot ms)'])
        self.assertEqual(sample['splash submit + backlight (app ms)'], '702')
