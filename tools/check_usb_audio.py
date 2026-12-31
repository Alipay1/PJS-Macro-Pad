"""Check the linked USB layouts and replay synthetic I2S bursts through TinyUSB."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from elftools.elf.elffile import ELFFile

ROOT = Path(__file__).resolve().parents[1]
TUSB = ROOT / 'managed_components/espressif__tinyusb/src'
HID = ROOT / 'components/macropad_hid'


def descriptors(elf):
    table = elf.get_section_by_name('.symtab')

    def read(name):
        symbol, = table.get_symbol_by_name(name)
        section = elf.get_section(symbol['st_shndx'])
        offset = symbol['st_value'] - section['sh_addr']
        return section.data()[offset:offset + symbol['st_size']]

    # Include the HID report length from this build (the key-capture build
    # adds a vendor collection). Pin all non-audio interfaces and endpoints.
    report_len = len(read('hid_report_descriptor'))
    hid = bytes.fromhex('09 04 00 00 01 03 00 00 04 09 21 11 01 00 01 22')
    hid += report_len.to_bytes(2, 'little') + bytes.fromhex('07 05 81 03 10 00 01')
    for reader in (False, True):
        device = read('reader_device_descriptor' if reader else 'device_descriptor')
        assert device[7:12] == bytes((64, 0x3a, 0x30, 0x38 if reader else 0x37, 0x82))
        ac = 2 if reader else 1
        for speed in ('fs', 'hs'):
            name = ('reader' if reader else 'configuration') + '_' + speed
            data = read(name + '_descriptor')
            assert data[:2] == b'\x09\x02' and int.from_bytes(data[2:4], 'little') == len(data), name
            assert data[4] == ac + 2, name
            prefix = hid
            if reader:
                size = (512 if speed == 'hs' else 64).to_bytes(2, 'little')
                prefix += bytes.fromhex('09 04 01 00 02 08 06 50 06')
                for ep in (0x01, 0x82):
                    prefix += bytes((7, 5, ep, 2)) + size + b'\0'
            prefix += bytes((8, 11, ac, 2, 1, 0, 0x20, 0))  # UAC2 IAD
            assert data[9:].startswith(prefix), name
            audio = data[9 + len(prefix):]
            # Two AS alternates: idle, then a single 16-bit mono PCM input.
            stream = bytes((9, 4, ac + 1, 0, 0, 1, 2, 0x20, 0, 9, 4, ac + 1, 1, 1, 1, 2, 0x20, 0))
            stream += bytes.fromhex('10 24 01 03 00 01 01 00 00 00 01 00 00 00 00 00 06 24 02 01 02 10')
            stream += bytes((7, 5, 0x83, 5, 98 if speed == 'fs' else 14, 0, 1))
            assert stream in audio, name
            yield f'static const uint8_t {name}[] = {{{",".join(map(str, audio))}}};'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build')
    parser.add_argument('--cc', default='gcc', help='Native GCC or Clang, not the ESP cross compiler')
    args = parser.parse_args()
    # Reuse the actual FIFO and flow-control settings, not test-only sizes.
    commands = json.loads((args.build / 'compile_commands.json').read_text(encoding='utf-8'))
    flags = {Path(c['file']).name: sorted(re.findall(r'-DCFG_TUD_AUDIO\w*=\d+', c['command']))
             for c in commands if Path(c['file']).name in ('mp_usb_audio.c', 'audio_device.c')}
    assert flags['mp_usb_audio.c'] == flags['audio_device.c'] and flags['audio_device.c']
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        with (args.build / 'pjs_macro_pad.elf').open('rb') as f:
            (tmp / 'mic_descriptors.h').write_text('\n'.join(descriptors(ELFFile(f))), encoding='ascii')
        (tmp / 'tusb_config.h').write_text(
            '#define CFG_TUSB_MCU OPT_MCU_NONE\n#define TUP_DCD_ENDPOINT_MAX 8\n'
            '#define CFG_TUD_ENABLED 1\n#define CFG_TUD_MAX_SPEED OPT_MODE_HIGH_SPEED\n', encoding='ascii')
        exe = tmp / ('usb_audio.exe' if os.name == 'nt' else 'usb_audio')
        options = ['-lm'] if os.name != 'nt' else []
        if os.name == 'nt' and 'clang' in Path(args.cc).name.lower():
            options += ['-fgnuc-version=4.2.1', '-mno-ms-bitfields']
        subprocess.run([args.cc, '-std=gnu11', *flags['audio_device.c'], f'-I{tmp}', f'-I{TUSB}',
                        f'-I{HID / "include"}', ROOT / 'tests/host/test_usb_audio.c', HID / 'mp_usb_audio.c',
                        TUSB / 'class/audio/audio_device.c', TUSB / 'common/tusb_fifo.c', *options, '-o', exe],
                       check=True, cwd=tmp)
        subprocess.run([exe], check=True, cwd=tmp)


if __name__ == '__main__':
    main()
