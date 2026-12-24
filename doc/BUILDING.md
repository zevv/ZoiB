
# Quickstart

Building is linux-only for now. The host tool should be trivially portable to
other operating systems as it has no other dependencies than zlib and a midi
interface binding.

- Find yourself a blackfin GNU toolchain and make sure it's in your `$PATH`.
  Tested with GCC 14.2.0 and binutils 2.42.

- Download the original ZOIA 5.41 firmware and place it in the project root.
  SHA256 `2100bd0278cae2bfe9d099bd066290f28aa35c64508dffdaee052d9f19f14593`

- `make -C src` to build


Build results go to `out/`, `out/sdcard` is what needs to go on your ZOIA SD card.


# Source tree layout

The source tree is split into three distinct parts:

- First there is the modification to the stock firmware, this adds the stage0 bootloader
  that goes look for `\zoib\boot.zbx`, copies that into RAM and jumps to the entry point.

- Second are the packages that run on the pedal. Packages can offer services
  for other packages or implement modules you can use in your patches.

  Packages come in three quality flavours, gstreamer style:
  
  * The good. These are good enough for daily use, should more-or-less stable, recommende
  * The bad. Work in progress, might or might not work for you. Expect these to change
  * The ugly. Work in progress, but might not build, might not work, might eat your DPS.

- Third is the host part: a little SDK and cli tool for talking to the packages in the zoia
  over MIDI, and some other infrastructure (for example NAMv2 model pre-cooking)


