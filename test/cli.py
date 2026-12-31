"""Black-box CLI contract. Run python3 test/cli.py after make -C src zoib.
No pedal, JACK server or emulator: a regular file records panel MIDI bytes.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ZOIB = Path(__file__).resolve().parents[1] / 'out/zoib'


class Commands(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.device = Path(tmp.name) / 'midi'

    def cli(self, *args, status=0):
        p = subprocess.run([ZOIB, *args], env=dict(os.environ, ZOIB_DEV=str(self.device)),
                           stdin=subprocess.DEVNULL, capture_output=True, timeout=3)
        self.assertEqual(p.returncode, status, (args, p.stdout, p.stderr))
        return p

    def help(self, *args):
        p = self.cli(*args)
        self.assertFalse(p.stderr, args)
        self.assertTrue(p.stdout, args)
        self.assertNotIn(b'\n\n\n', p.stdout, args)
        return p.stdout

    def test_help_paths(self):
        all_commands = self.help('help', '--all')
        self.assertEqual(self.help('--help-all'), all_commands)
        self.assertEqual(self.help('help', '-a'), all_commands)
        paths = {()}
        for line in all_commands.decode().splitlines():
            if line.startswith('usage: zoib '):
                words = line.split()[2:]
                paths.add((words[0],))
                if len(words) > 1 and words[1].isalpha():
                    paths.add(tuple(words[:2]))
        self.assertIn(('panel', 'display'), paths)
        for path in sorted(paths):
            with self.subTest(path=path):
                expected = self.help('help', *path)
                for flag in ('help', '-h', '--help'):
                    self.assertEqual(self.help(*path, flag), expected)
                if len(path) == 2:
                    self.assertEqual(self.help(path[0], 'help', path[1]), expected)
        for group in ('panel', 'midi', 'sd', 'nam', 'ir', 'live'):
            self.assertEqual(self.help(group), self.help(group, '-h'))
        self.assertEqual(self.help('patch', 'help', 'connect'), self.help('help', 'patch', 'connect'))
        self.assertEqual(self.help('patch', 'help', 'oscillator', 'fm-in=on'),
                         self.help('help', 'patch', 'oscillator', 'fm-in=on'))

    def test_offline_patch_reference(self):
        for name, code, cells in [('IR-Room', '265', 3), ('NAM', '270', 2)]:
            help_text = self.help('help', 'patch', name)
            self.assertEqual(help_text, self.help('help', 'patch', code))
            self.assertIn(f'footprint {cells}\n'.encode(), help_text)
        invalid = self.cli('help', 'patch', '4', '0=31', '1=7', status=2)
        self.assertIn(b'incompatible module options', invalid.stderr)
        self.assertFalse(invalid.stdout)
        self.assertFalse(self.device.exists())

    def test_error_precedence(self):
        self.assertIn(b'unknown or misplaced option: --all',
                      self.cli('--help-all', '--all', status=2).stderr)
        self.assertEqual(self.cli('--help-all', 'help', 'live', 'list', status=2).stderr,
                         self.help('live', 'list', '-h'))
        self.assertEqual(self.cli('midi', 'list', '3', 'help', status=2).stderr,
                         self.help('midi', 'list', '-h'))

    def test_command_registration(self):
        # A family missing from the root registry would also be missing from
        # both --all and the manual. Compare against an independent inventory.
        source = ZOIB.parents[1] / 'src/host/zoib'
        families = {p.stem[4:] for p in source.glob('cmd_*.cc')}
        public = {line.split()[2] for line in self.help('help', '--all').decode().splitlines()
                  if line.startswith('usage: zoib ')}
        self.assertEqual(families, public | {'help', 'manual'})

    def test_help_scope(self):
        display = self.help('panel', 'display', '-h')
        for word in (b'--format', b'braille', b'snapshot', b'default', b'y4m', b'stream', b'10 fps'):
            self.assertIn(word, display)
        for verb in ('display', 'state', 'turn', 'stomp', 'bypass'):
            self.assertNotIn(b'keys:', self.help('panel', verb, '-h'))
        for verb in ('press', 'up', 'down'):
            self.assertIn(b'keys:', self.help('panel', verb, '-h'))
        self.assertTrue(self.help('reset', '-h').startswith(b'usage: zoib reset [options]\n'))

    def test_option_layout(self):
        listing = self.help('help', '--all')
        for line in listing.splitlines():
            if line.startswith(b'usage:'):
                self.assertIn(b' [options]', line)
                self.assertNotIn(b'--', line)
        display = self.help('panel', 'display', '-h')
        self.assertEqual(display.splitlines()[0], b'usage: zoib panel display [options]')
        self.assertIn(b"Options for the command 'panel display':", display)
        self.assertLess(display.index(b'--format'), display.index(b'Global options:'))
        self.assertEqual(display.count(b'--format'), 1)
        live = self.help('help', 'live', 'run')
        self.assertEqual(live.splitlines()[0], b'usage: zoib live run [options] <fid>')
        for output in (display, live, listing, self.help('help')):
            self.assertEqual(output.count(b'Global options:'), 1)
            self.assertEqual(output.count(b'--channel='), 1)
            self.assertIn(b'--help', output)
        for flag in (b'--format=', b'--backend=', b'--name=', b'--option=', b'--knob=', b'--all '):
            self.assertEqual(listing.count(flag), 1)
        self.assertNotIn(b'--format', live)
        self.assertNotIn(b'--backend', display)

    def test_short_options(self):
        self.assertEqual(self.help('panel', 'display', '-f', 'y4m', '-h'),
                         self.help('panel', 'display', '--format=y4m', '--help'))
        self.assertEqual(self.help('live', 'run', '-b', 'jack', '-n', 'test', '-o', '0=1',
                                   '--option=0=2', '2', '-k', '1=2', '--knob=1=3', '-h'),
                         self.help('live', 'run', '-h'))
        for line in ('panel -f y4m display', 'panel display -f', 'panel display -f bogus',
                     'panel display -fy4m', 'panel display -f y4m --format braille',
                     'live run -b jack --backend jack 2', 'live run -k 1=65536 2',
                     'live run -n a --name=b 2', 'panel turn -c 1 --channel 2 3',
                     'sd ls -t 1', 'ping -d a --dev b'):
            with self.subTest(line=line):
                self.assertIn(b'usage: zoib', self.cli(*line.split(), status=2).stderr)
        capture = self.device.with_name('short')
        capture.touch()
        self.cli('-d', capture, 'panel', '-c', '2', 'turn', '-3', '-t', '0.5')
        self.assertEqual(capture.read_bytes(), bytes([0xb1, 63, 61]))

    def test_manual(self):
        manual = self.help('manual')
        listing = self.help('help', '--all')
        self.assertNotIn(b'zoib manual', listing + manual)
        for line in listing.splitlines():
            if line.startswith(b'usage: '):
                self.assertEqual(manual.count(b'`' + line[7:] + b'`'), 1, line)
        shell = self.help('patch', '--help')
        for verb in (b'get [options] <file>', b'put [options] <file>'):
            self.assertIn(verb.split()[0], shell)
            self.assertIn(b'`zoib patch ' + verb + b'`', manual)
        self.assertIn(b'zoib help patch commands', shell)
        self.assertLess(manual.index(b'zoib panel display'), manual.index(b'keys:'))
        self.assertEqual(manual.count(b'keys:'), 1)
        editor = self.help('help', 'patch', 'commands')
        self.assertIn(b'connect SOURCE TARGET', editor)
        for text in (manual, shell, listing):
            self.assertNotIn(b'session commands', text.lower())
            self.assertNotIn(b'--if-revision', text)
            self.assertNotIn(b'connect SOURCE TARGET', text)
            self.assertNotIn(b'audio start', text)
        self.assertIn(b'`-f, --format y4m`: stream, 10 fps', manual)
        self.assertIn(b'`-c, --channel <n>`: Panel MIDI channel, 1..16 (default: 1)', manual)
        self.assertIn(b'`-o, --option <index>=<n>`: Module option (repeatable)', manual)

    def test_manual_refresh(self):
        page = self.device.with_name('zoib.md')
        tool = ZOIB.parents[1] / 'src/build/manual.py'
        command = [sys.executable, tool, ZOIB, page]
        source = (ZOIB.parents[1] / 'doc/zoib.md').read_bytes()
        page.write_bytes(source)
        subprocess.run(command, check=True)
        self.assertEqual(page.read_bytes(), source, 'run make -C src manual')

        prefix = b'prologue\n<!-- BEGIN zoib manual -->\n'
        suffix = b'<!-- END zoib manual -->\nepilogue\n'
        page.write_bytes(prefix + b'stale\n' + suffix)
        subprocess.run(command, check=True)
        self.assertEqual(page.read_bytes(), prefix + b'\n' + self.help('manual') + b'\n' + suffix)
        before = page.stat()
        subprocess.run(command, check=True)
        self.assertTrue(os.path.samestat(before, page.stat()))
        for invalid in (prefix, prefix + prefix + suffix, suffix + prefix):
            page.write_bytes(invalid)
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(page.read_bytes(), invalid)

    def test_invalid_is_offline(self):
        for line in ('panel y4m', 'panel display y4m', 'panel display --format',
                     'panel display --format=jpg', 'panel display --format y4m --format=braille',
                     'panel --format braille display', 'panel state --format y4m',
                     'panel display --for y4m', 'panel turn -65', 'panel turn 64',
                     'panel press shift shift', 'panel press push encoder', 'panel down 40',
                     'panel bypass what', 'panel stomp center', 'panel turn -- -h',
                     'ping -vh', 'ping -v --verbose', '--dev nowhere ping --dev nowhere',
                     'ping --tries=0', '--channel 1 panel state --channel=2',
                     'ping --timeout=nan', 'sd ls --timeout 1', 'sd stat bad*name',
                     'sd put some/file bad*name', 'sd get name', 'midi list what',
                     'help status junk', 'help panel unknown', 'help patch get junk',
                     'nam compile in.nam invalid', 'live list extra', 'live run 2 --knob 1=65536',
                     'live run 2 --na foo', 'live run --backend fake 2', 'live run 2 --name a --name b'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=2)
                self.assertFalse(p.stdout)
                self.assertIn(b'usage: zoib', p.stderr)
                self.assertNotIn(bytes(self.device), p.stderr)
                self.assertLessEqual(p.stderr.count(b'error:'), 1)

    def test_operand_contract_before_transport(self):
        for line in ('install', 'patch put', 'patch get a b', 'sd put name x y',
                     'sd put dir/bad*name', 'sd stat file --timeout .501',
                     'sd get name file --timeout .501', 'sd put f --timeout .501',
                     'panel press', 'panel up 1 2', 'panel down', 'panel stomp left right',
                     'live run -1', 'live run 1 2', 'midi list raw jack', 'nam compile in',
                     'metrics a b'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=2)
                self.assertIn(b'usage: zoib', p.stderr)
                self.assertNotIn(bytes(self.device), p.stderr)
        for line in ('sd put dir/file.zna', 'sd put dir/too_long_name file.zna',
                     'sd stat name', 'patch', 'patch put file', 'install a b',
                     'metrics', 'metrics sram.'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=1)
                self.assertIn(bytes(self.device), p.stderr)
                self.assertNotIn(b'usage:', p.stderr)

    def test_typed_panel_operands(self):
        for line, expected in [('down shift', [61, 43]), ('up push', [62, 127]),
                               ('stomp middle', [61, 125, 62, 125]),
                               ('bypass toggle', [60, 64]), ('bypass engage', [60, 127]),
                               ('bypass bypass', [60, 0])]:
            with self.subTest(line=line):
                self.device.write_bytes(b'')
                self.cli('panel', *line.split())
                packets = b''.join(bytes([0xb0, cc, value]) for cc, value in zip(expected[::2], expected[1::2]))
                self.assertEqual(self.device.read_bytes(), packets)

    def test_order_and_repeatable_options(self):
        expected = self.help('panel', 'display', '-h')
        self.assertEqual(self.help('panel', '-v', 'display', '--format=y4m', '--dev=here', '-h'), expected)
        self.assertEqual(self.help('live', 'run', '--option=0=1', '2', '--knob', '1=2',
                                   '--option', '0=2', '-v', '--knob=1=3', '--help'),
                         self.help('live', 'run', '-h'))
        capture = self.device.with_name('capture')
        for line in ('-v --channel=2 panel turn -3', 'panel --channel 2 turn -v -3',
                     'panel turn -3 --channel 2 -v', 'panel turn -v --channel=2 -- -3'):
            capture.write_bytes(b'')
            p = self.cli('--dev', capture, *line.split())
            self.assertEqual(capture.read_bytes(), bytes([0xb1, 63, 61]))
            self.assertEqual(p.stderr, b'> b1 3f 3d\n')
            self.assertFalse(p.stdout)
        capture.write_bytes(b'')
        self.cli('panel', 'press', 'shift', '--dev', capture, '3', '--channel', '16')
        self.assertEqual(capture.read_bytes(), bytes([0xbf, 61, 43, 0xbf, 61, 3, 0xbf, 62, 3, 0xbf, 62, 43]))

    def test_diagnostics_and_literals(self):
        for args in (('-v', 'ping'), ('ping', '-v'), ('patch', 'get', '--', '--help'),
                     ('patch', 'get', '--', 'help'), ('panel', 'turn', '--', '-3')):
            p = self.cli(*args, status=1)
            self.assertFalse(p.stdout)
            self.assertEqual(len(p.stderr.splitlines()), 1)
            self.assertIn(bytes(self.device), p.stderr)
        self.device.touch()
        p = self.cli('ping', status=1)
        self.assertEqual(len(p.stderr.splitlines()), 1)
        self.assertIn(b'MIDI read', p.stderr)


if __name__ == '__main__':
    unittest.main()
