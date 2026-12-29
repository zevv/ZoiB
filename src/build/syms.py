"""Generate C declarations and Blackfin linker definitions from the firmware ABI."""
from pathlib import Path
import sys

import base

MODULE_IO = {'fw_alloc', 'fw_button_down', 'fw_sine_table'}


def declarations(out, names):
    for name in names:
        _, decl = base.SYMBOLS[name]
        print('extern ' + decl.replace('@', name) + ';', file=out)
    # The resident SD reader uses literal addresses to fit its code budget.
    print('#ifdef ZOIB_FIXED_ADDRESSES', file=out)
    for name in names:
        print(f'#define {name} (*(__typeof__(&{name}))0x{base.FIRMWARE[name]:08x}u)', file=out)
    print('#endif', file=out)


def generate(root):
    if missing := MODULE_IO - base.SYMBOLS.keys():
        raise ValueError(f'missing module declarations: {sorted(missing)}')
    root.mkdir(parents=True, exist_ok=True)
    with (root / 'fwsyms.ld').open('w') as out:
        print(f'__zoib_syms_version = 0x{base.VERSION};', file=out)
        for name, address in base.FIRMWARE.items():
            print(f'_{name} = 0x{address:08x};', file=out)
    with (root / 'fwlayout.h').open('w') as out:
        print('#ifndef ZOIB_FWLAYOUT_H\n#define ZOIB_FWLAYOUT_H', file=out)
        print(f'#define ZPK_CODE_START 0x{base.layout.CODE_START:08x}', file=out)
        print(f'#define ZPK_CODE_END 0x{base.layout.CODE_END:08x}', file=out)
        for i, word in enumerate(base.ENTRY_WORDS):
            print(f'#define ZPK_ENTRY_OLD{i} 0x{word:08x}', file=out)
        print(f'#define FW_L1_B_FREE 0x{base.layout.L1_B_FREE:08x}', file=out)
        print(f'#define FW_L1_B_END 0x{base.layout.L1_B_END:08x}', file=out)
        print(f'#define FW_L1_B_TESTER 0x{base.layout.L1_B_TESTER:08x}', file=out)
        print(f'#define FW_L1_B_TESTER_END 0x{base.layout.L1_B_TESTER_END:08x}', file=out)
        print('#endif', file=out)
    with (root / 'fwsyms.h').open('w') as out:
        print('#ifndef ZOIB_FWSYMS_MODULE_H\n#define ZOIB_FWSYMS_MODULE_H', file=out)
        declarations(out, sorted(MODULE_IO))
        print('#endif\n#if !defined(ZOIB_FWSYMS_MODULE_ONLY) && !defined(ZOIB_FWSYMS_H)', file=out)
        print(f'#define ZOIB_FWSYMS_H\n#define ZOIB_VERSION "{base.VERSION}"', file=out)
        declarations(out, [name for name in base.SYMBOLS if name not in MODULE_IO])
        print('#endif', file=out)


if __name__ == '__main__':
    generate(Path(sys.argv[1]))
