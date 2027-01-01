"""Black-box CLI contract. Run python3 test/cli.py after make -C src zoib.
No pedal, JACK server or emulator: a regular file records panel MIDI bytes.
"""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib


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

    def synopses(self):
        for line in self.help('manual').splitlines():
            if line.startswith(b'* `zoib '):
                yield line.split(b'`')[1].removeprefix(b'zoib ')

    def command_paths(self):
        return {tuple(s.decode().partition(' [options]')[0].split()) for s in self.synopses()}

    def test_command_index(self):
        listing = self.help('help', '--all')
        self.assertEqual(self.help('--help-all'), listing)
        self.assertEqual(self.help('help', '-a'), listing)
        self.assertIn(b'zoib help <command>', listing)
        self.assertIn(b'\nCommands:\n', listing)
        self.assertIn(b'\n\nDeveloper commands:\n  live list ', listing)
        self.assertIn(b'\n\n  pkg info <file> ', listing)
        for text in (b'usage:', b'Arguments:', b'Options:', b'options:', b'--'):
            self.assertNotIn(text, listing)
        rows = []
        columns = set()
        for line in listing.splitlines():
            self.assertLessEqual(len(line), 80, line)
            if line.startswith(b'  '):
                syntax, _, brief = line.strip().partition(b'  ')
                self.assertTrue(brief.strip(), line)
                columns.add(len(line) - len(brief.lstrip()))
                rows.append(syntax)
        self.assertEqual(len(columns), 1)
        self.assertEqual(rows, [s.replace(b' [options]', b'') for s in self.synopses()])

    def test_command_names(self):
        root = self.help('help')
        self.assertIn(b'\nHelp options:\n', root)
        manual = self.help('manual')
        for line in root.split(b'\n\n')[0].splitlines():
            self.assertIn(b'    ' + line[7:] + b'\n', manual)
        index = self.help('help', '-a').splitlines()
        groups = {path[0] for path in self.command_paths() if len(path) == 2}
        for group in sorted(groups | {''}):
            with self.subTest(group=group):
                output = self.help('help', group) if group else root
                self.assertNotIn(b'subcommand', output.lower())
                prefix = b'zoib ' + (group.encode() + b' ' if group else b'')
                self.assertIn(prefix + b'<command> [options] [<argument>...]', output)
                rows = output.split(b'\nCommands:\n')[1].split(b'\n\n')[0].splitlines()
                if group:
                    self.assertEqual(rows, [line for line in index
                                            if line.strip().partition(b'  ')[0].startswith(group.encode() + b' ')])
                for row in rows:
                    name, _, brief = row.strip().partition(b'  ')
                    self.assertTrue(name and brief.strip(), row)
                    self.assertFalse(brief.lstrip().startswith(b':'), row)
        for command in ('bogus', 'pkg bogus'):
            error = self.cli(*command.split(), status=2).stderr
            self.assertEqual(error.splitlines()[0], f"error: unknown command '{command}'".encode())

    def test_help_paths(self):
        commands = self.command_paths()
        paths = commands | {path[:1] for path in commands} | {()}
        self.assertIn(('panel', 'display'), paths)
        self.assertIn(('pkg', 'load'), paths)
        self.assertIn(('pkg', 'info'), paths)
        for path in sorted(paths):
            with self.subTest(path=path):
                expected = self.help('help', *path)
                self.assertLessEqual(max(map(len, expected.splitlines())), 80)
                self.assertEqual(expected.count(b'Global options:'), 1)
                for flag in ('help', '-h', '--help'):
                    self.assertEqual(self.help(*path, flag), expected)
                if len(path) == 2:
                    self.assertEqual(self.help(path[0], 'help', path[1]), expected)
                if path not in commands:
                    self.assertEqual(self.help(*path), expected)
        self.assertEqual(self.help('patch', 'help', 'connect'), self.help('help', 'patch', 'connect'))
        self.assertEqual(self.help('patch', 'help', 'oscillator', 'fm-in=on'),
                         self.help('help', 'patch', 'oscillator', 'fm-in=on'))

    def test_package_terminology(self):
        load = self.help('help', 'pkg', 'load')
        session = self.help('help', 'patch', 'session')
        self.assertIn(b'RAM', load)
        self.assertIn(b'/ZOIB', load)
        for output in (load, session, self.help('help', '-a'), self.help('manual')):
            self.assertNotIn(b'install', output.lower())

    def test_offline_pkg_info(self):
        # A local ZPK v4 fixture; CLI tests do not require a pedal build.
        path = self.device.with_name('local.zpk')
        build = bytes(range(16))
        data = bytearray(struct.pack('<4I16s4I8sI2H', 0x024b505a, 4, 0, 32, build,
                                     0, 2, 1, 0, b'TEST', 3, 1, 1))
        data += struct.pack('<8s4I', b'service', 0xffffffff, 0xffffffff, 0, 0)
        data += struct.pack('<8sHH8sHH', b'EXPORTED', 2, 1, b'NEEDED', 5, 3)
        data += struct.pack('<9I', 1, 0, 24, 2, 24, 8, 1, 24, 0) + bytes(28)
        struct.pack_into('<I', data, 8, len(data))
        checksum = zlib.adler32(data[:32] + data[36:])
        struct.pack_into('<I', data, 32, checksum)
        path.write_bytes(data)
        output = self.help('pkg', 'info', path).decode().splitlines()
        self.assertEqual([line.split() for line in output], [
            ['name', 'TEST'], ['kind', 'service'], ['file', str(len(data)), 'bytes'],
            ['RAM', '32', 'bytes'], ['CRC32', f'{zlib.crc32(data):08x}'],
            ['Adler32', f'{checksum:08x}'], ['resident', build.hex()], ['fixups', '1'], ['hooks', '0'],
            ['provides', 'EXPORTED', 'v2', '(1', 'slot)'], ['requires', 'NEEDED', 'v5', '(3', 'slots)']])
        data[-1] ^= 1
        path.write_bytes(data)
        bad = self.cli('pkg', 'info', path, status=5)
        self.assertFalse(bad.stdout)
        self.assertIn(bytes(path), bad.stderr)
        self.assertNotIn(bytes(self.device), bad.stderr)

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
        public = {path[0] for path in self.command_paths()}
        self.assertEqual(families, public | {'help', 'manual'})

    def test_help_scope(self):
        for name in ('ls', 'stat', 'get', 'put', 'rm'):
            self.assertEqual(self.help('sd', name, '-h').count(b'names up to 63'), 1)
        for name in ('get', 'put'):
            self.assertNotIn(b'stdin:', self.help('patch', name, '-h'))
        self.assertNotIn(b'(null)', self.help('manual', '-h'))
        display = self.help('panel', 'display', '-h')
        for word in (b'--format', b'braille', b'snapshot', b'default', b'y4m', b'stream', b'10 fps'):
            self.assertIn(word, display)
        for verb in ('display', 'state', 'turn', 'stomp', 'bypass'):
            self.assertNotIn(b'keys:', self.help('panel', verb, '-h'))
        for verb in ('press', 'up', 'down'):
            self.assertIn(b'keys:', self.help('panel', verb, '-h'))
        self.assertTrue(self.help('reset', '-h').startswith(b'usage: zoib reset [options]\n'))

    def test_arguments(self):
        manual = self.help('manual')
        for synopsis in self.synopses():
            command, _, operands = synopsis.partition(b' [options]')
            arguments = operands.split()
            with self.subTest(command=command):
                help_text = self.help(*command.decode().split(), '-h')
                self.assertEqual(help_text.splitlines()[0], b'usage: zoib ' + synopsis)
                self.assertEqual(b'Arguments:' in help_text, bool(arguments))
                if not arguments:
                    continue
                block = help_text.split(b'Arguments:\n')[1].split(b'\n\n')[0]
                self.assertEqual([line.split()[0] for line in block.splitlines() if not line.startswith(b'   ')],
                                 arguments)
                entry = manual.split(b'* `zoib ' + synopsis + b'`')[1].split(b'\n* `zoib ')[0]
                for arg in arguments:
                    self.assertIn(b'  * `' + arg + b'`: ', entry)
        self.assertIn(b'pkg info <file>', self.help('pkg'))
        self.assertIn(b'pkg load <file>...', self.help('pkg'))
        self.assertIn(b'sd get <name> <file>', self.help('sd'))
        self.assertIn(b'sd put <file> [<name>]', self.help('sd'))
        missing = self.cli('pkg', 'load', status=2)
        self.assertIn(b'dependencies first', missing.stderr)
        self.assertNotIn(bytes(self.device), missing.stderr)

    def test_option_layout(self):
        for synopsis in self.synopses():
            self.assertIn(b' [options]', synopsis)
            self.assertNotIn(b'--', synopsis)
        display = self.help('panel', 'display', '-h')
        self.assertEqual(display.splitlines()[0], b'usage: zoib panel display [options]')
        self.assertIn(b'\nOptions:\n  -f, --format <fmt>', display)
        self.assertLess(display.index(b'--format'), display.index(b'Global options:'))
        self.assertEqual(display.count(b'--format'), 1)
        live = self.help('help', 'live', 'run')
        self.assertEqual(live.splitlines()[0], b'usage: zoib live run [options] <fid>')
        root = self.help('help')
        for output in (display, live, root):
            self.assertEqual(output.count(b'Global options:'), 1)
            self.assertEqual(output.count(b'--channel <n>'), 1)
            self.assertIn(b'--help', output)
        self.assertEqual(root.count(b'--all '), 1)
        for flag in (b'--backend <name>', b'--name <name>', b'--option <index>=<n>', b'--knob <index>=<n>'):
            self.assertEqual(live.count(flag), 1)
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
        synopses = list(self.synopses())
        self.assertEqual(len(synopses), len(set(synopses)))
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
        for line in ('install a', 'pkg install a', 'pkg load', 'pkg info', 'pkg info a b',
                     'patch put', 'patch get a b', 'sd put name x y',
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
                     'sd stat name', 'patch', 'patch put file', 'pkg load a b',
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
