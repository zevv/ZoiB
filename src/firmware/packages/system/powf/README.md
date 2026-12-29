# powf

This package puts a simple cache on the `powf()` implementation.

The blackfin doesn't do native floating point, so every `powf()` call is a lot
of work done by the soft float implementation of the C library. A lot of CV
operations use this function, and the total time adds up, chewing from the
total patch DSP usage.

Loading this package might reduce your DSP usage by a few percent.
