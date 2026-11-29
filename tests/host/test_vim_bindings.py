"""Exercise the shipped bindings in real Vim without a GUI or a user's vimrc."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import yaml

ROOT = Path(__file__).resolve().parents[2]
GIT_VIM = Path(os.environ.get('ProgramFiles', '')) / 'Git/usr/bin/vim.exe'
VIM = shutil.which('vim') or (str(GIT_VIM) if os.name == 'nt' and GIT_VIM.is_file() else None)


class VimBindings(unittest.TestCase):
    @unittest.skipUnless(VIM, 'Vim is not installed')
    def test_first_column_and_block_selection(self):
        pages = yaml.safe_load((ROOT / 'examples/software-deck/macropad.yaml').read_bytes())['pages']
        keys = {tuple(k['at']): k['action'] for k in next(p for p in pages if p['id'] == 'vim-mode')['keys']}
        typed, down = '', set()
        for step in keys[0, 3]['sequence']:
            edge, key = next(iter(step.items()))
            if edge == 'up': down.remove(key)
            else:
                self.assertNotIn(key, down)
                down.add(key)
                if key != 'LEFT_SHIFT':
                    self.assertRegex(key, '^[A-Z]$')
                    typed += key if 'LEFT_SHIFT' in down else key.lower()
        self.assertFalse(down)
        ctrl, letter = keys[1, 4]['tap']
        self.assertEqual(ctrl, 'LEFT_CTRL')
        self.assertRegex(letter, '^[A-Z]$')

        with tempfile.TemporaryDirectory() as tmp:
            lines = ['set nocompatible', "call setline(1, '    alpha')", 'call cursor(1,7)',
                     f'execute "normal! {typed}X\\<Esc>"', "call assert_equal('X    alpha', getline(1))"]
            for setup in ['', 'source $VIMRUNTIME/mswin.vim']:
                lines += [setup, 'set selection=inclusive', "call setline(1,['abc','def'])", 'call cursor(1,2)',
                          f'execute "normal \\<C-{letter}>jy"', 'call assert_equal("\\<C-V>1", getregtype())',
                          '''call assert_equal(['b','e'], getreg('"',1,1))''']
            lines += ["call writefile(v:errors, 'errors.txt')", 'if !empty(v:errors) | cquit! | endif', 'qa!']
            Path(tmp, 'check.vim').write_bytes(('\n'.join(lines) + '\n').encode('ascii'))
            run = subprocess.run([VIM, '-Nu', 'NONE', '-i', 'NONE', '-n', '-es', '-S', 'check.vim'],
                                 cwd=tmp, capture_output=True, timeout=12)
            result = Path(tmp, 'errors.txt')
            self.assertEqual(run.returncode, 0, result.read_text() if result.exists() else run.stderr)
