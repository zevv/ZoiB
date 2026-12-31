# SRAM

Performance tweak: Increase fast memory heap size

This module patches the zoia firmware and adds two seemingly unused fast memory
blocks to the heap pool. The result is that more modules are able to allocate
fast memory, reducing the total DSP load. The gain is more significant for
patches with a lot of modules, as the fast memory is mostly used for the
bookkeeping of the module connections.

With more fast memory available, this module also changes the allocations for
internal module audio buffers to the SRAM heap, reducing the DSP load a bit
more.

Loading this package might reduce your DSP usage by a few percent.

This module is very experimental. It seems to work fine for me, tested on my
own patch library and the stock Zoia patches. Since it tinkers with the
internals of the zoia memory allocator, there is a risk that it messess up the
book keeping of some other part of the firmware I don't know about yet.
