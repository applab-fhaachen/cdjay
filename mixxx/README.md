# Mixxx mapping for CDJAY

The Pico presents itself as a Pioneer CDJ-850. These two files are the CDJ-850
mapping from Mixxx with our changes:

- extra notes for Play/Cue (0x3C, 0x3D) and a deck 3 section
- `Pioneer-CDJ-850-scripts.js` sends deck 1's BPM (pitch applied) back to the
  Pico as BPM x 10 in CC 0x60 (high 7 bits) and CC 0x61 (low 7 bits), so the
  CDJ-800 display shows the real BPM

Install: copy both files into Mixxx's user controllers folder, then restart
Mixxx and pick "Pioneer CDJ-850" in Preferences > Controllers.

- macOS: `~/Library/Containers/org.mixxx.mixxx/Data/Library/Application Support/Mixxx/controllers/`
- Linux: `~/.mixxx/controllers/`
- Windows: `%LOCALAPPDATA%\Mixxx\controllers\`

Set Mixxx's pitch range (Preferences > Decks) to match the CDJ: +-6 % by default.
