# Mixxx mapping for CDJAY

The Pico presents itself as a Pioneer CDJ-850. These two files are the CDJ-850
mapping from Mixxx with our changes:

- extra notes for Play/Cue (0x3C, 0x3D) and a deck 3 section
- `Pioneer-CDJ-850-scripts.js` sends deck 1's BPM (pitch applied) back to the
  Pico as BPM x 10 in CC 0x60 (high 7 bits) and CC 0x61 (low 7 bits), so the
  CDJ-800 display shows the real BPM
- exact tempo from the CDJ: CC 0x62 (range in %), CC 0x63/0x64 (tempo in
  hundredths of a percent + 8192)
- Vinyl mode: Note 0x20 = hand on the jog plate (scratch), CC 0x10 = scratch
  movement
- panel lights: Mixxx sends Play, Cue, Rev, loop, hot cue and keylock state
  back on the button's own note; CC 0x52 = deck playing (turns the jog ring)
- browse mode (MEMORY): Note 0x34 opens/closes the big library view, the jog
  scrolls (CC 0x4F), Play/Cue loads (Note 0x33), FOLDER >/< (Notes 0x73/0x74)
  move between sidebar and track list

Decks 1 and 2 are fully mapped: pick the deck on the panel with DELETE + CALL
< / > (MIDI channel 1 = deck 1, 2 = deck 2). Channels 3 and 4 only have the
stock CDJ-850 controls.

This is the only mapping: Mohamed's "CDJay CDJ-850" mapping was merged into it.

Install: copy both files into Mixxx's user controllers folder, then restart
Mixxx and pick "Pioneer CDJ-850" in Preferences > Controllers.

- macOS: `~/Library/Containers/org.mixxx.mixxx/Data/Library/Application Support/Mixxx/controllers/`
- Linux: `~/.mixxx/controllers/`
- Windows: `%LOCALAPPDATA%\Mixxx\controllers\`

Set Mixxx's pitch range (Preferences > Decks) to match the CDJ: +-6 % by default.
