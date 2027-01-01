# zoib(1) -- ZoiB command line tool

<!-- TODO: purpose, prerequisites and offline use -->

<!-- TODO: argument notation and option scope -->

<!-- BEGIN zoib manual -->

## SYNOPSIS

    zoib <command> [options] [<argument>...]
    zoib help [<command>]
    zoib help -a

## HELP OPTIONS

* `-a, --all`: List all commands

## GLOBAL OPTIONS

* `-d, --dev <device>`: Raw MIDI path, unix:PATH or 'jack:SOURCE\|DESTINATION' (ZOIB_DEV; default: first raw port)
* `-c, --channel <n>`: Panel MIDI channel, 1..16 (default: 1)
* `--tries <n>`: Total attempts, 1..1000 (default: 5)
* `-t, --timeout <seconds>`: Reply timeout, 0.001..60 (default: 0.5)
* `-h, --help`: Show help
* `-v, --verbose`: MIDI byte trace on stderr

## COMMANDS

* `zoib ping [options]`: check MONITOR connectivity

* `zoib status [options]`: show firmware, counters and active packages

* `zoib reset [options]`: reboot; unsaved edits and packages loaded into RAM are lost

<!-- TODO: reset effects and risks -->

* `zoib metrics [options] [<filter>]`: show package metrics

  * `[<filter>]`: Case-insensitive substring of PACKAGE.name.

### zoib pkg

ZoiB packages

* `zoib pkg info [options] <file>`: inspect a local .zpk file

  * `<file>`: Path to a local .zpk file. No pedal required.

* `zoib pkg load [options] <file>...`: load .zpk files into RAM

  * `<file>...`: Local .zpk files in load order, dependencies first.

Packages loaded into RAM are lost on reboot. To load them at startup,
copy the .zpk files to /ZOIB on the SD card.

### zoib midi

MIDI ports

Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.
JACK device order: pedal output, pedal input

* `zoib midi list [options] [raw|jack]`: list MIDI sources and destinations

  * `[raw|jack]`: MIDI backend (default: raw).

### zoib sd

SD files in /ZOIB

names up to 63 ASCII characters; reply timeout \<= 0.5 s

* `zoib sd ls [options]`: list SD filenames and sizes

* `zoib sd stat [options] <name>`: show SD file size

  * `<name>`: Filename in /ZOIB on the SD card, without the path.

* `zoib sd get [options] <name> <file>`: copy an SD file to a local file

  * `<name>`: Filename in /ZOIB on the SD card, without the path.
  * `<file>`: Local destination path. Must not already exist.

* `zoib sd put [options] <file> [<name>]`: copy a local file to the SD card

  * `<file>`: Local source file.
  * `[<name>]`: Filename in /ZOIB (default: local filename). Overwrites any existing file.

* `zoib sd rm [options] <name>`: delete SD file

  * `<name>`: Filename in /ZOIB on the SD card, without the path.

### zoib panel

front panel

* `zoib panel display [options]`: show or stream the pedal display

  * `-f, --format braille`: snapshot (default)
  * `-f, --format y4m`: stream, 10 fps

<!-- TODO: display requirements, output and player example -->

* `zoib panel state [options]`: show LEDs and handlers (requires panel.zpk)

* `zoib panel press [options] <key>...`: press keys and release in reverse order

  * `<key>...`: Distinct grid keys (0..39) or named controls.

keys: 0..39, shift, back, page-left, page-right, encoder-push,
      stomp-left, stomp-middle, stomp-right
gestures: unacknowledged MIDI CC; shift precedes other keys

* `zoib panel down [options] <key>`: hold a key until 'panel up'

  * `<key>`: Grid key (0..39) or named control such as shift.

* `zoib panel up [options] <key>`: release a key

  * `<key>`: Grid key (0..39) or named control such as shift.

* `zoib panel turn [options] <detents>`: turn the encoder (-64..63)

  * `<detents>`: Encoder steps. Negative turns counterclockwise.

* `zoib panel stomp [options] left|middle|right`: press and release a footswitch

  * `left|middle|right`: Choose one footswitch by position.

* `zoib panel bypass [options] engage|bypass|toggle`: set or toggle bypass

  * `engage|bypass|toggle`: Turn the effect on, off, or reverse its state.

### zoib patch

* `zoib patch [options]`: edit the live patch

stdin: commands; stdout: patch events
Offline: zoib help patch commands

* `zoib patch get [options] <file>`: live patch to local 32768-byte file; overwrites target

  * `<file>`: Local output path. Includes unsaved edits.

* `zoib patch put [options] <file>`: trusted 32768-byte file to live patch; unsaved edits discarded, not saved

  * `<file>`: Local ZOIA patch in SD card format (.bin).

### zoib nam

A2-Lite models

48 kHz A2-Lite or a container with one Lite model.
Copy the result to /ZOIB on your SD card.

* `zoib nam compile [options] <capture.nam> <file.ZNA>`: prepare a new A2-Lite file for SD

  * `<capture.nam>`: Path to the local Neural Amp Modeler capture.
  * `<file.ZNA>`: New local output file with a .ZNA extension.

### zoib ir

impulse responses

8-192 kHz WAV, max 30 sec.
Copy the result to /ZOIB on your SD card.

* `zoib ir compile [options] <impulse.wav> <file.ZIR>`: prepare a new IR file for SD

  * `<impulse.wav>`: Path to the local WAV impulse response.
  * `<file.ZIR>`: New local output file with a .ZIR extension.

## DEVELOPER COMMANDS

### zoib live

native DSP modules

* `zoib live list [options]`: list function IDs, options and jacks

* `zoib live run [options] <fid>`: run a single module at 48 kHz

  * `<fid>`: Numeric module function ID from zoib live list.

  * `-b, --backend <name>`: Audio backend (default: jack)
  * `-n, --name <name>`: Audio client name
  * `-o, --option <index>=<n>`: Module option (repeatable)
  * `-k, --knob <index>=<n>`: Initial knob value, 0..65535 (repeatable)

<!-- TODO: FID and index selection -->

<!-- END zoib manual -->

<!-- TODO: exit status and diagnostics -->
