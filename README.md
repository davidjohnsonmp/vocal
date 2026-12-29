# Conservative by Hiccup Audio

A pitch editor for vocals, as an Audio Unit for Logic Pro. It shows what was sung as notes, and lets you put each one right by hand or all of them with one button. A VST3 comes along for other hosts.

![The window](docs/screenshot.png)

## Install

Download the `.pkg` from the [Releases page](https://github.com/davidjohnsonmp/vocal/releases). It isn't signed with a paid Apple Developer ID, so macOS stops it the first time: open **System Settings > Privacy & Security** and choose **Open Anyway**.

It needs macOS 10.15 or later, and runs natively on Apple silicon and Intel Macs. Every push to `main` builds an installer and replaces the one marked "latest build".

**Coming from version 1?** Version 2 replaces it in all your projects. Your pitch edits are kept, but the denoiser, the EQ and the air controls are gone, so those projects will sound different. Export finished tracks as audio **before** you install. The [changelog](CHANGELOG.md) has the details.

If the window still says 1.0.0 afterwards, there is an old copy in your own library folder. Delete `Conservative.component` in `~/Library/Audio/Plug-Ins/Components` and open Logic again.

## Use it

1. Put it **first** on the vocal track, before any other effect.
2. Press **Transfer**, play the vocal from start to end, and stop. You can also drop an audio file on the window: it starts where the playhead is.
3. Check the key. It is a guess from the notes. Then press **Correct**, or drag single notes.
4. Play in Logic as usual. Your changes are heard at once, and there is no added delay.

Click a note to choose it, with Shift or Command to add more, or drag a net around several. Without a choice, the controls work on all notes.

| Control | What it does |
| --- | --- |
| **Correct pitch** | Puts notes on the key. **Centre** is how far they go to the right pitch, **Drift** is how much slow wandering is taken out. Vibrato stays. |
| **Pitch** | Moves notes. In the roll, drag them: they land on the key, or anywhere if you hold Option. |
| **Vibrato** | How wide the vibrato is, from none to double. |
| **Drift** | How much a held note wanders. Zero holds it still. |
| **Formant** | Makes the voice smaller or larger. The pitch stays. |
| **Level** | How loud notes are. |
| **Split, Merge** | Cut a note in two where you click, or join chosen notes that touch. |
| **Reset** | Puts notes back as they were sung. |
| **Play** | Plays from the mark while Logic stands still. Click above the notes to move the mark. |
| **Bypass** | Plays the track as it was. You can automate it. |

- Double-click a note to put it on the key, or a number to type.
- The up and down arrow keys move chosen notes along the key, with Option by 0.1 semitones. Left and right go to the next note.
- Command-Z and Shift-Command-Z undo and redo. Command-A chooses all.
- Hold Command and scroll, or pinch, to zoom. With Option it zooms the pitch.

Good to know:

- **It plays its own copy of the vocal**, at the place in the song it came from. If you move or cut the region in Logic, transfer it again.
- The copies are in `~/Library/Application Support/Hiccup Audio/Conservative/Clips`. The project only holds your edits, so take that folder along to another Mac.
- One vocal per instance, up to 20 minutes, one voice at a time. It doesn't take chords or choirs apart.
- It doesn't change timing.

## How good is it?

These figures come from recordings and synthetic voices on Linux. They say how close the result is to what it should be. They don't say how it sounds.

**Real voices, moved and moved back.** What is left is the damage of two passes. Distance from the original in dB, lower is better:

| | Version 1 | Version 2 | Praat (PSOLA) |
| --- | --- | --- | --- |
| Male singer, +2 semitones | 2.12 | **1.97** | 2.28 |
| Male singer, +5 | 2.69 | **2.31** | 2.95 |
| Male singer, −4 | 1.88 | **1.81** | 2.37 |
| Soprano, +2 | 8.50 | **5.84** | 12.45 |
| Soprano, +5 | 11.67 | **7.30** | 14.85 |
| Soprano, −4 | 10.39 | **6.87** | 10.49 |

- Notes land within half a cent of where you put them, on synthetic voices.
- Where nothing is changed, you hear the recording itself, sample for sample.
- While it plays, it uses 0.015 % of one processor core, where version 1 used 2.5 to 2.8 %. Ten seconds of singing take about 0.2 s to analyse and 0.2 s to render, in the background.
- It is not better everywhere. On synthetic voices, version 2 leaves more noise between the harmonics below 4 kHz than version 1 or Praat (2.8 dB off, against 1.5). By a second measure, the difference between the two spectra, version 1 came closer on the male singer at +5 (36 % off, against 40).

It has **not** been compared with Melodyne. The tools follow Melodyne's published manuals. None of its code or artwork is in here.

Melodyne is a trademark of Celemony Software GmbH. Conservative is not made, approved or sponsored by them.

## For developers

    cmake -S . -B build && cmake --build build
    ctest --test-dir build

`source/engine` is plain C++ with no framework:

- `Tracker` finds the pitch, 200 times a second, and the phrases.
- `Voice` finds each cycle of the voice to a fraction of a sample, and takes it apart into harmonics and breath. The harmonics are played back at the new pitch, each as loud as the mouth would let it out there, and the breath is put back on top. It reads the whole recording, before and after each moment, which is why it can't be used live.
- `Notes` finds the notes, and turns edits into curves of pitch, formant and level.

`source/plugin` is the plug-in. All the work is done on one background thread, which sleeps until something changes. The audio thread only copies samples.

`conservative-render in.wav out.wav "A minor"` runs it on a file. Without arguments it lists the settings.

The FFT, the WAV helpers, the typeface and the installer script come from [hiccup-core](https://github.com/davidjohnsonmp/hiccup-core), which every Hiccup Audio plug-in shares. CMake fetches it at the commit pinned in `CMakeLists.txt`.

The code is under the GNU AGPL v3, as the free JUCE licence requires. The typeface is based on Josefin Sans, under the SIL Open Font License. Its licence, and those of the parts that JUCE brings, are in `packaging/macos/resources/THIRD-PARTY-NOTICES.txt` and inside both plug-ins, under `Contents/Resources`.
