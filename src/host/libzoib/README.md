# libzoib

The `libzoib` library is the translation layer between software running on your
PC and the ZoiB firmware inside the Zoia pedal. ZoiB adds an extension to the
Zoia MIDI protocol running on the pedal, and dispatches messages to and from
the installed packages.

## Interfacing

`libzoib` is a straightforward portable C library, and it does not know about
MIDI interfaces or platform specifics.

To talk to ZoiB on the pedal, link your app to `libzoib` and implement the MIDI
`send` and `receive` functions for your platform, instantiate a `zoib_session`
with `zoib_create()`, and then call the functions in the lib to do the actual
work to talk to the pedal. Calls into libzoib will dispatch your MIDI send and
receive functions, and return only when done. Retries and timeouts apply, so a
call can take up to a few hundred ms worst case, if that's a problem you might
want to consider moving communication off your main thread.

The current protocol is strictly sync: the host sends a request, the pedal
responds. Things that require continues watching of the pedal state (remote
display, live patching etc) do this with a periodic poll. Future versions might
add an unsollicited or async extension to the protocol when the polling
overhead becomes a bottleneck.

## ZoiB package APIs

Refer to `libzoib.h` for details of how to talk to the various packages and
subsystems in the pedal. The `zoib` command line tool is built around this
lib as well, so this is your first go to reference to see how stuff works.


## ZoiB MIDI protocol

ZoiB sends requests and replies as MIDI SysEx messages:
`F0 7D 5A 32 <7-bit packed body> F7`. The body contains a service ID and
flags, a sequence number, up to 89 bytes of payload and a CRC-16.

The request payload starts with the service version and operation code.
The pedal replies with the same service ID and sequence number, returning
result data or an error code. If a reply times out, `libzoib` can resend
the same request without changing its sequence number.

See [zlink.h](../../shared/wire/zlink.h) for the wire format and
[session.cc](session.cc) for request and reply handling.

Ideally, you should never need to implement the MIDI protocol layer to talk to
the ZoiB firmware, as this is the task of `libzoib`.
