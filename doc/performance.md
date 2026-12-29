
# Performance tweaks

The stock zoia firmware seems to have room for performance optimizations here
and there to lighten the DSP under some circumstances. The different
optimization techniques are implemented by their own packges like
[sram](packages/sram.md) and [powf](packages/powf.md).

The goal is to share these findings with Empress: only they can judge if the
tweaks and shortcuts done here are safe, valid and make sense, and maybe they
can use some of this as inspiration for future official firmware versions

The various optimization [packages](packages/README.md) have been verified
against the stock patches, but it is very well possible that they will break
other configurations, patches or modules.
