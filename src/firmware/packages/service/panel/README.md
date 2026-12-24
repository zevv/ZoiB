# Panel

Peek and poke the front panel through MIDI.

Reads the Zoia display and LED state and allows pressing stomps and grid
buttons and tweaking the rotary knob.

Use the `panel` subcommand on the `zoib` cli on the host to talk to this:


```
$ zoib panel state

firmware 0541, LED mode 0, handlers 00037870 000379e4 0003768c 00000000
03:07 00:00 0b:07 0b:07 0b:07 0b:07 00:00 00:00
05:07 05:5f 05:07 05:07 00:00 00:00 00:00 00:00
01:07 01:07 0c:07 0c:07 06:07 06:07 0a:07 0a:07
00:00 00:00 00:00 00:00 02:07 02:07 02:08 02:07
0a:07 01:07 01:07 00:00 02:07 02:07 02:07 02:07
02:1c 02:1c 02:1c 02:1c
display slider "od & distortion" "input gain" "9.95 dB" page 0

```


This module also adds a hook in the firmware that intercepts the display
messages sent from the Blackfin DSP to the PIC micro, and sends these to the
host over MIDI. The host then reconstructs what the PIC is currently showing on
the tiny-OLED-for-ants, and renders this in the terminal with the well known
braille trick. Note that live scope view is omitted because of midi bandwidth
limitations.

```
$ zoib panel

⡏⡩⠭⡉⢹⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⢠⠀⠀⠀⢀⢄⠀⠀⠀⠀⠀⠀⢠⠀⠠⠀⠀⠀⠀⠀⡄⠀⠀⠀⠀⠀⠀⠀⠀⡄⠀⠀⠠⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⡇⡧⠊⡇⢸⠀⠀⠀⠀⠀⠀⠀⠀⠀⢰⠉⢱⢰⠉⢺⠀⠀⠀⢨⠪⡠⠀⠀⠀⢰⠉⢺⠀⢹⠀⠐⠭⢍⠈⡏⢀⢰⠉⢱⢸⠊⠑⠈⡏⢀⠀⢹⠀⢰⠉⢱⢸⠊⢱⠀⠀⠀⠀⠀
⠧⠬⠭⠤⠼⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠉⠁⠀⠉⠉⠀⠀⠀⠀⠉⠈⠀⠀⠀⠀⠉⠉⠀⠉⠁⠈⠉⠁⠀⠈⠁⠀⠉⠁⠈⠀⠀⠀⠈⠁⠀⠉⠁⠀⠉⠁⠈⠀⠈⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠠⡅⠀⣄⠤⡀⡤⠤⡀⡄⠀⡄⢼⠄⠀⠀⠀⠀⡔⠒⡆⠠⠤⡀⠠⡅⠀⣄⠤⡀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠠⠧⠀⠇⠀⠇⠏⠉⠀⠣⠔⠇⠘⠤⠂⠀⠀⠀⠨⠭⠃⠪⠭⠇⠠⠧⠀⠇⠀⠇⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⣤⠛⠛⠛⣤⠀⠀⠀⠀⠀⠀⠀⣤⠛⠛⠛⣤⠀⣿⠛⠛⠛⠛⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⣿⠀⣿⠛⠛⠛⣤⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠛⣤⣤⣤⣿⠀⠀⠀⠀⠀⠀⠀⠛⣤⣤⣤⣿⠀⠛⠛⠛⠛⣤⠀⠀⠀⠀⠀⠀⠀⣤⠛⠛⣤⣿⠀⣿⣤⣤⣤⠛⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⣤⠛⠀⠀⣤⣤⠀⠀⠀⠀⠀⠀⣤⠛⠀⣤⠀⠀⠀⣿⠀⠀⠀⠀⠀⠀⠀⣿⠀⠀⠀⣿⠀⣿⠀⠀⠀⣿⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠛⠛⠀⠀⠀⠀⠛⠛⠀⠀⠀⠀⠛⠛⠀⠀⠀⠀⠛⠛⠛⠀⠀⠀⠀⠀⠀⠀⠀⠀⠛⠛⠛⠛⠀⠛⠛⠛⠛⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠈⠻⡿⠋⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⡝⠛⡍⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉⠉
⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠑⠒⠁⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
⡎⡩⡆⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠐⡇⠀
⠫⠤⠃⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠠⠧⠀
```
