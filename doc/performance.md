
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
other configurations, patches or modules. The different optimizations seem to
do best when combined, see the below benchmark table for details.

## Benchmark results

2026-12-30 benchmark done on the stock "1978 Plate v2" patch for
all permutations of the three above optimizations:

```
+------+------+-------+----------+----------+
| SRAM | POWF | UNITY | Mean DSP | Peak DSP |
+------+------+-------+----------+----------+
|      |      |       |   72.78% |   75.21% |
|  x   |      |       |   52.03% |   54.17% |
|      |  x   |       |   61.53% |   63.67% |
|      |      |   x   |   73.07% |   75.45% |
|  x   |  x   |       |   41.19% |   43.15% |
|  x   |      |   x   |   49.43% |   51.64% |
|      |  x   |   x   |   61.89% |   64.59% |
|  x   |  x   |   x   |   38.39% |   40.34% |
+------+------+-------+----------+----------+
```

