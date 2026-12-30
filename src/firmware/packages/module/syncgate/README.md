# Sync Gate

Start and stop a gate in sync with the Transport time

This module turns a sloppy button press into a gate that starts and stops
exactly on the beat, synced to the master transport time.

The `quantize` option sets when the gate is allowed to start: on the next
bar, or on the next note of the chosen length. Choose `immediate` to start
right away, without waiting for the next tick.

The `duration note` and `duration count` options together set how long the
gate stays high: count times note, so 4 and `bar` give four bars. Start and
length are independent: you can start on the next quarter note and still get
four full bars. A tap on `request` arms the gate, a second tap before the
start cancels it, and taps during the gate do nothing.

Set `duration count` to `unlimited` for a gate without a fixed length: the
gate then follows the level on `request` for as long as you hold it, but it
rises and falls only on the `quantize` grid. The `duration note` option has
no effect in this mode.

Make sure to arm in time: you do not go to the bus stop at 08:22 if you know
the bus leaves at 08:22. A request that arrives on the beat still counts, but
one that is a hair late waits for the next one.
