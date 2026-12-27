# IR Room

Mono to stereo wet. Select an IR in /ZOIB

This is an experimental generic convolution engine; in goes an impulse response
from SD card, prepared with `zoib ir compile`, out comes the your sound as if it were played in the space
where the impulse response was captured.

This is your ultimate reverb engine - in theory. The downside is that
convolution is a hefty algorithm taking the undivided attention of the Zoia:
this module will eat all of your DSP with little or on room left or other
modules - a three or four second impulse response is the max you can get.
