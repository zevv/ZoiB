# TODO

## Before release

- [x] **Complete the SD change.** `3761405` removed the old backend but left
  `src/firmware/boot/fs.c`, `src/firmware/boot/fs.h`, `src/firmware/include/zfs.h`
  and `test/sd.c` untracked. Verify `make -C src pedal linux` from a clean checkout.
- [ ] **Keep the PATCHMID regression test.** `test_live_edits_off_grid` passes but
  is still uncommitted in the integration suite. It covers deleting a focused
  oscillator after turning the encoder and using the encoder again afterwards.

## Bugs

- [ ] **IR Room fails to allocate after NAM.** On an empty patch, insert NAM,
  let it load, delete it, then insert IR Room. Status is `-0.0625` (`ENOMEM`)
  before any SD access. IR Room works on a fresh boot. Reproduced in the
  emulator on `3c2a232`, before the SD changes. Compare free L1 blocks before
  and after NAM teardown. Verify repeated swaps without rebooting.

## Verification

- [ ] **SD card replacement on hardware.** Swap cards while idle. Try `sd ls`,
  `sd get`, `sd put`, NAM and IR Room each as the first access after a swap,
  without opening the stock SD browser. Check that the new card is used and
  measure first-reply latency. Default retries passed in the emulator;
  `--tries 1` timed out during recovery.
- [ ] **NAM accuracy at low input levels.** The 5153 capture measured 20.2 dB
  SNR against upstream at −20 dB input. Ask Tony for a failing capture and
  before/after results on identical input not used for calibration. Establish
  an audible or measurable improvement before changing the compiler.

## Documentation

- [ ] **SDK:** update `src/host/libzoib/include/zoib.h` to distinguish live
  edits from whole-patch transfers, and idle card swaps from removal during I/O.
- [ ] **CLI manual:** fill the six gaps in `doc/zoib.md` at their source:
  purpose and prerequisites, argument notation, reset risks, display examples,
  FID and index selection, and exit status. Regenerate the manual.
- [ ] **Design backlog:** check open actions against current code and tests.
  The `.ZIR` picker, for example, is already implemented.

## Later

- [ ] **`zoib sd rm`.** Delete a file in `/ZOIB`: scan and verify as for an
  overwrite, free the chain with stock truncate, then write `0xE5` into the
  short slot and each long-name slot. Stock has no delete; its rename marks
  slots the same way (0x17114). Stock never reuses `0xE5` slots, so a delete
  frees data space but no directory slots. No user on the pedal needs it yet.
