# Unity

Performance tweak: Skip audio gain math for cables set to 1.0x gain.

Every audio connection between modules has a configurable gain, and the Zoia
firmware does all the math to multiply the audio signal with this gain for
every sample. In pracice though, a lot of connections are set to their default
value of 1.0x (0dB, or "unity" gain), but the firmware still goes through the motions
to do a full multiplication.

This package adds a little shortcut for the cases where a cable gain is set to
1.0x as in this case the multiplication can simply be skipped.

Loading this package might reduce your DSP usage by a few percent.
