
### Disclaimer

Use at your own risk. None of this is in any way related to, endorsed by or
supported by Empress Effects. Running non-standard firmware on your Zoia
is a risk, bricking your Zoia requires you to return it to Empress for repair,
which you will be charged for.


# ZoiB - Zoia plus a bit

ZoiB is an unofficial firmware extention for the Zoia, allowing full control
over the box: custom modules, device control through MIDI, anything goes. DSP
usage and memory is the only limit.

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
some would really love to have a higher quality pitch shifter that is not so
granular as the stock one, for example.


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
  on the SD card for "ZoiB packages" in the `\zoib` directory. A package is a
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
  package can bring in the MIDI-remote-control hook, while another one allows
  SD card access over midi, or updating live patches over MIDI. The latter two
  depend on the first, so the system will make sure the MIDI hook gets loaded
  first before the other two.

This is all there is to it, these building blocks allows dynamic growing of the
software running on the box. Loading code, hooking it in. All of this should be
pretty much safe: the built in bootloader always has the last say over what is
running: if any of this would crash the zoia firmware, a hard reset into the
bootloader with the original firmware on SD should always be able to recover
the box to its original state. Thank you Empress, for choosing for the
classical, proven bootloader method for flashing.


### Where to go from here

This is what ZoiB brings, it basically opens up the device with endless
possibilities. From here on the question is: what to do with it? 

Here are some ideas currently in the making:

- A formal, composable way to work with time: a new `transport` module which is
  the big boss over time in a patch: this thing tells other modules what the
  time is, the tempo, the beat, the meter, if the transport is running or
  stopped. Other modules slave to this one: LFOs, sequencers, all using the
  same unambigious interface. No more tears trying to sync your tremolo to the
  LFO, the sequencer to the loopers. Switch from 7/4 to 4/4, all slaves will
  follow. Add seamless integration with MIDI+SPP master/slave: always have
  your gear in sync automatically. Know where your one is.

- Next in is a nice and smooth transposer: this shifter uses a simple trick of
  cross fading between two delayed buffers at variable speed, doing some smart
  correlation to find smooth seams between the buffers at the transition just
  before fading back. It's not too expensive CPU wise and does great on many
  instruments as long as you dont hit too 'odd' harmonics with too long repeat
  intervals. Current DSP usage is about 20% so it's in the league of the stock
  pitch shifter.

- Full control of the device over MIDI: patch editing, loading, saving, placing
  modules, connecting, etc. This currently is fully functional, but nothing
  fance drives this except the command line `zoib` tool. One fun way to use
  this is point your local LLM agent at the tool and the Zoia docs and have it
  build and edit patches for you in real time. You tell your agent what you
  want, the agend does the work. The agent has full, real time insight in the
  state of the Zoia so it allows for super smooth "cooperative" editing.

- A generic convolution module allowing the 'playback' of recorded impulse
  responses of buildings, spaces, instruments, etc. This is the "final reverb":
  put in the impulse response of the Notre Dame and you know how your guitar
  would sound there.

- What's next from here? I need to have some good discussions with other people
  who are deeper into the Zoia ecosystem and community first...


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

- Step two is copying the ZoiB files to the `\zoib\` directory on your SD card.
  There are two kinds of files: the first startup file is called
  `\zoib\boot.zbx`, this should always be avaialble, this is the file picked up
  by the firmware to install the core ZoiB infra in RAM. Then there are one or
  more '.zpk' files, which are the packages you can install, below is a list of
  available packages with a description of what they do, what their
  dependencies are, and how to use them.

- The last step is using the new modules in your patches. For this, you pop in
  a new module almost like the stock modules, but instead you hold the shift
  button when choosing a button on the matrix. Yes, some buttons are reserved:
  the top row, back, info and settings buttons can not be used. Just
  instantiate somewhere else on the grid and move your module later if you want
  it on the top row.


## The Zoib tool

This is somewhat more advanced stuff: the extra firmware bits for the pedal come in
their own package format; the basic packages for new modules are on the sdcard
in the default release, but a few more are available; you can copy those to SD to get
some more functionality from your box.

Things you can do with these packages:

- loading and saving of the current patch over MIDI
- live editing of the foreground patch: insert, delete modules, change params,
  connect, etc
- (limited) SD card read/write over MIDI

For controlling the box, use the supplied `zoib` command line tool, or if you
want to write your own tooling, the lib/headers from the release. Documentation
of this is mostly incomplete at this time.

For AI afficiandos: point your agent at `zoib patch --help` to allow your LLM
to live interact with the Zoia, build and edit patches on demand.


## The ZoiB modules

This stuff is mostly work in progress, modules are very much under development
and are certain to be changed, deleted, removed, etc. This is all in the *very*
early development phase. Expeect nothing to be the same tomorrow.

### Repitch

Waveform Similarity Overlap-Add pitch shifter

This alternative to the stock pitch shifter plays back a short delay faster
or slower than it records. Before it runs out of audio, it finds a similar
stretch of the waveform and crossfades there. That lets it keep shifting
without the delay growing or shrinking indefinitely.

Turn **shift** to move by semitones, or hold **Shift** and turn to move by
cents. The center is unison. Incoming CV is continuous, with 0.1 per octave.

Set **lowest note** to the lowest note you expect to play. Try E1 for a
four-string bass or E2 for a guitar in standard tuning. A lower setting gives
the shifter more room to match low notes, at the cost of more delay and DSP.

**Options**

- **lowest note:** A0, B0, E1 (default), A1, B1, E2, A2 — Lowest expected fundamental; lower notes use longer delay and search.

**Jacks**

- **audio in** (audio input) — Mono input.
- **shift** (CV input) — Center is unity; 0.1 CV/octave, +/- 5 octaves.
- **audio out** (audio output) — Pitch shifted mono output.

### Transport

Time transport master

The transport module is the big boss of time in your patches, it serves the
same role as the transport in most DAW software: it knows the beats per
minute, the meter, etc. Use one or more Sync LFO modules to distribute the
clock throughout your patch.

The transport module can handle your MIDI sync in both master and slave mode.
It supports SPP mode (song play pointer) so you always know where your "one"
is. No more tears getting all your gear in sync.

Note that this module is a strange one: it does not actually connect to other
modules: the beat it's pacing is global for the whole patch. This is a
deliberate choice: the concept of "one global time" is kind of the essence of
music, and forcing every slave module to be manually connected to the transport
does not really add to the user experience. This might later prove be a silly
choice, and it's against the rules of the Zoia where everything is a module,
let's see how this holds over time.

**Options**

- **meter beats:** 1, 2, 3, 4 (default), 5, 6, 7, 8 — Top of meter. Latest requested meter takes effect on the next old downbeat, or reset.
- **meter note:** 2, 4 (default), 8, 16 — Bottom of meter. A stopped Transport keeps its old meter until reset or the next downbeat.
- **transport:** A (default), B, C, D, E, F, G, H, I, J, K, L, M, N, O, P — Named Transport A to P. Use the same ID on master and readers; one master per ID.
- **clock:** CV (default), tap, midi in, midi out — CV sets rate. Tap aligns each quarter pulse; three taps set tempo. MIDI in follows transport. MIDI out sends clock while running.

**Jacks**

- **tempo** (CV input) — Stock exponential rate CV. 20 to 300 BPM, default 66. Click for BPM, Hz or ms. Turn left again at minimum for zero bias.
- **run** (CV input) — Press to toggle. Right runs, left stops. Defaults running. Set stopped for an external gate. Threshold 0.5.
- **reset** (CV input) — Press the encoder or send a rising gate at 0.5 to return to zero and apply the requested meter.

### Sync LFO

Transport-synced modulation and trigger pulses.

This is a LFO (low frequency oscillator) that slaves to the transport: it runs
when the transport runs and stops when the transport stops, it always is synced
to the Transport's time and phase. Set both modules to the same transport
(A by default); no timing cable is needed.

The options allow you to set a division and multiplication factor for the LFO
with respect to the transport time beat, so for example you can make the LFO
make 7 cycles for every 3 transport cycles for your grooviest polyrythm
cravings.

Set the output wave shape to 'trigger' for a single-block trigger pulse to
drive and sync other modules like your loopers, samplers, sequencers, etc.

**Options**

- **note:** 1/4 (default), bar, 1/1, 1/2, 1/8, 1/16, 1/32 — Bar follows meter; all note lengths follow quarter time.
- **mul:** 1 (default), 2, 3, 4, 5, 6, 7, 8 — Cycles per span of div selected notes.
- **div:** 1 (default), 2, 3, 4, 5, 6, 7, 8 — Span in the selected note or bar units.
- **wave:** saw (default), triangle, square, trigger, sine — Unipolar saw, triangle, square (50% duty), one-block trigger, or sine.
- **transport:** A (default), B, C, D, E, F, G, H, I, J, K, L, M, N, O, P — Named Transport A to P. Use the same ID on master and readers; one master per ID.

**Jacks**

- **out** (CV output) — Unipolar CV. Continuous waves hold phase while stopped; trigger stays low. Zero without valid time.
