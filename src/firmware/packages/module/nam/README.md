# NAM

Mono A2 Lite. Select a model in /ZOIB.

This is a functional implementation of the NAM A2-Lite model, which
allows you to load publicly available models of amps, pedals, cabinets, etc.

The blackfin DSP used in the Zoia is not really compatible with the upstream
NAM model because the chip has a different way of doing calculations. In order
to run models on the zoia, these first need to be pre-cooked a bit to make them
usable for the NAM module. Use the `zoib` tool for this: in goes the NAM model
file, out comes a `.ZNA` file you can put on SD and load on the pedal. Also
remember that the Zoia is limited to old fashioned `8.3` style file names so
make sure to keep your output names max 8 chars.

The NAM model compiler is available online as well at https://zoib.zevv.nl/

`zoib nam compile <input.nam> <output.zna>`

