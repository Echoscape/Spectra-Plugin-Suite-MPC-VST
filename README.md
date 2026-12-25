# ECHOSCAPE Spectra Plugin Suite

Four spectral effects for **Akai MPC standalone** (MPC OS 3.10.1+), with Windows VST3 and CLAP versions. Version 1.2.0: redesigned touchscreens with a live spectrum display.

| | Plugin | What it does |
|---|---|---|
| ![](plugins/Spectra%20Phase/art/browser-tile-270x110.png) | **Spectra Phase** | Stereo spectral phaser: tempo-synced notches swept through the spectrum |
| ![](plugins/Spectra%20Resynth/art/browser-tile-270x110.png) | **Spectra Resynth** | Spectral resynthesis: morph, re-pitch and freeze a sound's partials |
| ![](plugins/Spectra%20Shape/art/browser-tile-270x110.png) | **Spectra Shape** | Spectral shaping: tilt, contrast, blur, gate and warp the spectrum |
| ![](plugins/Spectra%20Verb/art/browser-tile-270x110.png) | **Spectra Verb** | Spectral reverb with bloom, shimmer and freeze |

## Download

Each plugin has four zips in `releases/`:

| Zip | For |
|---|---|
| `..._MPC_Gen1_32bit.zip` | MPC X / X SE, Live, Live II, One, One+, Key 61, Key 37, Force (32-bit) |
| `..._MPC_Gen2_64bit.zip` | MPC Live III, MPC XL (64-bit); effects also run on the MPC Sample |
| `..._Windows_VST3.zip` | 64-bit Windows 10/11 VST3 hosts |
| `..._CLAP_Windows_Linux.zip` | 64-bit CLAP hosts on Windows and Linux (Bitwig, Reaper, FL Studio, Studio One...) |

- **Spectra Phase:** [MPC Gen1 32bit](releases/Spectra_Phase_1.2.0_MPC_Gen1_32bit.zip) · [MPC Gen2 64bit](releases/Spectra_Phase_1.2.0_MPC_Gen2_64bit.zip) · [Windows VST3](releases/Spectra_Phase_1.2.0_Windows_VST3.zip) · [CLAP Windows Linux](releases/Spectra_Phase_1.2.0_CLAP_Windows_Linux.zip)
- **Spectra Resynth:** [MPC Gen1 32bit](releases/Spectra_Resynth_1.2.0_MPC_Gen1_32bit.zip) · [MPC Gen2 64bit](releases/Spectra_Resynth_1.2.0_MPC_Gen2_64bit.zip) · [Windows VST3](releases/Spectra_Resynth_1.2.0_Windows_VST3.zip) · [CLAP Windows Linux](releases/Spectra_Resynth_1.2.0_CLAP_Windows_Linux.zip)
- **Spectra Shape:** [MPC Gen1 32bit](releases/Spectra_Shape_1.2.0_MPC_Gen1_32bit.zip) · [MPC Gen2 64bit](releases/Spectra_Shape_1.2.0_MPC_Gen2_64bit.zip) · [Windows VST3](releases/Spectra_Shape_1.2.0_Windows_VST3.zip) · [CLAP Windows Linux](releases/Spectra_Shape_1.2.0_CLAP_Windows_Linux.zip)
- **Spectra Verb:** [MPC Gen1 32bit](releases/Spectra_Verb_1.2.0_MPC_Gen1_32bit.zip) · [MPC Gen2 64bit](releases/Spectra_Verb_1.2.0_MPC_Gen2_64bit.zip) · [Windows VST3](releases/Spectra_Verb_1.2.0_Windows_VST3.zip) · [CLAP Windows Linux](releases/Spectra_Verb_1.2.0_CLAP_Windows_Linux.zip)

## Install

**MPC standalone.** Pick the zip for your MPC: **Gen1** for the 32-bit models (MPC X, X SE, Live, Live II, One, One+,
Key 61, Key 37, Force), **Gen2** for the 64-bit ones (MPC Live III, MPC XL). Copy the folder `ECHOSCAPE - VST - <name>`
into a folder named `VST2 Plugins` at the top of a USB drive or SD card. The MPC needs **MPC OS 3.10.1 or later** with
**Preferences > Enhancements (Beta) > Enable Enhancements and External Plugin Support** turned on. Restart the MPC.

**Windows VST3.** Copy `<name>.vst3` into `C:\Program Files\Common Files\VST3\` and rescan.

**CLAP.** Windows: copy the `.clap` from `Windows\` into `C:\Program Files\Common Files\CLAP\`.
Linux: copy the one from `Linux/` into `~/.clap/`. Rescan.

The desktop versions run the same sound engine at the MPC's 44.1 kHz inside any project rate (with a small, reported
latency) and use your DAW's own controls: there is no custom window and no live display.

## Spectra Phase

Stereo spectral phaser: tempo-synced notches swept through the spectrum.

![Spectra Phase on the MPC](plugins/Spectra%20Phase/art/mpc-screen.png)

| Control | Range / choices | Default |
|---|---|---|
| Output | continuous | 0.0 dB |
| Rate | 8 Bars, 4 Bars, 2 Bars, 1 Bar, 1/2, 1/4, 1/8, 1/16 | 2 Bars |
| Motion | Up, Down, Sweep | Up |
| Notches | continuous | 1.5 /oct |
| Depth | continuous | 85 % |
| Width | continuous | 40 % |
| Resonance | continuous | 25 % |
| Low | continuous | 80 Hz |
| High | continuous | 14000 Hz |
| Spread | continuous | 25 % |
| Smear | continuous | 30 % |
| Mix | continuous | 100 % |

## Spectra Resynth

Spectral resynthesis: morph, re-pitch and freeze a sound's partials.

![Spectra Resynth on the MPC](plugins/Spectra%20Resynth/art/mpc-screen.png)

| Control | Range / choices | Default |
|---|---|---|
| Output | continuous | 0.0 dB |
| Morph X | continuous | 0 |
| Morph Y | continuous | 0 |
| Pitch | continuous | 0 st |
| Formant | continuous | 0 st |
| Partials | All, 64, 32, 16, 8, 4 | All |
| Detail | continuous | 40 % |
| Freeze | Off, On | Off |
| Mix | continuous | 100 % |

## Spectra Shape

Spectral shaping: tilt, contrast, blur, gate and warp the spectrum.

![Spectra Shape on the MPC](plugins/Spectra%20Shape/art/mpc-screen.png)

| Control | Range / choices | Default |
|---|---|---|
| Output | continuous | 0.0 dB |
| Tilt | continuous | 0.0 dB/o |
| Contrast | continuous | 0 |
| Blur | continuous | 0 % |
| Gate | continuous | -90 dB |
| Tame | continuous | 0 % |
| Warp | continuous | 0 |
| Shift | continuous | 0 Hz |
| Low Cut | continuous | 20 Hz |
| High Cut | continuous | 20000 Hz |
| Mix | continuous | 100 % |

## Spectra Verb

Spectral reverb with bloom, shimmer and freeze.

![Spectra Verb on the MPC](plugins/Spectra%20Verb/art/mpc-screen.png)

| Control | Range / choices | Default |
|---|---|---|
| Output | continuous | 0.0 dB |
| Decay | continuous | 3.5 s |
| Damp | continuous | 35 % |
| Bloom | continuous | 15 % |
| Shimmer | continuous | 0 % |
| Interval | +12, +7, +5, +19, -12 | +12 |
| Freeze | Off, On | Off |
| Tone | continuous | 0 |
| Width | continuous | 80 % |
| Duck | continuous | 0 % |
| Low Cut | continuous | 150 Hz |
| Mix | continuous | 35 % |

## The MPC screen

A header with the plugin's logo, two control panels, a bottom row, and a live display:

- **Spectrum:** 24 LED bars of the plugin's output, 40 Hz to 16 kHz, falling back over about two seconds.
- **Output meters:** left and right, turning amber and red near clipping.
- **Read-outs:** four values under the display that follow the knobs.

Each panel is one Q-Link group of four (left panel: first column of Q-Links, bottom row: second, right panel: third).
The display is driven by read-only parameters the plugin writes about 30 times a second (`Vis 01`-`Vis 24`, `Out L`,
`Out R`, and `Sweep` on Phase). On the MPC they may show up in parameter lists; ignore them. In a DAW they are hidden
and read-only.

## Build

Projects use the inMusic MPC Plugin SDK (`mpc-plugin-builder-sdk`). Copy a plugin folder into the SDK's `plugins/`
and run `python tools/build.py "plugins/<name>"`: it builds the 32- and 64-bit MPC libraries and validates them.
The touchscreen is hand-made in `skins/` (`TUI.json`, `Q-Links.json`, images), generated by `tools/spectra_skin.py`.
Desktop versions: `ports/vst3.cpp` and `ports/clap.cpp` with the shared wrappers in `ports/common/`
(`tools/build_ports.py` cross-compiles them with zig). The tools have this project's paths at the top; edit them for yours.

## Status

- MPC builds: 0 errors in the SDK validator; the SDK host simulator passes every check.
- Live display data checked with test signals (tones land in the right bars, pink noise reads flat, left-only signal
  moves only the L meter): `tools/vis_test.cpp`.
- Windows VST3 / CLAP: cross-compiled; the same code passes a VST3 host test under AddressSanitizer and a CLAP host
  test at 44.1, 48 and 96 kHz on Linux. **Not yet loaded in a real Windows host.**
- **Not yet run on MPC hardware**, so the live display hasn't been seen moving on an MPC screen.

## Support ECHOSCAPE

If you enjoy this, you can support ECHOSCAPE and find more music and plugins here:

- **Bandcamp:** [thumper1.bandcamp.com](https://thumper1.bandcamp.com/)
- **Ko-fi:** [ko-fi.com/jamiestarrmusic](https://ko-fi.com/jamiestarrmusic)

## License

MIT, see `LICENSE`. The VST3 wrapper is written against Steinberg's VST3 C API header (`vst3_c_api.h`), and the CLAP
wrapper against the CLAP headers; neither is copied here.
