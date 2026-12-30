
# Performance tweaks

The stock zoia firmware seems to have room for performance optimizations here
and there to lighten the DSP under some circumstances. The different
optimization techniques are implemented by their own packges:

- [sram](packages/sram.md) - increases fast memory heap size
- [powf](packages/powf.md) - caches powf() calls
- [unity](packages/unity.md) - optimize 1.0x gain connections

The goal is to share these findings with Empress: only they can judge if the
tweaks and shortcuts done here are safe, valid and make sense, and maybe they
could use some of these as inspiration for future official firmware versions.

The various optimization [packages](packages/README.md) have been verified
against the stock patches, but it is very well possible that they will break
other configurations, patches or modules.
