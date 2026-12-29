# ZoiB

[Disclaimer](../README.md#disclaimer) · [Modules](packages/README.md) · [Building](BUILDING.md)

## Quickstart

- Unzip the release and copy the contents of `sdcard/` to the root of your
  SD card. You should see `eezo0541.bin` and the `zoib/` folder at the root.

- Reboot your Zoia, this will install the patched firmware. After booting, ZoiB
  will load all other packages from SD card into memory.

- Hold shift while hitting one of the empty buttons on the grid  (the top row
  and left and right bottom corners cant be used becuase these already have a
  special function. just pop in the new module somewhere else and move it)


## Introduction

The Empress Zoia is great, it's the one pedal that does it all. It can be a bit
daunting to start with but once you get the hang of the flow, there is almost
nothing this powerhouse can not do.


### I love my Zoia, but...

A lot of the stock modules feel very "analogue"; this is sometimes a good
thing, but this also means that things are not as precise or well-define as
some would like them to be. One of the biggest issues people run into is time
management: synchronizing multiple parts of a patch to the same clock is a huge
pita, try getting your tremolo, sequencer and LFOs all keeping to the same
beat. The semantics of some blocks are not well defined, the exact order of
triggers and events sometimes change behavior in unexpected ways. Things drift.
Ever tried syncing multiple loopers? There are workarounds for some of these,
but some others are virtually impossible.

One other thing is that not all of the stock modules fit everybody's taste:
some would really love to have a [higher quality pitch shifter](packages/repitch.md)
that is not so granular as the stock one, for example.


### Bring in ZoiB

ZoiB is a little ecosystem to extend the Zoia firmware with new code. The
standard zoia firmware comes with a fixed set, ZoiB allows you to add
additional new modules from the SD card. This is how it works:

- The Zoia normally starts in the "Blackhorn" bootloader: it copies the
  firmware from flash into RAM, and start it from there. Flash size is limited,
  and Empress already pushes it to the max: it's stuffed, hardly any room for
  new code. There is *plenty* of RAM in the box though, so if only there was a
  way to get extra code into RAM, the Zoia could do a lot more tricks.

- ZoiB brings in a slightly altered firmware image, based on the upstream
  `eezo0541.bin`. This image has a tiny little thing built in that does nothing
  on a normal Zoia - unless you put some special files on the SD card: it looks
  for the ZoiB first stage bootloader on SD (`\zoib\boot.zbx`), and if its
  there, copies it into RAM and jumps to it. That's all it does. From there it
  basically has full control over the pedal, as it is now running this new
  code, inside the same box's chip.

- Once the first stage bootloader is in and has control, it goes out and looks
  on the SD card for "[ZoiB packages](packages/README.md)" in the `\zoib` directory. A package is a
  file that pulls in some code into the running system and then can "hook" it
  into the running firmware in various places: it can register new modules,
  hook into the MIDI receive path, register itself to the main event loop. It
  can basically go sit anywhere and do anything the firmware can do itself;
  inserting a `jmp` is all it takes to make a hook. The hard thing is to figure
  out where these hooks need to go and how to interface with the rest of the
  system. This kind of work is not new but used to take lots and lots of time,
  fiddling, reading and understanding. This tedious work gets done by AI these
  days, speeding up the process beyond what was thought possible.

- ZoiB packages can have dependenies on each other packages: for example one
  package can bring in the [MIDI-remote-control hook](packages/monitor.md), while another one allows
  [SD card access over midi](packages/sdmidi.md), or [updating live patches over MIDI](packages/patchmid.md). The latter two
  depend on the first, so the system will make sure the MIDI hook gets loaded
  first before the other two.

This is all there is to it, these building blocks allows dynamic growing of the
software running on the box. Loading code, hooking it in. All of this should be
pretty much safe: the built in bootloader always has the last say over what is
running: if any of this would crash the zoia firmware, a hard reset into the
bootloader with the original firmware on SD should always be able to recover
the box to its original state. Thank you Empress, for choosing for the
classical, proven bootloader method for flashing.



## Usage

This part of the doc tries to explain how to use this stuff. It's not too hard
and should be more or less safe.


### Installation

Initial installation is two parts: flash your Zoai with the updated firmware, and
copy the ZoiB files on your SD card so the firmware can find them.

- The first step works just the same as the stock firmware: copy the firmware
  image to the root of your SD card and reboot: the boot loader picks it up and
  flashes. Make sure to delete or remove the file when you are done (or do a
  'hide firmware' in the settings menu) to prevent the ozia from flashing the
  same firmware every boot

- Copy `sdcard/zoib/` to `/ZOIB/` on the card. Keep `boot.zbx` there:
  the firmware runs it to load the `.zpk` packages into RAM. To enable an
  [optional package](packages/README.md), copy it from `extras/` into `/ZOIB/` alongside its
  dependencies. Use files from the same release.

- The last step is using the new modules in your patches. For this, you pop in
  a new module almost like the stock modules, but instead you hold the shift
  button when choosing a button on the matrix. Yes, some buttons are reserved:
  the top row, back, info and settings buttons can not be used. Just
  instantiate somewhere else on the grid and move your module later if you want
  it on the top row.


## The Zoib tool


Zoib comes with a command line tool that allows you to do some more advanced
things: it's one binary with a git-like interface of subcommands that exposes
all the functionaltiy of the ZoiB firmware. This includes things like

- Loading and saving patches over MIDI

- Live editing of patches: insert, delete, move modules, tweak params,
  connections, etc.

- Read and write files on SD card (currently limited to the `\zoib` directory
  for safety reasons)

- Pre-cooking impulse response files for the [convolution module](packages/conv.md), and NANv2
  module files for the [NAN module](packages/nam.md).

See the zoib command line tool doc [here](zoib.md)

All of the functionality of the command line tool is exposed through `libzoib`,
thie host-side library. If you want to integrate ZOiB support in your app, you
might want to consider linking this in instead of implementing the MIDI
protocol yourself.

For AI afficiandos: point your agent at `zoib patch --help` to allow your LLM
to live interact with the Zoia, build and edit patches on demand.


## The ZoiB packages and modules

This stuff is mostly work in progress, modules are very much under development
and are certain to be changed, deleted, removed, etc. This is all in the *very*
early development phase. Expeect nothing to be the same tomorrow.

[Packages](packages/README.md)
[Zoib](zoib.md)
[Performance](performance.md)
