
# Performance tweaks

The stock zoia firmware seems to have room for performance optimizations here
and there to lighten the DSP under some circumstances. The different
optimization techniques are implemented by their own packges:

- [sram](packages/sram.md) - increases fast memory heap size
- [powf](packages/powf.md) - caches powf() calls
- [plan](packages/plan.md) - graph traversal planning

The goal is to share these findings with Empress: only they can judge if the
tweaks and shortcuts done here are safe, valid and make sense, and maybe they
could use some of these as inspiration for future official firmware versions.

The various optimization [packages](packages/README.md) have been verified
against the stock patches, but it is very well possible that they will break
other configurations, patches or modules. The different optimizations seem to
do best when combined, see the below benchmark table for details.

## Benchmark results

2027-01-01 benchmark done on the stock "1978 Plate v2", "Autocell" and
"OD and Fuzz" patches for all permutations of the above optimizations:

"1978 Plate v2":

```
+------+------+------+----------+----------+
| SRAM | POWF | PLAN | Mean DSP | Peak DSP |
+------+------+------+----------+----------+
|      |      |      |   72.67% |   75.02% |
|      |      |  x   |   69.43% |   71.63% |
|      |  x   |      |   61.61% |   64.12% |
|      |  x   |  x   |   58.16% |   60.21% |
|  x   |      |      |   52.30% |   54.59% |
|  x   |      |  x   |   48.03% |   49.89% |
|  x   |  x   |      |   41.13% |   43.23% |
|  x   |  x   |  x   |   37.22% |   38.69% |
+------+------+------+----------+----------+
```

"Autocell":

```
+------+------+------+----------+----------+
| SRAM | POWF | PLAN | Mean DSP | Peak DSP |
+------+------+------+----------+----------+
|      |      |      |   82.82% |   85.79% |
|      |      |  x   |   64.31% |   67.61% |
|      |  x   |      |   77.51% |   85.10% |
|      |  x   |  x   |   59.16% |   66.52% |
|  x   |      |      |   64.47% |   67.76% |
|  x   |      |  x   |   49.13% |   52.50% |
|  x   |  x   |      |   58.96% |   67.03% |
|  x   |  x   |  x   |   43.59% |   51.02% |
+------+------+------+----------+----------+
```

"OD and Fuzz":

```
+------+------+------+----------+----------+
| SRAM | POWF | PLAN | Mean DSP | Peak DSP |
+------+------+------+----------+----------+
|      |      |      |   81.87% |   84.12% |
|      |      |  x   |   81.61% |   83.84% |
|      |  x   |      |   79.18% |   81.50% |
|      |  x   |  x   |   79.40% |   81.71% |
|  x   |      |      |   77.14% |   79.37% |
|  x   |      |  x   |   76.78% |   78.98% |
|  x   |  x   |      |   74.49% |   76.76% |
|  x   |  x   |  x   |   74.09% |   76.19% |
+------+------+------+----------+----------+
```
