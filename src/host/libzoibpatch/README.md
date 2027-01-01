# Libzoibpatch

If you're writing a patch editor for the Zoia, `libzoibpatch` keeps track of
what's in the current patch on the pedal. It builds on
[libzoib](../libzoib/README.md), so you use the same MIDI connection to read
the patch and make changes to it.

See [zoibpatch.h](include/zoibpatch.h) for the API. The `zoib patch` command
uses both libraries. See [session.cc](../zoib/session.cc) for the polling loop
and [graph.cc](../zoib/graph.cc) for the editing commands.

## Interfacing

Link your app to both libraries. Once you have a `zoib_session`, call
`zoib_patch_create()` to get a handle to the patch and pass that to
`zoibpatch_create()` to set up the model.

Call `zoibpatch_poll()` periodically. The first call reads the modules, their
jacks, the knob settings and the connections between modules. Subsequent calls
check with the pedal what needs reading again. You can ask for a list of
changes as well, so turning a knob on the pedal doesn't mean you have to
redraw the whole patch. The view and the list of changes are valid until the
next poll or until you destroy the model.

## Editing a patch

You make changes on the pedal itself, using `libzoib`. For example, to turn a
knob, pass `zoib_patch_set_at()` the new setting, the old setting and the patch
revision you got from the last poll. If somebody turned the knob or loaded
another patch in the meantime, the pedal can refuse the change. Poll again to
see what's there.



