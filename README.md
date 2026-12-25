# FH Hue

Moves every note into your key, even in chords and full samples. Part of [Faderhaus](https://github.com/Faderhaus-vst/faderhaus), the free open-source plugin suite. The easiest way to install it is the Faderhaus app.

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/Z6C22C3YPM)

![FH Hue](docs/screenshot.png)

FH Hue listens to every semitone separately. Notes outside the key are moved to the nearest note of the key, notes inside the key pass through unchanged. **Color** then lets the key ring along like strings, from a soft shine to noise that turns into a chord.

- **Key** and 21 scales and chords, or click the notes in the color wheel to build your own scale. **Key Sync** takes the key from FH Key Finder, **MIDI** takes it from the notes you play.
- **In Key** sets how much is moved, **Snap** puts every note exactly on pitch, **Punch** keeps attacks crisp, **Direction** moves up, down or to the nearest note.
- **Color** with Decay, Tone, Width and Gate.
- **Range** limits the frequencies that are processed.
- Quality: Live (0 ms), Balanced (43 ms) or High (85 ms).

VST3, Windows and Linux. English by default, German can be set in the Faderhaus app.

## Build

Requirements: Windows 10/11, Visual Studio 2022 (Desktop development with C++), CMake 3.22 or newer, Git.

```
git clone --recursive https://github.com/Faderhaus-vst/fh-hue.git
cd fh-hue
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

On Linux, JUCE needs `linux/patches/juce-9.0.5.patch` from Faderhaus-vst/faderhaus.

`kit/` and `design/` are copies of the shared plugin kit and design system.

## License

FH Hue is licensed under the [GNU Affero General Public License v3.0](LICENSE). It uses [JUCE](https://github.com/juce-framework/JUCE) (AGPLv3 / commercial dual licence) as a git submodule in `libs/JUCE`.

**Deutsch:** Rückt jeden Ton in die Tonart, auch in Akkorden und ganzen Samples, und lässt die Tonart als Farbe nachklingen. 21 Skalen und Akkorde oder eigene Skala per Klick in den Farbkreis, Tonart von FH Key Finder oder per MIDI, Einrasten, Punch, Farbe mit Ausklang, Klang, Breite und Gate. Latenz 0, 43 oder 85 ms.
