# Bruise

*A blues overdrive with a bit of a shiner.*

Bruise is a blues overdrive pedal as a plug-in, inspired by the BOSS BD-2W Blues Driver Waza Craft, in both
of its modes: **Standard** (the original circuit) and **Custom**. It models that kind of circuit transistor by
transistor: a JFET input buffer, two discrete op-amp gain stages that share a dual-gang Gain pot, four
silicon diodes clipping to ground between them (two in series each way), the Tone and Level controls, and a
discrete output stage with a simulated inductor for its bass bump. Every JFET, transistor and diode that
handles the signal is solved every sample, so the stages run out of swing, saturate and recover the way the
real ones do. It builds as a **VST3** on Windows, macOS and Linux, as an **AU** on macOS, as a standalone
app, and as an **LV2** plug-in for Linux, including [PiPedal on a Raspberry Pi](#use-it-in-pipedal-on-a-raspberry-pi).

![Bruise, playing the Black and Blue preset](docs/bruise.png)

> Bruise is an independent design with its own name and artwork. BOSS, Blues Driver, BD-2 and Waza Craft are
> trademarks of Roland Corporation, and Bruise is not affiliated with or endorsed by Roland.

---

## Build it on Windows

**1. Install the tools (once).** Install *Visual Studio 2022* (the free Community edition) or the smaller
*Build Tools for Visual Studio*, and tick the **Desktop development with C++** workload. That workload
includes CMake.

**2. Build.** Open the *x64 Native Tools Command Prompt for VS* (Start menu), go to this folder, and run:

```bat
cmake -B build -A x64
cmake --build build --config Release --target Bruise_VST3
```

The first command downloads JUCE 9.0.6 (about 100 MB) into `build\`. The build takes a few minutes.

**3. Install.** Copy the folder `build\Bruise_artefacts\Release\VST3\Bruise.vst3` into
`C:\Program Files\Common Files\VST3\`. Then rescan plug-ins in your DAW. It appears as **Bruise** by
**Stray Voltage**, filed under Distortion.

Other options:

- To have CMake copy the plug-in for you, add `-DBRUISE_COPY_AFTER_BUILD=ON` to the first command and run
  the build from a prompt opened with *Run as administrator*.
- To build the standalone app, use `--target Bruise_Standalone`. The app is written to
  `build\Bruise_artefacts\Release\Standalone\Bruise.exe`. It starts with the input muted so it cannot
  feed back: click **Settings...** in the banner, pick your interface and the input your guitar is on, and
  untick **Mute audio input**.
- To build everything, including the tests, leave out `--target ...`.

### No compiler? Let GitHub build it

Push this folder to a GitHub repository. The workflow in `.github/workflows/build.yml` runs on every push. It
builds Bruise for Windows, macOS (Apple Silicon and Intel) and Linux, runs the tests on each platform, and
attaches the plug-ins as zip files. To download them, open the **Actions** tab, select the latest run, and
look under **Artifacts**.

## Build it on macOS

You need the Xcode command line tools and CMake (for example `brew install cmake`).

```sh
cmake -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
```

Copy `Bruise.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `Bruise.component` to
`~/Library/Audio/Plug-Ins/Components/`. Both are in `build/Bruise_artefacts/Release/`. macOS quarantines
builds downloaded from GitHub. To clear the flag, run `xattr -dr com.apple.quarantine` on each bundle.

## Build it on Linux

```sh
sudo apt install build-essential cmake ninja-build libasound2-dev libjack-jackd2-dev libfreetype-dev \
  libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxi-dev libxinerama-dev \
  libxrandr-dev libxrender-dev libglu1-mesa-dev mesa-common-dev
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
mkdir -p ~/.vst3 && cp -r build/Bruise_artefacts/Release/VST3/Bruise.vst3 ~/.vst3/
```

If you already have a JUCE 9 checkout, add `-DBRUISE_JUCE_DIR=/path/to/JUCE` to skip the download. This
works on every platform.

The Linux build also makes the LV2 plug-in, in `build/lv2/bruise.lv2`. Copy that folder to `~/.lv2/` for
LV2 hosts such as Ardour, Carla, Qtractor or Reaper.

## Use it in PiPedal on a Raspberry Pi

Bruise also comes as an LV2 plug-in for [PiPedal](https://rerdavies.github.io/pipedal/), which turns a
Raspberry Pi into a guitar pedalboard. It runs where PiPedal runs: 64-bit Raspberry Pi OS (Bookworm or
newer) or 64-bit Ubuntu, on a Pi 4 or Pi 5.

**Install.** Copy `bruise-lv2_1.1.0_arm64.deb` to the Pi (with `scp` or a USB stick) and run:

```sh
sudo apt install ./bruise-lv2_1.1.0_arm64.deb
```

This puts the plug-in in `/usr/lib/lv2/bruise.lv2`, where PiPedal looks for plug-ins. PiPedal notices new
plug-ins by itself within a few seconds. If Bruise doesn't show up, reboot the Pi. It is listed as
**Bruise** under Distortion. To remove it, run `sudo apt remove bruise-lv2`.

**What you get.** The same circuit model as the VST3, with the same controls and the same 12 factory presets,
which PiPedal lists in the plug-in's preset menu. PiPedal draws its own controls for every plug-in, so you get
Gain, Tone, Level, a Standard / Custom selector, In Trim, Out Trim and Quality instead of the pedal panel, and
PiPedal's bypass is the footswitch. It is a mono pedal: one input, one output. The levels work as described
in *Plugging in*: if it sounds too dirty with your interface, turn In Trim down.

**Quality.** Solving seven JFETs, seven transistors and eight diodes every sample at 192 kHz takes about a
third of a server core, which no Pi has to spare. So the LV2 version has a **Quality** choice in place of HQ.
It sets how fast the circuit runs, and each step up doubles the CPU:

| Quality | Circuit rate at 44.1 / 48 kHz | Latency at 48 kHz | Aliasing of a hard-played high E, Gain 5 / 10 | Same note through a speaker |
|---|---|---|---|---|
| **Low** | 1x (44.1 / 48 kHz) | none | -26 / -21 dB | -32 / -26 dB |
| **Medium** | 2x | 4 samples | -40 / -30 dB | -45 / -35 dB |
| **High** | 4x, like the desktop plug-in | 6 samples | -53 / -41 dB | -60 / -46 dB |
| **Ultra** | 8x, like HQ | 6 samples | -57 / -51 dB | -71 / -62 dB |

**Auto**, the default, picks Low on a Pi 4 (and a Pi 400, 3 or Compute Module 4), Medium on a Pi 5 (and a
Pi 500 or Compute Module 5) and High on a PC, once, when PiPedal loads the plug-in. On other ARM boards it
goes by the fastest processor cores it finds.

What changes is the aliasing: the overtones the clipping makes above half the circuit rate fold back as
faint, unrelated tones. The table measures the worst case, a high E (1318.5 Hz) hit hard (-12 dBFS) with the
Gain at 5 and at 10, in dB against the note's own harmonics, and again through an 80 Hz to 5 kHz band like
a guitar speaker's. On an open E string at Gain 5 even Low is at -57 dB through the speaker, so you hear the
difference, if at all, as a little grit on high notes at high gain. Everything else stays put. At every
Quality, a guitar part comes out within 0.01 dB of the desktop plug-in's loudness (with every knob on 10 too),
the distortion at a given Gain within 0.04 percentage points of it, and the small-signal response within
0.12 dB up to 4 kHz (Low drifts to 1.3 dB at 8 kHz, where a guitar speaker has already rolled off).

**CPU on a Pi.** These are estimates, not measurements, for one mono instance at 48 kHz with a mid-gain
preset. They come from the instruction counts of the ARM build (run under emulation) and the published
timing models of the Pi's processor cores:

| Quality | Pi 4 (1.8 GHz) | Pi 5 (2.4 GHz) |
|---|---|---|
| Low | 25 to 35 % of one core | about 15 % |
| Medium | 50 to 65 % | 28 to 35 % |
| High | more than one core | 55 to 70 % |
| Ultra | more than one core | more than one core |

Older Pi 4 boards run at 1.5 GHz and need a fifth more. Turning knobs costs up to a fifth extra while they
move, and the hardest settings (every knob on 10) about a quarter more, because the circuit takes more Newton
iterations when everything clips. The plug-ins on a pedalboard add up, so leave room for the rest of yours,
and if the sound breaks up, choose a lower Quality. To measure it on your Pi, run the check tool from the
`.tar.gz`: `./bruise-lv2-check bruise.lv2`. Its last section prints what each Quality costs on that Pi.

**Build the package yourself.** `scripts/build-lv2.sh` builds only the LV2 plug-in, so it needs no GUI
libraries. It runs the LV2 check on the result and writes the `.deb` and a `.tar.gz` to `dist/`. There are
three ways to use it:

- **On GitHub.** The workflow's *LV2 for Raspberry Pi (arm64)* job cross-compiles on Ubuntu 22.04, runs the
  check under emulation, and attaches `Bruise-LV2-arm64` to the run. The check takes about 45 minutes there,
  because the emulator is about twenty times slower than the real thing.
- **On your PC**, in WSL with Ubuntu 22.04 on Windows (`wsl --install -d Ubuntu-22.04`), or on any x86-64
  Ubuntu 22.04 or Debian 12 machine:

  ```sh
  sudo apt install cmake ninja-build pkg-config g++-aarch64-linux-gnu qemu-user
  bash scripts/build-lv2.sh --arm64
  ```

  Use Ubuntu 22.04 or Debian 12 rather than something newer. The plug-in needs at least the C library (glibc)
  of the system it was built on, and Raspberry Pi OS Bookworm has glibc 2.36. The script prints the version
  the plug-in needs. Add `--no-check` to skip the check under emulation and run it on the Pi instead.
- **On the Pi itself:**

  ```sh
  sudo apt install build-essential cmake ninja-build pkg-config
  bash scripts/build-lv2.sh
  sudo apt install ./dist/bruise-lv2_1.1.0_arm64.deb
  ```

The script downloads JUCE 9.0.6 the first time, unless you pass `--juce /path/to/JUCE`. While it configures,
CMake says that `alsa`, `freetype2` and `gl` were not found. That's expected, because the LV2 plug-in doesn't
use them.

---

## Plugging in

- **It is a pedal, not an amp.** Put an amp after it: an amp sim, Brownout from the same workbench, or a real
  amp through a reamp box. Straight into your monitors it sounds like a pedal plugged into a mixing desk.
- **Input level.** 0 dBFS at the plug-in's input counts as a 2 V peak at the pedal's input jack, about what a
  hot humbucker gives when you dig in. With a typical Hi-Z instrument input, your guitar peaks somewhere
  between -20 and -6 dBFS, which is where the presets are voiced. The input meter on the top strip shows it.
  This circuit has a lot of gain even with the knob at zero, so if everything sounds too dirty, turn
  **In Trim** down rather than the gain on your interface.
- **Mono or stereo.** A mono input feeds one circuit and both outputs. A stereo input runs two circuits side
  by side, like two pedals, one per side. That costs twice the CPU (see *CPU*).
- **Volume.** Init is voiced for unity: switching it on leaves a guitar part as loud as it was in bypass.
  The other presets are 0 to 4 dB louder (the leads the most), never more than 6 dB from Init. Unity is
  around 3 on the Level knob with the gain low and nearer 2 with it high, depending on how hot your guitar
  is. Use **Out Trim** to match whatever comes next.

## How it works

```
in ─ In Trim ─ input buffer ─ stage 1 ─ interstage ─┬─ stage 2 ─ Tone ─ Level ─ output stage ─ output ─ Out Trim ─ out
               JFET follower   discrete    network   │  discrete                 discrete op-amp   network
                               op-amp,               │  op-amp,                  with a gyrator
                               Gain gang A           │  Gain gang B              (the bass bump)
                                                silicon diodes
                                                  to ground

                         8 V regulated supply, 4 V bias rail, everything DC-coupled inside each stage
```

The Gain knob turns two pots at once, one in the feedback of each gain stage. Each stage gives about 24 dB
with the knob at zero and about 41 to 43 dB with it at ten, so this pedal is never quite clean: the diodes
between the stages start to round off the peaks at moderate levels, and further up both discrete op-amps run
out of swing on their 8 V supply as well. That three-way clipping, partly asymmetric, is where its touch
sensitivity comes from. The Tone control follows the second stage, and the output stage, a third discrete
op-amp, has a gyrator (a transistor that behaves like an inductor) in its feedback, which adds a broad bump
of about 6 dB around 120 Hz.

**Custom mode** throws a set of analog switches. They add a resistor across the interstage network, widen
the coupling into the second stage, add capacitance to the tone filter and swap the gyrator for one tuned a
little higher. What that does, in the published analysis and in the model: less deep bass reaches the
diodes (about 5 dB less at 100 Hz), so low notes stay tight when you dig in, while the output fills out
from 150 Hz through the mids (2 to 3 dB more) and the top end softens (about 2.5 dB down at 10 kHz).
Thicker, smoother and a little louder. The switches are modelled with their on resistance, and the parts
they switch out stay in the circuit behind the switch's off resistance and keep their charge, like the real
ones. The one liberty: the real switches flip in nanoseconds and can pop, while here a flip glides over
30 ms, so you can automate the toggle mid-song.

Every part is in the model, and the circuit is solved as a circuit rather than approximated with filters and
curves:

- 57 resistors (counting the pot tracks and the analog switches), 31 capacitors, 7 JFETs, 7 bipolar
  transistors and 8 diodes, every semiconductor solved every sample. JFETs use a smoothed square-law model
  with gate junctions, transistors the Ebers-Moll injection model with Early effect, and diodes the Shockley
  equation. The input JFETs' gates conduct when they are overdriven, as real ones do. The two JFETs of the
  electronic bypass, fully on whenever the effect is, are modelled as their on resistance.
- The circuit is split into four blocks where a signal drives a JFET gate (buffer, stage 1 and the diodes,
  stage 2 with Tone and Level, the output stage). Each block is reduced with the nodal DK method to a small
  state-space system whose nonlinear part is solved every sample by Newton's method with junction limiting.
  Capacitors are discretised with the third-order backward differentiation formula. When you turn a knob,
  only the blocks the pot sits in are recompiled. Where the output stage's input gate is driven hard (Level
  and Tone near 10 with the gain up), stage 2 and the output stage are solved again within the sample until
  they agree, so the sound there doesn't depend on the circuit rate.
- On Windows and Linux (x86-64), the solver is compiled twice, once for any processor and once with AVX2 and
  fused multiply-add, and the faster one is picked at run time when the processor has them. macOS builds,
  which cover Apple Silicon and Intel in one binary, use the generic one.
- Everything runs oversampled at about 170 kHz or more: 4x at 44.1 and 48 kHz, 2x at 88.2 and 96 kHz, none
  at 192 kHz. HQ doubles that. The LV2 version can also run it at a half or a quarter of that rate, for a
  Raspberry Pi (see *Quality*).

### The pedal

Everything on screen is drawn in code, lit by one light up and to the left: a die-cast enclosure in a
metal-flake lacquer that runs from violet to indigo (like a fresh bruise), cream fluted knobs, a chrome bat
toggle for the mode, a chrome stomp switch, an amber LED (the colour a bruise turns when it is on the mend)
in a printed sunburst, and real cables in the jacks (input on the right, output on the left, 9 V on top).
Hover over a knob to read its exact value, or over anything else for a short explanation. The window can be
resized from the corner.

| Control | What it does |
|---|---|
| **Gain** | The dual-gang Gain pot, one gang in each gain stage. From light crunch at 0 to thick, compressed overdrive at 10. |
| **Tone** | After the clipping. Up for bite and sparkle, down for a rounder, darker voice. |
| **Level** | The output volume. Unity is around 3; flat out it is about 25 dB louder than that. |
| **Standard / Custom** | The mode toggle. Click the switch to throw it, or click the printed name of the side you want. |
| **Footswitch** | Click it to switch the pedal on and off. It drives the host's bypass, and the bypass is the dry signal delayed to line up with the effect, crossfaded so it never clicks. |
| **Preset** `<` `>` | Steps through 12 factory presets. Hover over the menu to read the description of the current one. |
| **In Trim** | Input trim, from -18 to +18 dB. See *Plugging in*. The meter next to it shows the level at the pedal's input. |
| **Out Trim** | A plain digital level after the pedal, from -36 to +12 dB. |
| **HQ** | Doubles the oversampling (8x at 44.1 and 48 kHz). For mixing and rendering. It costs twice the CPU. The LV2 version has a Quality choice instead (see *Use it in PiPedal*). |

### Factory presets

| Preset | Mode | Gain | Tone | Level | Description |
|---|---|---|---|---|---|
| Init | Standard | 3 | 5 | 3 | Gain at 3, tone at noon, level at 3 for about unity. Start here. |
| Bruise Control | Standard | 2 | 5.5 | 3.8 | The always-on setting: a little hair, a little push, and it never takes its foot off the gas. |
| Shrinking Violet | Standard | 0 | 5 | 4.3 | Gain all the way down. Nearly clean, slightly shy, still has opinions. |
| Twelve Bar Tab | Standard | 4.5 | 5 | 2.9 | Edge-of-breakup rhythm that cleans up when you roll the guitar back. Runs a tab at the bar. |
| Black and Blue | Custom | 6 | 4.5 | 2.5 | Custom mode's thicker mids and smoother top: a crunch with a bit of a shiner. |
| Juke Joint | Standard | 5.5 | 6 | 2.6 | Raw and forward, for small rooms with low ceilings and lower standards. |
| Ultraviolet | Standard | 4 | 8 | 2.7 | Extra bite for dark humbuckers and darker amps. |
| Ice Pack | Custom | 5 | 2.5 | 2.8 | Tone rolled back to soothe bright single coils and sore ears. |
| Sore Thumb | Custom | 7 | 6.5 | 2.5 | A lead tone that sticks out like one. |
| Purple Prose | Custom | 8 | 5 | 2.3 | Long, sustained, flowery solos. Heavy on the adjectives. |
| Knuckle Sandwich | Standard | 10 | 5.5 | 2.1 | Gain flat out. Not subtle, not sorry. |
| Walking Wounded | Custom | 10 | 10 | 10 | Every knob on 10 (Out Trim -31 dB). Ice your ears afterwards. |

---

## How close is it?

Closeness is checked three ways, every time the tests run (see *Tests*).

**Against an independent analysis of the same circuit.** `tests/reference/mna_reference.py` solves the whole
pedal the plain SPICE way: one system over every node, Newton's method, a DC operating point, AC analysis and
transient analysis. It shares nothing with the plug-in's solver except the part values and the device
equations. Against it, the plug-in's circuit model:

- sits at the same operating point, every node within a microvolt;
- has the same small-signal response, within 0.0013 dB from 30 Hz to 16 kHz, for eleven settings of the
  knobs and the mode. The continuous-time circuit is within 0.026 dB up to 8 kHz, which is all that running
  at 192 kHz instead of infinitely fast costs;
- makes the same waveforms when it distorts: nine cases in both modes, from a 20 mV whisper to a 6 V
  overload, with the error between 70 and 87 dB below the signal (around 84 dB in most of them, a
  sixteen-thousandth).

**Against the published figures for the original pedal.** Twenty-five numbers from kanengomibako's
analyses of the original circuit and of the two-mode reissue, and from his measurements of a real unit: the
gain of each stage at three Gain settings, the interstage network in both modes, the overall response in
both modes, the bass bump's height and frequency in both modes, and the real unit's Gain range and treble
roll-off. The model meets all of them, the worst at 0.65 of its tolerance. The C++ model is measured
directly against 22 of them.

**Through the whole plug-in.** At 48 kHz, oversampling and all, the response matches the analog circuit to
within 0.01 dB at 250 Hz, 1 kHz and 4 kHz, it sounds the same at every host rate from 44.1 to 192 kHz
(within 0.01 dB), and the bypass nulls perfectly against the input.

What it cannot know:

- **Your pedal.** The semiconductors use typical models for their part types (2SK880-GR JFETs,
  2SC4117/2SA1587 transistors, 1SS387 diodes), and every resistor and capacitor is at its nominal value.
  Real units differ from each other by about a decibel here and there, which is about the tolerance of the
  published figures.
- **The pot tracks.** The pots use a smooth audio taper, 15 % of the resistance at half rotation. Real ones
  are two straight segments with a kink, and no two are quite alike.
- **What is not on the schematic.** No hiss, hum or power supply sag (Bruise is dead quiet), always 27 °C,
  and no pop from the mode switch (it glides over 30 ms). The transistors' reverse base-emitter breakdown is
  not modelled. It only matters for inputs no instrument can make, so the input is held to plus or minus
  32 V at the jack.

## Tests

There are three test programs. BruiseTests and BruiseHostCheck are built by default, except when
cross-compiling. BruiseLV2Check is built with the LV2 plug-in, cross-compiled builds included.

```sh
cmake --build build --config Release --target BruiseTests BruiseHostCheck BruiseLV2Check
build/BruiseTests_artefacts/Release/BruiseTests [screenshot.png ["Preset Name" [scale]]]
build/BruiseHostCheck_artefacts/Release/BruiseHostCheck build/Bruise_artefacts/Release/VST3/Bruise.vst3
build/BruiseLV2Check build/lv2/bruise.lv2
```

`BruiseTests` puts the circuit, the processor and the editor through 150 checks and prints a report. It
exits with the number of checks that failed, so the GitHub workflow fails when one does.

- **The circuit on its own:** its structure and operating point; small and large signals against the
  reference analysis; the 25 published figures; clipping and dynamics (distortion against the Gain knob,
  cleaning up when you play softly, compression, the lopsided clipping); and the generic and AVX2 builds of
  the solver, which agree to -236 dB.
- **Through the plug-in:** parameters and presets; the response against the analysis at 48 kHz; every host
  rate from 44.1 to 192 kHz in mono and stereo layouts; the knobs and the mode toggle doing what they
  should; a bypass that nulls against the input; silence in, silence out; no DC; a click-free footswitch;
  knobs turning and the mode flipping while it plays; block sizes down to one sample; torture (20 s of random
  automation on every block, everything maxed with a full-scale square wave, NaN, infinity and 1e30 in the
  input); saving and restoring state; the factory presets' levels and CPU; and the editor, which has to
  open, resize and paint.
- **The LV2 version's Quality levels:** the circuit rate and latency of each at 44.1, 48 and 96 kHz; High
  playing exactly what the VST3 plays; Low and Medium against the analog circuit and against High (response,
  distortion, loudness, also with every knob on 10 and a square wave in); the aliasing of each; Low surviving a full-scale square wave and random knobs;
  switching Quality, jumping the Gain and flipping the mode while playing without clicks; and what each
  costs, playing and with the knobs turning. Then the rules Auto follows on 14 kinds of computer, and that
  the LV2 ports, their named choices and its presets match the VST3's parameters and `Source/Presets.cpp`.

To run some sections only, set `BRUISE_ONLY` to words from their titles, for example
`BRUISE_ONLY=presets,torture`. Given a file name, it also saves a picture of the editor: `docs/bruise.png`
comes from `BruiseTests docs/bruise.png "Black and Blue"`.

`BruiseHostCheck` loads the built `.vst3` through JUCE's VST3 hosting code, like a DAW would (15 checks). It
scans and instantiates the bundle; checks the name, latency, parameters, programs and bypass parameter;
processes audio with host automation; restores saved state in a fresh instance; re-prepares at four sample
rates with blocks of 64 to 2048 samples; and opens the editor in a window.

`BruiseLV2Check` loads the LV2 bundle the way an LV2 host such as PiPedal does: it reads the `.ttl` files,
opens the binary and connects the ports by symbol. Its 53 checks cover the description, the named choices and
the presets; the sound at High against the circuit analysis and against the VST3's own figures for distortion,
trims, tone and mode; each Quality level against High; every sample rate; block sizes from 1 to 2048 frames,
shared input and output buffers, garbage in the audio and in the controls; switching Quality, flipping the
mode and sweeping the knobs while playing; and every preset. It also says what Auto picks and prints what each
Quality costs on the machine it runs on. It doesn't use JUCE, so it also builds for the Pi and runs there (it
is `bruise-lv2-check` in the `.tar.gz`). Under emulation, the 64-bit ARM build passes all 53 too.

On Linux without a display, run BruiseTests and BruiseHostCheck under `xvfb-run -a`.

## CPU

Solving a whole circuit at 192 kHz is not free. On one core of a 2.1 GHz Xeon server with AVX2, a mono
guitar part at 48 kHz (4x oversampling) takes 27 to 34 % of real time, depending on the preset. A desktop
processor at 4 to 5 GHz needs roughly half that. Then:

- **Stereo** runs two circuits, so twice the CPU. A pedal is a mono device: on a mono track you get one
  circuit feeding both outputs.
- **HQ** doubles the oversampling and the CPU. Leave it off while you play and switch it on for the bounce.
- **Turning knobs** costs extra while they move, because the blocks they sit in are recompiled: up to twice as
  much with all three moving at once. A mode flip costs about the same for its 30 ms.
- **Without AVX2** (macOS builds and older processors) it takes about a quarter more.
- **The LV2 version** can run the circuit at a half (Medium) or a quarter (Low) of the desktop rate, for a
  Raspberry Pi. On the same Xeon that is about 15 % and 9 % of a core. See *Use it in PiPedal*.
- **Latency** is 6 samples at 44.1 and 48 kHz (4 at 88.2 and 96 kHz, none at 192 kHz), reported to the host,
  which lines everything up.

If a session gets heavy, freeze or render the guitar track once the part is down.

## Make it yours

- **Names and IDs.** These are in `CMakeLists.txt`: `COMPANY_NAME`, `BUNDLE_ID`, `PLUGIN_MANUFACTURER_CODE`
  (4 characters, at least one uppercase) and `PLUGIN_CODE` (4 characters). Change them *before* you use the
  plug-in in real sessions. DAWs recognise a plug-in by these codes, so changing them later orphans old
  sessions. The LV2 plug-in is known to hosts by its URI, `urn:strayvoltage:bruise`, which is set in
  `Source/lv2plugin/Ports.h` and in the files in `lv2/`.
- **Version.** Set it in `project(Bruise VERSION ...)`. The LV2 version and the package names follow it.
- **Look.** The hardware (enclosure, flake paint, knobs, toggle, stomp switch, LED, jacks and cables) is drawn
  in code in `Source/gui/PedalArt.cpp`, so there are no image files to replace. The lettering is in
  `Source/gui/Lettering.cpp`, and the layout of the panel is in `Source/PluginEditor.cpp`.
- **Presets.** Edit `Source/Presets.cpp`. Each preset lists only what differs from the defaults. Then run
  `python3 lv2/make_presets.py` to update the LV2 presets. BruiseTests fails if the two disagree.
- **The circuit.** Part values are at the top of `Source/dsp/Pedal.h` and the netlists further down in the
  same file. Device models are in `Source/dsp/Devices.h`, the DK compiler in `Source/dsp/Dk.h` and the
  per-sample solver in `Source/dsp/Kernel.h`. If you change a part, make the same change in
  `tests/reference/mna_reference.py` and run `python3 mna_reference.py --header` there to regenerate
  `tests/ReferenceData.h`, or the comparison tests will (rightly) complain.
- **DSP.** The code is in `Source/dsp/`. Apart from `Engine.cpp` and the AVX2 build of the solver
  (`KernelAvx2.cpp`) it is header-only, and nothing on the audio thread allocates memory. The LV2 plug-in is
  a small wrapper around the same engine, in `Source/lv2plugin/`. The rules Auto follows are in
  `Source/lv2plugin/AutoQuality.h`, and the minimum circuit rate of each Quality in `Source/dsp/Engine.h`.

## Credits and licence notes

- The part values come from the reverse-engineered schematics and circuit analyses of the original pedal and
  its two-mode reissue published by kanengomibako
  ([kanengomibako.github.io](https://kanengomibako.github.io/)), including his measurements of a real unit,
  which are also among the published figures above. His schematics are not for commercial use; Bruise
  contains none of his drawings, only part values, and the circuit was re-entered and checked independently.
- **JUCE** is dual-licensed under the AGPLv3 and the commercial JUCE 9 licence. Building Bruise for yourself
  is fine. To share or sell builds (the LV2 package included), either release your Bruise source under the
  AGPLv3, or get a JUCE licence. See [JUCE's licence page](https://juce.com/legal/juce-9-licence/) and its
  licensing FAQ.
- JUCE includes the VST3 SDK, which has its own licence (listed in JUCE's `JUCE.spdx.json`). VST is a
  trademark of Steinberg Media Technologies GmbH.
- The LV2 headers in `third_party/lv2/` come from the LV2 project and are under the ISC licence
  (`third_party/lv2/COPYING`).
- Bruise's name, panel, lettering and artwork are original. It uses none of the original pedal's names,
  logos, artwork or enclosure design. BOSS, Blues Driver, BD-2 and Waza Craft are trademarks of Roland
  Corporation.
