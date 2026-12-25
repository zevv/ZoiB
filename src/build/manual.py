"""Insert the offline CLI reference without rewriting the surrounding manual."""
import argparse
from pathlib import Path
import stat
import subprocess
from tempfile import TemporaryDirectory

BEGIN = b'<!-- BEGIN zoib manual -->\n'
END = b'<!-- END zoib manual -->\n'


def render(cli: Path, source: bytes) -> bytes:
    lines = source.splitlines(keepends=True)
    if lines.count(BEGIN) != 1 or lines.count(END) != 1 or lines.index(BEGIN) >= lines.index(END):
        raise ValueError('expected one ordered pair of zoib manual markers')
    body = subprocess.check_output([cli, 'manual'], stdin=subprocess.DEVNULL)
    if not body.strip() or BEGIN in body or END in body:
        raise ValueError('invalid zoib manual output')
    return (b''.join(lines[:lines.index(BEGIN) + 1]) + b'\n' + body.rstrip(b'\n') +
            b'\n\n' + b''.join(lines[lines.index(END):]))


def refresh(cli: Path, path: Path) -> None:
    info = path.lstat()
    if path.parent.is_symlink() or not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
        raise ValueError(f'{path}: expected a regular file, not a link')
    source = path.read_bytes()
    page = render(cli, source)
    if page != source:
        with TemporaryDirectory(dir=path.parent) as tmp:
            candidate = Path(tmp) / path.name
            candidate.write_bytes(page)
            if path.read_bytes() != source:
                raise ValueError(f'{path}: changed during generation')
            candidate.replace(path)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cli', type=Path)
    parser.add_argument('page', type=Path)
    args = parser.parse_args()
    try:
        refresh(args.cli, args.page)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'manual: {exc}\n')
