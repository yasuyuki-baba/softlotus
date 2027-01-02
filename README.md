# Soft Lotus

[![CI](https://github.com/yasuyuki-baba/softlotus/actions/workflows/ci.yml/badge.svg?branch=main&event=push)](https://github.com/yasuyuki-baba/softlotus/actions/workflows/ci.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/License-GPLv3%2B-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](docs/development.md#native-plug-ins-and-tests)
[![iPlug2](https://img.shields.io/badge/Framework-iPlug2-orange.svg)](https://github.com/iPlug2/iPlug2)
[![DeepWiki](https://img.shields.io/badge/DeepWiki-softlotus-blue.svg)](https://deepwiki.com/yasuyuki-baba/softlotus)

**Atmospheric Reverb for shoegaze and dream pop** · VST® 3 · CLAP · AUv3

Strike a chord and mute the strings. The reverb blooms, then two echoes carry the tail across the stereo field. Turn **Mix** down to bring the pick attack forward, or leave it at 100% and let the tail carry the next chord.

[Listen](#listen) · [Install](#install) · [User guide](docs/user-guide.md)

![Soft Lotus in Basic view with six knobs, the signal path and a glowing wave of petals](docs/images/basic.png)

## Listen

[**Watch the arpeggio demo**](docs/video/soft-lotus.mp4?raw=true) · 0:36 · 720p MP4 · 11 MB

[![Watch the Soft Lotus arpeggio demo](docs/images/soft-lotus-video.jpg)](docs/video/soft-lotus.mp4?raw=true)

The first bar is dry. Watch the **Mix** knob rise from 0% to 45% as the bright echoes of **Prism Drift** fade in, then from 55% to 75% as **Velvet Haze** swells. **Soft Lotus** closes the demo at 100% wet. The 80 BPM arpeggio uses [direct electric guitar samples](docs/audio/README.md#sources) with no amp or cabinet processing.

[**Play the guitar demo**](docs/audio/soft-lotus-guitar-demo.mp3?raw=true) · 1:41 · Stereo MP3

Each guitar part plays dry first, then through a factory preset at matched loudness.

| Dry guitar | Factory preset | Listen for |
|---|---|---|
| 0:00 [Straight strum](docs/audio/strum/dry.mp3?raw=true) | 0:15 [**Soft Lotus**](docs/audio/strum/soft-lotus.mp3?raw=true) | Stereo echoes between strokes and the wash after the last chord. |
| 0:37 [Arpeggio](docs/audio/dry.mp3?raw=true) | 0:47 [**Lotus Choir**](docs/audio/lotus-choir.mp3?raw=true) | High voices lingering above the strings as the picking softens. |
| 1:08 [Slow loop](docs/audio/loop/dry.mp3?raw=true) | 1:22 [**Prism Drift**](docs/audio/loop/prism-drift.mp3?raw=true) | A clear pick attack against shimmering repeats that move between speakers. |

[Compare all six presets on all three performances](docs/audio/README.md) · [Recording credits](docs/audio/README.md#sources)

## Install

Check [Releases](https://github.com/yasuyuki-baba/softlotus/releases) for desktop packages and their matching `.sha256` files. [Verify the download](docs/INSTALL.md#verify-a-download) before installing. Each archive includes a copy of the [installation guide](docs/INSTALL.md).

| System | Installation | Formats |
|---|---|---|
| [macOS](docs/INSTALL.md#macos) 12 or later (Apple Silicon) | Open the DMG and run `SoftLotus.pkg`. Select **Standalone app and AUv3** for Audio Units. | AUv3, standalone, VST 3, CLAP |
| [Windows](docs/INSTALL.md#windows) (x64 host, OpenGL with framebuffer support) | Extract the ZIP and run `SoftLotus-Setup.exe` | VST 3, CLAP |
| [Linux](docs/INSTALL.md#linux) (x86-64, glibc 2.38+, X11, direct GLX, OpenGL 3.2+, GLSL 1.50+) | Extract the tar.gz. Copy the entire `SoftLotus.vst3` folder to `~/.vst3/` and both `SoftLotus.clap` and `SoftLotus.clap.resources` to `~/.clap/` | VST 3, CLAP |

All three systems support manual installation from the matching `.tar.gz`.

**On Mac**, the AUv3 effect lives inside `SoftLotus.app`. If you tested an AUv2 build, [back up your sounds and move the old component first](docs/INSTALL.md#if-you-tested-auv2). Open the app once to register AUv3, then leave it installed. You can quit the app while using the effect in your DAW.

Rescan your plug-ins and insert **Soft Lotus Reverb** on a track. For mono guitar, choose **mono to stereo** if available. The plug-in installs the factory presets on first use.

The [iPad development build](docs/development.md#ipad-app-and-auv3) is separate from the desktop downloads. Build it from source with Xcode for iPadOS 16 or later.

## Shape the sound

**Basic** opens with six controls. Click a block in the signal path to bypass it. If a knob is dimmed, click its block to turn the stage back on.

| Control | What changes |
|---|---|
| **Symphonic** | Symphonic mix. Speed and depth stay fixed. |
| **Echo** | Stereo Delay mix. Set timing and feedback in Advanced. |
| **Decay** | How long the reverb rings, from 0.3 to 40 seconds. |
| **Tone** | High Decay (1-10). Higher settings let treble linger longer in the reverb tail. |
| **Shimmer** | Blend a soft octave above the reverb tail. Try **Lotus Choir** for a lingering choir, **Endless Bloom** for long swells or **Prism Drift** for a bright, moving octave. |
| **Mix** | The balance between the original input and the complete effects chain. |

Each knob shows the same setting as its Advanced control. Double-click a knob to restore its parameter default. Try **A > B** to copy your sound, switch to **B** and change one knob. Toggle **A/B** to compare. Choose **Save As** from the preset menu to keep your version.

If you switch presets while editing, click **↶** beside the preset name to [recover your last edit](docs/user-guide.md#recover-an-edited-sound). A and B each keep one edited sound.

### Advanced

Turn **Sync** on in Stereo Delay to choose a note length for each side. Turn it off to recall your millisecond settings. **Reverb → Mix** affects the reverb stage. **Output → Output Mix** is the same control as **Mix** in Basic. In either view, click **Routing** beside the signal flow and choose one of six diagrams. Stacked blocks run in parallel.

![Advanced view showing the six panels and the Soft Lotus preset settings](docs/images/advanced.png)

### Signal flow

The dry input goes straight to Output Mix. The processed path boosts the treble before compression and applies a complementary cut after the selected routing. Stereo reflections add width when Reverb and Symphonic work together. The limiter acts on the processed signal before it meets the dry input.

![Dry input and processed path with pre-emphasis, de-emphasis, stereo reflections and limiting, plus a detail of the parallel delay and reverb branches](docs/signal-flow.svg)

[Settings and preset management](docs/user-guide.md) · [Routing examples](docs/user-guide.md#delay-reverb-and-modulation-order)

## Project

[Developer guide](docs/development.md) · [Contributing](CONTRIBUTING.md) · [Sound design notes](docs/sound-design.md)

## License

Copyright (C) 2026 babab. Soft Lotus Reverb is free software under the [GNU General Public License](LICENSE), version 3 or any later version (`GPL-3.0-or-later`). It comes without warranty.

Third-party components, fonts and [guitar recordings](docs/audio/README.md#sources) retain their own licenses. See the [developer guide](docs/development.md) for source and build instructions.

VST is a registered trademark of Steinberg Media Technologies GmbH.
