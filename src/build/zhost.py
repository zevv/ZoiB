"""Read the native DSP registry for release validation."""
import ctypes as C
from pathlib import Path

from zmods import Jack, Module, Option


class HostError(RuntimeError):
    pass


def _text(value: C.c_char_p) -> str:
    return (value.value or b'').decode('utf-8')


class Host:
    def __init__(self, library: Path):
        self._lib = C.CDLL(str(Path(library).resolve()))
        i, s, h, ptr = C.c_int, C.c_char_p, C.c_void_p, C.POINTER
        for name, result, args in (
            ('error', s, (i,)),
            ('catalog_count', i, (ptr(i),)),
            ('fid_at', i, (i, ptr(i))),
            ('module_info', i, (i, ptr(s), ptr(s), ptr(i), ptr(i), ptr(i))),
            ('option_info', i, (i, i, ptr(s), ptr(s), ptr(i), ptr(i))),
            ('option_value_name', i, (i, i, i, ptr(s))),
            ('jack_info', i, (i, i, ptr(s), ptr(s), ptr(s), ptr(s), ptr(i), ptr(i))),
            ('create', i, (i, ptr(i), C.c_size_t, ptr(h))),
            ('destroy', None, (h,)),
            ('read_knob', i, (h, i, ptr(C.c_uint16))),
        ):
            function = getattr(self._lib, 'zhost_' + name)
            function.restype, function.argtypes = result, args

    def _check(self, result: int):
        if result:
            raise HostError(self._lib.zhost_error(result).decode('utf-8'))

    def _option(self, fid: int, index: int) -> Option:
        name, help_text, value = C.c_char_p(), C.c_char_p(), C.c_char_p()
        count, default = C.c_int(), C.c_int()
        self._check(self._lib.zhost_option_info(fid, index, name, help_text, count, default))
        values = []
        for v in range(count.value):
            self._check(self._lib.zhost_option_value_name(fid, index, v, value))
            values.append(_text(value))
        return Option(_text(name), _text(help_text), default.value, tuple(values))

    def _jack(self, fid: int, index: int) -> Jack:
        name, help_text, direction, kind = (C.c_char_p() for _ in range(4))
        when, mask = C.c_int(), C.c_int()
        self._check(self._lib.zhost_jack_info(fid, index, name, help_text, direction, kind, when, mask))
        return Jack(_text(name), _text(help_text), _text(direction), _text(kind),
                    when.value if mask.value else None, mask.value)

    def modules(self) -> tuple[Module, ...]:
        modules = []
        count, fid = C.c_int(), C.c_int()
        self._check(self._lib.zhost_catalog_count(count))
        for index in range(count.value):
            self._check(self._lib.zhost_fid_at(index, fid))
            name, help_text = C.c_char_p(), C.c_char_p()
            category, nopts, njacks = C.c_int(), C.c_int(), C.c_int()
            self._check(self._lib.zhost_module_info(fid.value, name, help_text, category, nopts, njacks))
            modules.append(Module(fid.value, _text(name), _text(help_text),
                                  tuple(self._option(fid.value, i) for i in range(nopts.value)),
                                  tuple(self._jack(fid.value, i) for i in range(njacks.value)), category.value))
        return tuple(modules)

    def default_knob(self, module: Module, index: int) -> int:
        jack = module.jacks[index]
        options = [-1] * len(module.options)
        if jack.when is not None:
            # Enable a conditional jack with its first supported option value.
            if not 0 <= jack.when < len(options) or jack.mask <= 0:
                raise ValueError(f'{module.name}: invalid condition on {jack.name}')
            options[jack.when] = (jack.mask & -jack.mask).bit_length() - 1
        array = (C.c_int * len(options))(*options)
        handle, value = C.c_void_p(), C.c_uint16()
        self._check(self._lib.zhost_create(module.fid, array, len(options), handle))
        try:
            self._check(self._lib.zhost_read_knob(handle, index, value))
            return value.value
        finally:
            self._lib.zhost_destroy(handle)
