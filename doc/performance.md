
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

2027-01-01 benchmark done on the stock "1978 Plate v2", "Autocell" and
"OD and Fuzz" patches for all permutations of the above optimizations
and PLAN:

"1978 Plate v2":

```
+------+------+-------+------+----------+----------+
| SRAM | POWF | UNITY | PLAN | Mean DSP | Peak DSP |
+------+------+-------+------+----------+----------+
|      |      |       |      |   72.65% |   75.11% |
|      |      |       |  x   |   69.57% |   71.58% |
|      |      |   x   |      |   72.90% |   75.31% |
|      |      |   x   |  x   |   69.41% |   71.47% |
|      |  x   |       |      |   61.55% |   63.73% |
|      |  x   |       |  x   |   58.12% |   60.35% |
|      |  x   |   x   |      |   61.95% |   64.32% |
|      |  x   |   x   |  x   |   58.33% |   60.42% |
|  x   |      |       |      |   52.38% |   54.79% |
|  x   |      |       |  x   |   48.04% |   49.71% |
|  x   |      |   x   |      |   49.79% |   51.70% |
|  x   |      |   x   |  x   |   48.03% |   49.71% |
|  x   |  x   |       |      |   41.12% |   43.14% |
|  x   |  x   |       |  x   |   37.16% |   38.68% |
|  x   |  x   |   x   |      |   38.60% |   40.80% |
|  x   |  x   |   x   |  x   |   37.19% |   38.69% |
+------+------+-------+------+----------+----------+
```

"Autocell":

```
+------+------+-------+------+----------+----------+
| SRAM | POWF | UNITY | PLAN | Mean DSP | Peak DSP |
+------+------+-------+------+----------+----------+
|      |      |       |      |   83.07% |   86.61% |
|      |      |       |  x   |   64.47% |   66.97% |
|      |      |   x   |      |   82.87% |   85.55% |
|      |      |   x   |  x   |   64.51% |   66.91% |
|      |  x   |       |      |   77.21% |   84.22% |
|      |  x   |       |  x   |   59.32% |   66.73% |
|      |  x   |   x   |      |   77.41% |   85.24% |
|      |  x   |   x   |  x   |   59.42% |   65.88% |
|  x   |      |       |      |   64.88% |   67.66% |
|  x   |      |       |  x   |   49.04% |   51.22% |
|  x   |      |   x   |      |   64.54% |   67.75% |
|  x   |      |   x   |  x   |   49.02% |   51.71% |
|  x   |  x   |       |      |   59.17% |   67.51% |
|  x   |  x   |       |  x   |   43.69% |   51.97% |
|  x   |  x   |   x   |      |   58.99% |   66.15% |
|  x   |  x   |   x   |  x   |   43.58% |   51.56% |
+------+------+-------+------+----------+----------+
```

"OD and Fuzz":

```
+------+------+-------+------+----------+----------+
| SRAM | POWF | UNITY | PLAN | Mean DSP | Peak DSP |
+------+------+-------+------+----------+----------+
|      |      |       |      |   80.92% |   82.85% |
|      |      |       |  x   |   82.32% |   84.50% |
|      |      |   x   |      |   81.76% |   84.34% |
|      |      |   x   |  x   |   81.63% |   83.67% |
|      |  x   |       |      |   79.19% |   81.62% |
|      |  x   |       |  x   |   78.60% |   80.72% |
|      |  x   |   x   |      |   78.90% |   81.56% |
|      |  x   |   x   |  x   |   78.56% |   80.43% |
|  x   |      |       |      |   77.27% |   79.38% |
|  x   |      |       |  x   |   77.33% |   79.48% |
|  x   |      |   x   |      |   76.69% |   78.96% |
|  x   |      |   x   |  x   |   76.91% |   78.99% |
|  x   |  x   |       |      |   74.48% |   76.54% |
|  x   |  x   |       |  x   |   74.61% |   76.59% |
|  x   |  x   |   x   |      |   73.85% |   75.95% |
|  x   |  x   |   x   |  x   |   74.02% |   76.04% |
+------+------+-------+------+----------+----------+
```
