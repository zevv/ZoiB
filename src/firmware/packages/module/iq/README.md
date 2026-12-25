# I/Q

This filter takes your input signal and generates two output signals that have a
90° phase difference, commonly called a analytical signal or I-Q signal. Use this
for things like frequency shifters, advanced wave shaping and other DSP trickery.

Note that the I signal has lost the phase of theinput signal: this module is
not implemented with a true hilbert transform but with a chain of IIR filters
instead - lower latency and much cheaper on the DSP.

One idea to revisit: use I and Q as coordinates for a waveshaper. For a sine
wave, `|I| - |Q|` gives an octave up. Add instead of subtracting and block
DC for two octaves up. Both shapes follow the input level without pitch
tracking: double the input and the output doubles. With chords, the notes
interact rather than shifting independently.

