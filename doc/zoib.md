# zoib(1) -- ZoiB command line tool

<!-- TODO: purpose, prerequisites and offline use -->

<!-- TODO: argument notation and option scope -->

<!-- BEGIN zoib manual -->

## SYNOPSIS

    zoib <command> [options] [args]
    zoib help [options] [<command> [<subcommand>]]

* `-a, --all`: show complete help for all commands

## GLOBAL OPTIONS

* `-d, --dev <device>`: Raw MIDI path, unix:PATH or 'jack:SOURCE\|DESTINATION' (ZOIB_DEV; default: first raw port)
* `-c, --channel <n>`: Panel MIDI channel, 1..16 (default: 1)
* `--tries <n>`: Total attempts, 1..1000 (default: 5)
* `-t, --timeout <seconds>`: Reply timeout, 0.001..60 (default: 0.5)
* `-h, --help`: show help
* `-v, --verbose`: MIDI byte trace on stderr

## COMMANDS

* `zoib ping [options]`: monitor request and reply

* `zoib status [options]`: firmware, counters and active packages

* `zoib reset [options]`

<!-- TODO: reset effects and risks -->

* `zoib install [options] <file>...`: install a .zpk file into RAM

ZPKs are the apps of the ZoiB system; these can be put on your ZoiA
either by placing them on SD card in the \\zoib directory, or by using
the \`zoib install\` command. Note that installing this way only copies
the files on your device until the next reboot. For a permanent install
copy the files on SD instead.

* `zoib metrics [options] [<filter>]`: package metrics

### zoib midi

MIDI ports

Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.
JACK device order: pedal output, pedal input

* `zoib midi list [options] [raw|jack]`: MIDI sources and destinations (default: raw)

### zoib sd

SD files in /zoib

names up to 63 ASCII characters; reply timeout \<= 0.5 s

* `zoib sd ls [options]`: filenames and sizes

* `zoib sd stat [options] <name>`: file size

* `zoib sd get [options] <name> <file>`: SD file to local file

* `zoib sd put [options] <file> [<name>]`: local file to SD file

* `zoib sd rm [options] <name>`: delete SD file

### zoib panel

front panel

* `zoib panel display [options]`

  * `-f, --format braille`: snapshot (default)
  * `-f, --format y4m`: stream, 10 fps

<!-- TODO: display requirements, output and player example -->

* `zoib panel state [options]`: LEDs and handlers (requires panel.zpk)

* `zoib panel press [options] <key>...`: chord press, reverse-order release

keys: 0..39, shift, back, page-left, page-right, encoder-push, stomp-left, stomp-middle, stomp-right
gestures: unacknowledged MIDI CC; shift precedes other keys

* `zoib panel down [options] <key>`: key held until 'up'

* `zoib panel up [options] <key>`: key release

* `zoib panel turn [options] <detents>`: encoder rotation (-64..63)

* `zoib panel stomp [options] left|middle|right`: footswitch press and release

* `zoib panel bypass [options] engage|bypass|toggle`: bypass state change

### zoib patch

* `zoib patch [options]`: stdin: commands; stdout: patch events

Offline: zoib help patch commands

* `zoib patch get [options] <file>`: live patch to local 32768-byte file; overwrites target

* `zoib patch put [options] <file>`: trusted 32768-byte file to live patch; unsaved edits discarded, not saved

### zoib nam

compile A2-Lite model

48 kHz A2-Lite or a container with one Lite model.
Copy the result to \\ZOIB on your SD card.

* `zoib nam compile [options] <capture.nam> <file.ZNA>`: prepare a new A2-Lite file for SD

### zoib ir

compile impulse response

8-192 kHz WAV, max 30 sec.
Copy the result to \\ZOIB on your SD card.

* `zoib ir compile [options] <impulse.wav> <file.ZIR>`: prepare a new IR file for SD

## DEVELOPER COMMANDS

### zoib live

native DSP modules

* `zoib live list [options]`: function IDs, options and jacks

* `zoib live run [options] <fid>`: single module at 48 kHz

  * `-b, --backend <name>`: Audio backend (default: jack)
  * `-n, --name <name>`: Audio client name
  * `-o, --option <index>=<n>`: Module option (repeatable)
  * `-k, --knob <index>=<n>`: Initial knob value, 0..65535 (repeatable)

<!-- TODO: FID and index selection -->

<!-- END zoib manual -->

<!-- TODO: exit status and diagnostics -->
