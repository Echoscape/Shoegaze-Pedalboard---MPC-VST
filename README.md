# Shoegaze Board — by ECHOSCAPE

**Version 1.1.0** · by ECHOSCAPE

![Shoegaze Board](images/mpc-1-BOARD.png)

## Download

| File | For |
|---|---|
| [`Shoegaze-Board-v1.1.0-MPC-32bit.zip`](https://github.com/Echoscape/Shoegaze-Pedalboard---MPC-VST/raw/main/download/Shoegaze-Board-v1.1.0-MPC-32bit.zip) | MPC X, X SE, Live, Live II, One, One+, Key 61, Key 37, Force (standalone) |
| [`Shoegaze-Board-v1.1.0-MPC-64bit.zip`](https://github.com/Echoscape/Shoegaze-Pedalboard---MPC-VST/raw/main/download/Shoegaze-Board-v1.1.0-MPC-64bit.zip) | MPC Live III, XL, Sample (standalone) |
| [`Shoegaze-Board-v1.1.0-Windows-VST2.zip`](https://github.com/Echoscape/Shoegaze-Pedalboard---MPC-VST/raw/main/download/Shoegaze-Board-v1.1.0-Windows-VST2.zip) | MPC desktop software on Windows |
| [`Shoegaze-Board-v1.1.0-Windows-VST3.zip`](https://github.com/Echoscape/Shoegaze-Pedalboard---MPC-VST/raw/main/download/Shoegaze-Board-v1.1.0-Windows-VST3.zip) | Windows DAWs that load VST3 (x64 and ARM64), generic controls, no custom window |
| [`Shoegaze-Board-v1.1.0-Windows-CLAP.zip`](https://github.com/Echoscape/Shoegaze-Pedalboard---MPC-VST/raw/main/download/Shoegaze-Board-v1.1.0-Windows-CLAP.zip) | Windows DAWs that load CLAP (x64, ARM64 in a subfolder), generic controls, no custom window |

Standalone MPC: unzip and copy the plugin folder into **VST2 Plugins** at the top of your USB drive or SD card, then restart (MPC OS 3.10.1 or later, External Plugin Support on in Preferences > Enhancements). Each zip has an INSTALL.txt.

## Screens

![](images/mpc-10-RIG.png)
![](images/desktop-page-1.png)

## Build from source

This folder is an [MPC Plugin SDK](https://github.com/Echoscape/mpc-sdk) project: put it in the SDK's `plugins/` folder and run `python tools/build.py "plugins/Shoegaze Board" --desktop`; `python tools/build_wrappers.py "plugins/Shoegaze Board"` makes the VST3 and CLAP builds.

An eight-pedal shoegaze board for the Akai MPC. Every pedal has its own illustrated page, and the
BOARD page shows all eight as mini pedals with an on/off footswitch each. Original DSP and original
artwork, inspired by a classic shoegaze board (no third-party code, samples, logos or names).

Runs on standalone MPCs (MPC OS 3.10.1 or later, with External Plugin Support turned on in
Preferences → Enhancements) and in the MPC desktop software (3.10.2 or later, macOS and Windows).
It's an effect, so it also runs on the MPC Sample as Knob FX.

## Signal flow

```
in → Input → +Speck (synth) → Prism → Shrinking Violet → Quark Swarm → [RIG] → Oil Slick → Sulk → Collapsar → Eclipse
   → SPACE → Mix with dry → Volume → soft limiter → out

(RIG can also sit first or last: Rig Position.)
```

Switching a pedal crossfades, so footswitches never click. Oil Slick, Sulk, Collapsar and Eclipse keep
their tails ringing out after you switch them off. A soft limiter on the output keeps big stacks from
clipping.

## The pedals

| Page | Pedal | Inspired by | What it does |
|---|---|---|---|
| SPECK | Speck | a pocket sequencer-synth pedal | A tiny mono synth with a 2–16-step sequencer: root, scale, octave, 16 patterns (arps and seeded walks), rate, swing, glide, wave (sine → tri → saw → square), noise, shape, length. Plays only while the MPC transport runs, locked to its tempo. |
| PRISM | Prism | a three-channel drive | Purple hard clip, green overdrive with its own delay, blue fuzz with its own delay; Deviate wobbles the delay times. Green leans left, blue right. |
| VIOLET | Shrinking Violet | a chorale-fuzz-reverb | Chorale (slow drifting detune or classic chorus), switchable fuzz, Layer (octave voices into the reverb), Bloom (1–12 s) and Hollow (darkens the wash). |
| QUARK | Quark Swarm | a spectral "atomic" resynth | Splits the sound into 16 bands, keeps the loudest few each frame and re-sings them as sine atoms. Atoms, speed (free or synced), Sharp or Smooth, Blend. |
| OIL | Oil Slick | a modulated delay | Modern, Organ (short, deep, fast wobble) or Vintage (dark, lopsided) stereo delay; free time or synced division, Feedback, Fluid (modulation), Tone, Hold. |
| SULK | Sulk | a moody wet + loop box | An always-listening 4-second buffer. Wet channel: Smear, Warp or Rot; Loop channel: Stretch, Reverse or Slip; Clock (sample-rate crush), Glue (saturation), Freeze. |
| COLLAPSR | Collapsar | a lag / pitch / ambient reverb | Lag delay with Multiply feedback → two pitch voices → huge reverb (up to freeze) → crush or saturation → low/high-pass → spread. |
| ECLIPSE | Eclipse | a dark/light dual reverb | Dark side (pitch, delay or crush) and light side (tape wobble, comb or pass filter), routed in series, parallel or stereo; spread, dry level, hold. |
| RIG | Rig + Space | an amp, a cab and a room | Your own files: a NAM amp or pedal capture (`Content/NAM/Amp`), a cab IR (`Content/IR/Cab`) with low and high cut, and SPACE, a convolution reverb from your IRs (`Content/IR/Reverb`) with mix, tone and pre-delay. Rig Position puts the amp after Quark (Mid, like a real amp), first (for fuzz captures) or last. Off by default. |
| OUTPUT | — | — | Input, Mix, Volume. |

## Presets

29 presets as MPC preset files, in folders: Boards (7), Dream Pop (6), Ambient (5), Sequences (6) and
Experimental (5). Dream Wash is the default. The Sequences folder plays the Speck synth in video-game style
arps (it plays while the MPC transport runs). They use only the built-in pedals and are level-matched.

## Your own NAM and IR files (RIG page)

Put files in a `Content` folder inside the plugin folder (next to `plugin.json`):

```
Content/NAM/Amp      .nam amp or pedal captures (standard or A2 "slimmable")
Content/IR/Cab       .wav cab IRs
Content/IR/Reverb    .wav room / hall / plate IRs, up to 3 s
```

Up to 48 files per folder, sorted by name; the Rig Amp, Rig Cab and Space IR knobs list them after Off. Files
load in the background and crossfade in. Presets and projects remember files by name, so they find the same
capture after you add or remove files. A personal content pack (your own files, never shared) adds a **My Rig**
folder of presets built around those files.

## MPC Sample (Knob FX)

Knobs: **Bloom**, **Oil Mix**, **Star Mix**. SHIFT + knobs: **Decay** (Collapsar), **Feedback** (Oil Slick), **Volume**.
On the MPC Sample the default pedals are on (Shrinking Violet, Oil Slick, Collapsar), since there are no
footswitches there.

## CPU

The RIG and SPACE cost nothing until switched on with a file picked. On a desktop CPU a lite NAM capture adds
about 5 % of real time, a cab IR about 2 % and a Space IR about 4 %. NAM HQ (full-size captures) costs several
times more: leave it off on a standalone MPC.

About 0.6 % of real time on a desktop CPU for a typical three-pedal setup and about 1.7 % with all
eight on (host simulator). On a standalone MPC, keep Quark Swarm and Eclipse off when you don't need
them; they are the heaviest.

## Files

- `src/` — the plugin: `ShoegazeBoard.cpp` (parameters, chain, RIG and SPACE) and one header per pedal
  (`speck.h`, `prism.h`, `violet.h`, `quark.h`, `oil.h`, `sulk.h`, `collapsar.h`, `eclipse.h`; shared
  parts in `blocks.h` and `common.h`; the NAM / IR loader in `files.h`, `nam.h`, `conv.h`). MIT licence.
- `presets/presets.json` — the factory presets (made into `Presets/*.xpl` by the build).
- `ui.json` — the touch pages; `gui_layout.py` — the desktop window (`assets/GUI-Popout.json`).
- `art.py` + `art_lib.py` — paint every picture in `assets/` procedurally (`python3 art.py`).
- `art_fonts/` — display fonts used only while painting the art (SIL OFL / Apache 2.0, licences
  alongside); the plugin itself doesn't load them.
