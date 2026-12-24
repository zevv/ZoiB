# Repitch

WSOLA pitch shifter

This alternative to the stock pitch shifter plays back a short delay faster
or slower than it records. Before it runs out of audio, it finds a similar
stretch of the waveform and crossfades there. That lets it keep shifting
without the delay growing or shrinking indefinitely.

This algorithm is commonly known as `WSOLA`, although there exist many
variations on the same theme.

It’s not too expensive DSP wise and does great on many instruments as long as
you dont hit too ‘odd’ harmonics with too long repeat intervals. Current DSP
usage is about 20% so it’s in the league of the stock pitch shifter.

Set the `lowest note` option to the lowest note you expect to play. Try E1 for
a four-string bass or E2 for a guitar in standard tuning. A lower setting gives
the shifter more room to match low notes, at the cost of more delay and DSP.
