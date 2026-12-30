# Transport

Time transport master

The transport module is the big boss of time in your patches, it serves the
same role as the transport in most DAW software: it knows the beats per minute,
the meter, etc. Use one or more Sync LFO or Sync Gate modules to distribute the
clock throughout your patch.

The transport module can handle your MIDI sync in both master and slave mode.
It supports SPP mode (song position pointer) so you always know where your "one"
is. No more tears getting all your gear in sync.

Note that this module is a strange one: it does not actually connect to other
modules: the beat it's pacing is global for the whole patch. This is a
deliberate choice: the concept of "one global time" is kind of the essence of
music, and forcing every slave module to be manually connected to the transport
does not really add to the user experience. This might later prove be a silly
choice, and it's against the rules of the Zoia where everything is a module,
let's see how this holds over time.
