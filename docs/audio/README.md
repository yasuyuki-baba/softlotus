# Guitar demos

<img align="right" alt="VST® Compatible" src="../licenses/vst-compatible.png" width="96">

[Play the three-preset demo](soft-lotus-guitar-demo.mp3?raw=true) · [Track times](../../README.md#listen)

## All performances

Play the dry guitar first, then choose a preset in the same column. All clips are level-matched stereo MP3s. The same presets ship with the VST® 3, CLAP and Audio Unit editions.

| Sound | Arpeggio · 68 BPM | Slow loop · 71 BPM | Straight strum · 72 BPM |
|---|---|---|---|
| **Dry** | [Arpeggio](dry.mp3?raw=true) | [Loop](loop/dry.mp3?raw=true) | [Strum](strum/dry.mp3?raw=true) |
| **Soft Lotus** | [Arpeggio](soft-lotus.mp3?raw=true) | [Loop](loop/soft-lotus.mp3?raw=true) | [Strum](strum/soft-lotus.mp3?raw=true) |
| **Lotus Choir** | [Arpeggio](lotus-choir.mp3?raw=true) | [Loop](loop/lotus-choir.mp3?raw=true) | [Strum](strum/lotus-choir.mp3?raw=true) |
| **Endless Bloom** | [Arpeggio](endless-bloom.mp3?raw=true) | [Loop](loop/endless-bloom.mp3?raw=true) | [Strum](strum/endless-bloom.mp3?raw=true) |
| **Prism Drift** | [Arpeggio](prism-drift.mp3?raw=true) | [Loop](loop/prism-drift.mp3?raw=true) | [Strum](strum/prism-drift.mp3?raw=true) |
| **Velvet Haze** | [Arpeggio](velvet-haze.mp3?raw=true) | [Loop](loop/velvet-haze.mp3?raw=true) | [Strum](strum/velvet-haze.mp3?raw=true) |
| **Crystal Rain** | [Arpeggio](crystal-rain.mp3?raw=true) | [Loop](loop/crystal-rain.mp3?raw=true) | [Strum](strum/crystal-rain.mp3?raw=true) |

Each column uses the same performance for the dry clip and all six presets. Each mono recording feeds both input channels equally at 48 kHz. The effects produce the stereo image. The BPM controls the synced echoes. Each stroke plays at its recorded speed. The strumming example uses a new rhythm.

## Sources

The [video demo](../video/soft-lotus.mp4?raw=true) uses an original arpeggio built from [single notes recorded direct by D. Smolken](https://github.com/sfzinstruments/karoryfer.emilyguitar/blob/b4920dc662fd9cad6dcaccdeecffdd91c8725d8c/readme.txt) ([CC0 1.0](https://github.com/sfzinstruments/karoryfer.emilyguitar/blob/b4920dc662fd9cad6dcaccdeecffdd91c8725d8c/LICENSE)).

For the MP3 demos, save these WAVs under the indicated filenames to [rebuild the MP3s](../development.md#refresh-the-listening-examples). The renderer checks the SHA-256 of each source.

| File | Performance | Recording used |
|---|---|---|
| `arp.wav` | [Clean Strumming & Arpeggio](https://freesound.org/people/loudernoises/sounds/453384/) by loudernoises | [Full prepared take](https://github.com/Longhin08/nam-chain-capture/blob/3bf4dad5242c2813b1952ff6dc1ba70c1dfc842f/poc/app/assets/di/Dedilhado%20e%20acordes%20%28loudernoises%29.wav), 10.24 s. The picking pattern suggests 68 BPM. |
| `strat.wav` | [clean guitar loop](https://freesound.org/people/mil_dew/sounds/613906/) by mil_dew | [Prepared loop](https://github.com/Longhin08/nam-chain-capture/blob/3bf4dad5242c2813b1952ff6dc1ba70c1dfc842f/poc/app/assets/di/Strat%20limpa%20-%20loop%20%28mil_dew%29.wav), first four bars at 71 BPM, 13.52 s with an 80 ms fade at the cut. |
| `riff1.wav` | Riff 1 by Daniel Farrell | [Original WAV](https://github.com/danieljfarrell/dry-guitar-samples/blob/cd4e940e13eebb378c193d3313754a74f34ff817/Riff%201.wav), rearranged into four bars at 72 BPM plus a held final chord. Individual strokes are placed on straight quarter and eighth notes with short fades. |

The Freesound pages for “Clean Strumming & Arpeggio” by loudernoises and “clean guitar loop” by mil_dew list both recordings under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). The [preparation notes](https://github.com/Longhin08/nam-chain-capture/blob/3bf4dad5242c2813b1952ff6dc1ba70c1dfc842f/poc/packaging/make_demo_dis.py) describe how the high-quality MP3 previews were trimmed, faded and peak-adjusted to produce the WAVs.

Daniel Farrell publishes Riff 1 under [CC0 1.0](https://github.com/danieljfarrell/dry-guitar-samples/blob/cd4e940e13eebb378c193d3313754a74f34ff817/LICENSE).

The CC0 dedications cover the source recordings. They do not grant rights to the finished demo video, the Soft Lotus artwork or third-party trademarks.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
