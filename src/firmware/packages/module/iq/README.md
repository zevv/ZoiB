# I/Q

Audio to I-Q converter

This filter takes your input signal and generates two output signals that have a
90° phase difference, commonly called a analytical signal or I-Q signal. Use this
for things like frequency shifters, advanced wave shaping and other DSP trickery.

Note that the I signal loses the original phase of the input signal: this
module is not implemented with a true hilbert transform but with a chain of IIR
filters instead - lower latency and much cheaper on the DSP.

