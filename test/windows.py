"""Offline Windows CLI and mock WinMM checks. Run make -C src test-windows."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


cli, mock = (Path(arg).resolve() for arg in sys.argv[1:])
with tempfile.TemporaryDirectory() as tmp:
    env = dict(os.environ, WINEPREFIX=tmp + '/prefix', WINEDEBUG='-all',
               WINEDLLOVERRIDES='mscoree,mshtml=')
    env.pop('DISPLAY', None)
    env.pop('ZOIB_DEV', None)

    def run(exe, *args, status=0):
        p = subprocess.run(['wine64', exe, *args], env=env, cwd=tmp, timeout=60,
                           stdin=subprocess.DEVNULL, capture_output=True)
        if p.returncode != status:
            raise RuntimeError((exe, args, p.returncode, p.stdout, p.stderr))
        return p.stdout

    help_text = run(cli, '--help')
    assert b'winmm:INPUT_ID,OUTPUT_ID' in help_text and b'raw port' not in help_text
    index = run(cli, 'help', '-a')
    assert b'midi list [winmm]' in index and b'Developer commands:' not in index
    assert b'[winmm]' in run(cli, 'midi', 'list', '-h')
    assert b'--format' in run(cli, 'panel', 'display', '-f', 'y4m', '-h')
    assert b'JACK' not in run(cli, 'help', 'patch', 'session')
    manual = run(cli, 'manual')
    assert b'zoib nam compile' in manual and b'zoib live' not in manual
    assert b'\r' not in manual and b'JACK' not in manual
    run(cli, 'live', 'list', status=2)
    run(cli, 'midi', 'list', 'jack', status=2)
    run(cli, 'ping', status=2)
    run(cli, '-d', 'winmm:1,x', 'ping', status=2)
    result = run(mock)
    assert result.startswith(b'\x00\n\r\x1a\xff') and result.endswith(b'passed\n')
    print(result[5:].decode().strip())
