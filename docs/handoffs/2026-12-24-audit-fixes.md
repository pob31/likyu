# Handoff: the audit of 0.1.1, fixed

2026-12-24. The findings are in `docs/audits/2026-12-24-audit.md`, and keep its numbers here. All 36 are
fixed on `main`, **18** by the author's decision of the same day, and released as 0.1.2. The published
0.1.0 and 0.1.1 still have them.

## For the author

- **18, the tail.** Decided: a constant 5 s. It was proposed on the audit's figure, 4.4 s for 60 dB at
  Q 40 and 20 Hz, which left out that a proportional bell's poles are sharper by its boost. Measured
  since: at +30 dB there the ring is only 12 dB down after 5 s, and takes 25 s. 5 s covers every band
  but narrow proportional boosts under 110 Hz. A longer constant would cover them, and keep idle
  instances running as long.
- **2, the glibc floor.** The tarball is now built on Ubuntu 22.04 and needs glibc 2.35 and
  GLIBCXX 3.4.30 at most; `installer/build-tarball-linux.sh` refuses a binary that asks for more. The
  floor was chosen by the implementer. A lower one needs an older system to build on.
- **30, keyboard.** The controls are named, valued and operable through the accessibility tree. They take
  no keyboard focus, on purpose: a plugin that takes it takes the host's keys (space, record). So the
  editor cannot be driven with the Tab key.

## What changed that is heard, seen or saved

- A NaN or Inf sample is heard for a control step instead of until reset (1, 3).
- A Track band locks on a component inside its range wherever its third octave is centred (4), does not
  jump when its Frequency is moved at rest (15), and stays inside a range moved during the Hold (16).
- LV2 has no Bypass parameter of its own; the host's enabled port is the bypass (5).
- A band's channels: an edit is refused while the layout has no channel (6), marks the session changed
  (7), and an action that changes nothing keeps the lists of another layout (10). The lists of surplus
  bands are kept (20).
- Text with no number in it leaves the parameter as it is (8).
- A state larger than 256 KiB is not read (23).
- A lookahead change arriving on the audio thread is reported to the host by a 100 ms message-thread
  timer; the delay itself changes at once (17).
- The spectrum falls and the meters rest 200 ms after the host stops processing (26).

## Build and release

- Actions are pinned to commits, pluginval to SHA-256 (`scripts/get-pluginval.sh`). Its release page
  gives no digest: the hashes are those of the files as downloaded on 2026-12-24.
- `release.yml`: the notary key exists for the packaging step alone, the keychain is deleted after it,
  and each installer is uploaded before pluginval runs. Run by hand on 2026-12-24:
  signed, notarised, installed and validated on the three platforms.
- The Windows installer carries Microsoft's `vc_redist.x64.exe` and runs it when the runtime is missing
  or older than the one built with. The build fails on an import that neither Windows nor the runtime
  brings.
- `THIRD_PARTY_LICENCES.txt` is generated from JUCE's sources by `scripts/third-party-licences.py`;
  CI checks it against the pin. Run it again after moving the JUCE pin.
- CI has a job on Ubuntu 22.04: the `strict` preset, the suites, then the tarball, installed.
- `malloc` is counted on Linux and in Windows Debug, not on macOS (31). `bench.decay` and
  `bench.decaymodes` run in Release only (33).

## Not tried

No real host, touch screen or screen reader; macOS Shift + wheel (29); the Windows installer on a
machine without the runtime.
