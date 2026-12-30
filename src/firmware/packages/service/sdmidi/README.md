# SdMidi

SD card access over MIDI.

This package provides basic file system operations over MIDI, for now limited
to files in the `\zoib` directory only. MIDI is not a fast protocol, so you
probably do not want to use this to send or receive large files like samples. Fine
for occasional use and ZoiB packages, for example.
