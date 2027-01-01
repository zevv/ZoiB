# Buffer

Audio ringbuffer for multihead delays.

This module does nothng on its own, it only records audio into a ring buffer.
It has no way to play back this audio by itself: instead use one or more Head
modules for this. Every head module adds one to eight controllable playback
heads for this buffer, allowing you to compose massively wide and deep delay
effects.

This module is a bit different from most Zoia modules as it does not connect to
its slave Head modules with cables; instead every buffer has a patch-global
identifier `A`..`P` that is referenced by the playback Head modules, similar
to how the Transport module distributes time through a patch.

