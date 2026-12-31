# Soft Lotus developer guide

[Overview](../README.md) · [Contributing](../CONTRIBUTING.md) · [Requirements](requirements.md) · [Roadmap](roadmap.md)

Run commands from the repository root. See [EffectChain.cpp](../SoftLotus/dsp/EffectChain.cpp) for the processing order.

## Source layout

The root CMake project loads iPlug2 from `modules/iPlug2` and adds the [SoftLotus](../SoftLotus) plug-in project. The entry files and `config.h` sit alongside `SoftLotus/resources/` and `SoftLotus/scripts/`, following the iPlug2OOS project layout. DSP, visualization, benchmarks and tests live in `SoftLotus/dsp/`, `visualization/`, `bench/` and `tests/` respectively. The audio rendering tools live in `tools/audition/`.

## Plug-in identity

Keep the manufacturer code `BABA` and plug-in code `Slts` stable. They identify the Audio Unit (`aufx Slts BABA`) and form the last eight bytes of the VST3 processor ID. The CLAP ID is `io.github.yasuyuki-baba.SoftLotus`.

Sessions saved with earlier pre-release AU or VST3 builds may require manual replacement. Save the sound as a user preset in the old build before switching, then load it in the new instance and check automation.

## Prerequisites

Install CMake 3.25 or later, Python 3.9 or later, Git and a C++20 compiler. Use Xcode on an Apple Silicon Mac running macOS 12 or later or Visual Studio with the Desktop development with C++ workload on Windows. For plug-in development on Debian or Ubuntu, install the following packages.

```sh
sudo apt-get install build-essential cmake ninja-build pkg-config \
  libfreetype-dev libfontconfig-dev libx11-dev libx11-xcb-dev libxcb1-dev \
  libxi-dev libxext-dev libxrender-dev libxrandr-dev libxfixes-dev libxcursor-dev \
  libgl-dev libgtk-3-dev libasound2-dev
```

### Native plug-ins and tests

```sh
git submodule update --init modules/iPlug2
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --config Release --parallel
ctest --test-dir build/native -C Release --output-on-failure
```

Use `cmake --preset linux-ninja`, `cmake --preset macos-xcode` or `cmake --preset windows-vs2022` to configure with the same generator as CI. Presets write to `build/<preset-name>/` by default. Set `-B` to pick a different build directory and pass `--config Release` when building with Xcode or Visual Studio.

### Test session state

On Windows and Linux, the VST3 integration test checks all 43 live values at startup and after each factory program change. It checks reset defaults separately and verifies that program changes refresh the host's parameter cache without sending automation edits. It also exercises processor-only program changes, automation in the same block, immediate session saves and concurrent state recall during mono-to-stereo bypass.

VST3 hosts can send a program to the processor and controller in either order. The plug-in tracks up to four outstanding notifications per slot in either direction. It also matches up to four recent explicit points per control in a program block. This includes points before the program and points in the immediately preceding automation block. If a program still awaits a callback and has no subsequent override in its block, points in the next block can also belong to that program. A block without control points ends this association. Factory values and interpolated samples do not create pending notifications. Each match consumes one point. A new independent stopped edit, a state or preset recall, or a new processing run clears outstanding matches. VST3 supplies no identifier linking a controller callback to a processor point. If the first stopped edit exactly matches an outstanding point, the plug-in can interpret it as that notification. A stopped bypass change takes effect immediately, including when it repeats an earlier value.

The portable `softlotus-adapters` test checks the scope and expected match counts of the CLAP source changes. Native configuration also checks the pinned iPlug2 anchors before compiling the generated copies.

Run the host tests through CTest. The [launcher](../SoftLotus/tests/run_host.py) sets `SOFTLOTUS_TEST_PRESET_ROOT` to a fresh temporary folder for each process and checks that the plug-in installed its factory presets there. Running the test binaries directly uses your personal preset library.

VST3 and CLAP tests exercise short stream reads and writes, channel layouts, tempo changes and fixed latency across resets. Both formats interrupt a block between automation points to verify that an older edit cannot overwrite restored state. VST3 checks multiple program changes in one block, delayed controller updates across playback stops, mixed program and parameter notification order, single-precision echoes, fresh edits after processor-only changes, and bypass readback before and after idle. It also checks automation offsets, constant and changing segments, bus activation across layout changes and non-finite input during bypass. CLAP repeats the restore check during a parameter flush and checks that fractional stepped values select the same note during processing, display and flush. It verifies that a stopped, active plug-in reports each tail change once. It also checks echo timing through tempo changes, fades and sleep, including echoes that reach Symphonic just before Delay fades out.

On macOS, `softlotus-au` registers the built Audio Unit in the test process and checks ClassInfo, preset and tail notifications, tempo retention when the host callback fails or disappears, and finite bypass output in all three layouts. The tests cover formatting both current and supplied values and rejecting invalid parameter IDs. The state tests verify that a change of preset slot during restore sends one notification after the new values are available. Failed loads preserve the edited sound and send no preset notification. They also restore a nonzero program slot, both embedded user references and an edited A/B comparison, then check the serialized payload.

### Extend the preset format

Version 1 requires 39 keys and defaults Shimmer to zero. Version 2 adds Shimmer as key 40. Version 3 adds `delaySync`, `delayLeftNote` and `delayRightNote`. The note indices run from 0 to 17 in groups of three (straight, dotted, triplet) for denominators 1, 2, 4, 8, 16 and 32. The audition renderer uses its BPM argument for synced delays. Older XML files default to manual timing. The plug-in accepts UTF-8 XML with or without a byte order mark. It ignores extra XML elements when loading factory and user presets. Saving a user preset writes only the current parameters. The build still validates the exact keys in the factory source files. When appending parameters, add the new version and total key count to `layouts` in [PresetXML.h](../SoftLotus/PresetXML.h), then update the factory XML and its generator together. Preserve previous layouts. The reader initializes parameters from their defaults before loading the complete set of keys for the stored version. Missing or duplicate keys in that set and unknown versions remain errors.

### Test the native editor on Linux

Linux CI and release builds enable the CLAP editor test. Locally this optional test starts its own Xvfb display and uses a temporary preset library. It drives the plug-in with XTest and checks individual Basic knob edits, A/B recall, factory and user preset reselection, user preset files, tab switching, resizing and reopening at 200% scale. Preset Undo tests cover browsing, independent edits on A and B, user references and clearing the backups on session restore. In Advanced it checks signal flow switches, threshold automation gestures and menu selections. The delete test answers the GTK confirmation on that display. Run it through CTest so the launcher isolates input and files.

The test records host gestures for wheel, drag, text and reset edits. It moves Shimmer while the host sends two automation events and checks that the editor, host and saved session agree. If the host rejects an edit and then automates the same control, retrying must preserve gesture boundaries, edits to other controls and newer manual edits. Factory navigation must request a parameter rescan and mark the session dirty. Loading a session from the host must refresh the values without marking the project as edited.

```sh
sudo apt-get install xvfb libxtst-dev libgl1-mesa-dri
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_TEST_EDITOR=ON
cmake --build build/native --target softlotus-editor-tests --parallel
ctest --test-dir build/native -R '^softlotus-editor$' --output-on-failure
```

The test uses the default layout and English menu positions. When changing those controls, check the rendered editor and update the test coordinates as needed.

### ThreadSanitizer

The normal test suite exercises concurrent edits, automation and state capture. To check the same operations for unsynchronized memory access, use a separate build. Install the [Linux editor test dependencies](#test-the-native-editor-on-linux) and a compiler with the ThreadSanitizer runtime.

```sh
cmake --preset linux-tsan
cmake --build build/linux-tsan --parallel 3
ctest --test-dir build/linux-tsan -L concurrency --output-on-failure --no-tests=error
```

The preset instruments the DSP, plug-ins and test hosts together. The concurrency label covers parameter snapshots and meter frames, VST3 program changes during saves, CLAP automation during save and recall, and live CLAP editor interactions. Remove `-L concurrency` to run the entire suite. To repeat a test, add `--repeat until-fail:10`. Review both access stacks in any report.

The Linux editor test disables the software rasterizer’s worker pool (`LP_NUM_THREADS=0`) while audio and GUI callbacks still run on separate threads. A standalone GTK 3 confirmation dialog can trigger the same system font worker reports without the plug-in. Only this Xvfb test uses [interceptor exclusions](../SoftLotus/tests/gtk.tsan.supp) for calls originating in the system GLib, PangoFT2 and Fontconfig libraries. To investigate an unfiltered run, use the command printed by `ctest --test-dir build/linux-tsan -N -V -R softlotus-editor` directly in a shell without those environment settings.

For a portable check without the plug-in SDKs, use GCC or Clang on Linux or Apple Clang on macOS.

```sh
cmake -S . -B build/threads -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DSOFTLOTUS_BUILD_PLUGIN=OFF -DSOFTLOTUS_ENABLE_TSAN=ON
cmake --build build/threads --target softlotus-thread-tests
ctest --test-dir build/threads -C RelWithDebInfo -L concurrency --output-on-failure --no-tests=error
```

Keep instrumented modules out of DAW search paths and release packages. Use the regular Release build for CPU measurements. The CI workflow offers an optional **Run the Linux concurrency tests under ThreadSanitizer** checkbox on manual runs. Push and pull request builds run the concurrency tests with normal Release settings.

## CI and packaging

CI runs on pushes to `main`, pull requests against any branch and manual dispatches. CI and release jobs cache the staged VST3 and CLAP SDKs by OS, architecture and the hash of the root `CMakeLists.txt`. Changing an SDK revision invalidates the cache. External actions are pinned to full commit SHAs.

CI and release builds use the same [build and test action](../.github/actions/build-and-test/action.yml). Add `-DSOFTLOTUS_BUILD_AUDITION=ON` to include the command-line renderer and its integration tests locally.

On macOS both workflows enable `SOFTLOTUS_ENABLE_PLUGIN_VALIDATION` and run the `softlotus-validate` target. Keep `IPLUG_DEPLOY_PLUGINS` off and use a Mac without an installed Soft Lotus AU. The target checks VST3 with pluginval. It verifies the built AU signature and uses a temporary, byte-identical copy in the user Components folder for auval and pluginval. Each format uses a separate temporary preset library. Validation refuses to replace an installed copy and removes its temporary copy on success or failure.

The iPlug2OOS layout uses a pinned Git submodule at `modules/iPlug2`. The submodule tracks the `integration2` branch of the iPlug2 fork. Each build directory stages VST3 SDK 3.8.0, CLAP 1.2.10 and the pinned CLAP helpers in its own `sdks/` folder. CMake fetches them on first configure and leaves the submodule untouched. To use an existing iPlug2 checkout with the SDKs installed, pass `-DIPLUG2_DIR=/path/to/iPlug2`.

[IPlugAdaptations.cmake](../SoftLotus/IPlugAdaptations.cmake) adapts build-directory copies of the iPlug2 numeric key filter and parameter parser so the editor and hosts accept either decimal separator. The XML format still uses a decimal point. The build also adapts AU bypass, tempo updates, tail queries and preset notifications and lets the CLAP plug-in process automation at its sample offsets. [CLAP processing](../SoftLotus/ClapProcessing.cmake) retains the last valid tempo and restarts the silence countdown when a tail becomes audible. [CLAP edit delivery](../SoftLotus/ClapEditor.cmake) retries rejected host events. The [edit queue](../SoftLotus/ClapEdits.h) preserves gesture pairs across state changes and coalesces excess edits by parameter if the queue fills. Check these adaptations when upgrading iPlug2.

The build produces `SoftLotus.vst3` and `SoftLotus.clap` in `build/native/out/` on Linux, macOS and Windows, plus `SoftLotus.component` on macOS. GitHub Releases packages each platform as `soft-lotus-reverb-<OS>.tar.gz` with a copy of the **Factory** folder. The plug-in can install these files on its own. The archive also includes a `licenses/` folder with notices for iPlug2, the VST3 SDK, the CLAP SDK and helpers, and Roboto. The macOS archive and disk image also include the MetalNanoVG MIT license from the pinned framework.

All platforms include [iPlug2-dependencies.txt](../SoftLotus/resources/iPlug2-dependencies.txt) for WDL, NanoVG, FontStash, NanoSVG, stb, GLAD and Khronos. Review these notices against the sources when updating iPlug2 or changing graphics backends. Packaging compares the archived copy with the checked-in file.

Soft Lotus uses GPL-3.0-or-later. All distributions include the GPL text and a project notice with the matching source tag. Make the corresponding source, dependency revisions and build scripts available to every binary recipient. For a private repository, supply source access or distribute the matching source alongside the binaries. For an untagged build, retain the exact checkout and any local changes. GitHub source ZIPs omit submodule contents.

The verifier checks both modules in the Linux and Windows archives. It matches the x86-64 ELF or PE headers to the target and requires the VST3 binary in `Contents/x86_64-linux` or `Contents/x86_64-win` respectively.

Linux packaging requires GNU `readelf` from `binutils`. CMake omits build-time library search paths from the Linux VST3 and CLAP modules. Packaging rejects either module if it contains an ELF `RPATH` or `RUNPATH` entry. The verifier checks the highest GLIBC symbol version required by each shipped module and rejects builds requiring newer than glibc 2.38. Build on a compatible distribution or sysroot if the check fails.

Edit [the factory XML files](../SoftLotus/resources/presets) to change the shipped sounds. CMake runs `SoftLotus/scripts/embed_presets.py` to embed the original files and compile their settings for fallback and offline rendering. The list in `SoftLotus/CMakeLists.txt` fixes the program order. Each version 3 XML file uses a `SoftLotus` root with a name matching the filename stem and one element per parameter ID in plain units.

Before changing a published sound, save its exact previous XML under `SoftLotus/resources/previous/<preset name>/<release tag>.xml` and keep earlier revisions there. For example, use `SoftLotus/resources/previous/Soft Lotus/v1.0.0.xml`. CMake embeds this history for matching only. At startup, the plug-in updates a file only if it matches a previous revision of that slot, allowing for LF or CRLF line endings. Keep the XML layout version independent of sound changes.

On Linux, copy `SoftLotus.vst3` to `~/.vst3/` and copy `SoftLotus.clap` together with `SoftLotus.clap.resources` to `~/.clap/`. Keep the CLAP resource directory alongside the plug-in so the editor can load its font. Alternatively, pass `-DIPLUG_DEPLOY_PLUGINS=ON` at configure time to deploy to the local plug-in directories.

A release tag such as `v1.2.3` sets the build version to `1.2.3`. CMake generates the plug-in version header, macOS bundle metadata and Windows resource values from this number. Use three decimal components without leading zeros. The maximum is `65535.255.255` because the plug-in version uses 16, 8 and 8 bits.

New build directories default to `0.0.0`. To reproduce a release locally, configure with `cmake -S . -B build/native -DSOFTLOTUS_VERSION=1.2.3` and rebuild. CMake caches the value. Pass `-DSOFTLOTUS_VERSION=0.0.0` to return to a development build.

The packaging script sets a 022 umask and normalizes permissions on the macOS and Linux distribution copies. On macOS it checks each component root, executable and resource before packaging and after expanding the final package. On a fresh Mac, install all formats and test them from a standard user account.

Packaging requires the default `SOFTLOTUS_ENABLE_TESTS=ON` and `BUILD_TESTING=ON`. For single-configuration generators such as Ninja or Unix Makefiles, set `-DCMAKE_BUILD_TYPE=Release` when configuring. Packaging stops if that setting is missing or selects another configuration. It rebuilds the Release plug-ins and reruns the CLAP and VST3 host tests (CLAP and AU on macOS) before staging.

The verifier checks the archived binaries, Windows file and product versions, macOS bundle versions, factory XML and font bytes. It compares license notices with the project files and configured SDKs, and rejects unexpected files left in bundles by previous builds. A manual release run on a branch creates artifacts for inspection without publishing a release.

After a native Release build, run `bash SoftLotus/scripts/package-release.sh Linux` (or use `macOS` or `Windows` on that platform). CI and CD run the same command after validation. Packaging uses the configured version and the verified plug-in payload in the [iPlug2OOS release formats](https://github.com/iPlug2/iPlug2OOS/blob/7497b0e913fdd1aa0537c1748bafb7a0c61442c3/.github/workflows/release-native.yml).

- macOS uses `pkgbuild`, `productbuild`, `pkgutil` and `hdiutil`. The DMG contains a system-wide PKG with selectable AU, VST3 and CLAP components. The script checks the arm64 architecture and bundle signatures, compares the expanded plug-in files with the staged files and verifies the disk image.
- Windows uses Git Bash and Inno Setup 6.3 or later. Put `ISCC.exe` on PATH or use the default Inno Setup 6 location. The ZIP contains an x64 installer with selectable VST3 and CLAP components.
- Linux ships the manual tarball only. Copy the VST3 bundle to `~/.vst3/` and the CLAP file and resource directory to `~/.clap/`.

### macOS signing and notarization

Local builds, pull requests and ordinary manual CI builds use ad hoc plug-in signatures and unsigned installers. No signing credentials are required for them.

Set up the `macos-signing` environment in this repository. Restrict deployments to trusted `main` and release tags, and restrict creation of `v*` tags to trusted release maintainers. Do not add these credentials as repository-wide secrets.

- Set `APPLE_TEAM_ID` as an environment variable.
- Add `APPLE_SIGNING_P12_BASE64` (base64 of the password-protected PKCS#12 containing both Developer ID Application and Developer ID Installer identities and their private keys) and `APPLE_SIGNING_P12_PASSWORD` as environment secrets.
- Add `APPLE_NOTARY_EMAIL` and `APPLE_NOTARY_PASSWORD` (the Apple Account app-specific password) as environment secrets.

From `main`, run **CD Release** with **Sign and notarize a macOS candidate from main without publishing a release** selected. Select the artifact option only if you want to download the candidate. No tag or GitHub Release is created. The signing job runs on a GitHub-hosted Mac and removes its temporary keychain after packaging. It signs the three staged plug-ins, the product package and the disk image, then submits the disk image to Apple. It verifies the stapled ticket and recomputes the DMG checksum before uploading anything.

A pushed release tag on `main` history publishes only after the signed macOS job and the Linux and Windows builds succeed. Test installation, upgrades and removal on a clean Mac before publishing.

All platforms also provide a manual tarball. The script stages the bundles, notices and guide in a temporary directory under `dist/`. Check the archive and checksum in `dist/` using the [installation guide](INSTALL.md). Every archive includes this guide.

## DSP tests and benchmarks

For a DSP and benchmark build, pass `-DSOFTLOTUS_BUILD_PLUGIN=OFF` to build without iPlug2 or plug-in SDKs. The following commands build the portable tests in a separate directory and write benchmark results to `build/core/benchmarks/`.

```sh
cmake -S . -B build/core -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_PLUGIN=OFF
cmake --build build/core --config Release --target softlotus-tests
ctest --test-dir build/core -C Release --output-on-failure
cmake --build build/core --config Release --target softlotus-benchmark-run
```

The portable test runner calls separate suites in [tests](../SoftLotus/tests). Add DSP regression cases beside the related effect tests. The [benchmark](../SoftLotus/bench) shares the DSP and command-line settings between `TimingBenchmark.cpp` and `BehaviorBenchmark.cpp`.

Build the `softlotus-hall-transitions` target and run the executable from the build directory to measure the block in which reverb processing stops. It reports the median and maximum of seven runs in microseconds for bypass and natural decay at 96 and 192 kHz with 64- and 128-frame buffers. Compare the same configuration on the same machine.

Build and run `softlotus-stability` for an offline stress test. It interleaves three stereo DSP instances for ten minutes of audio each at 48 and 96 kHz, switches all six sounds, varies block lengths and automates pre-delay, feedback and modulation depth. It checks for non-finite samples, peaks above unity and completely silent instances.

The Shimmer path interpolates four octave voices together using SSE2 or NEON. Reverb uses the same branchless interpolation for fractional reflection and modulation taps. Other targets use scalar interpolation. Compare renders on the same architecture and compiler, especially during changes to Shimmer and pre-delay.

Run `softlotus-benchmark --buffer-sizes 64,128,256,512 --output metrics.csv` to cover all six factory sounds and four additional cases at both rates. Specify sample rates in Hz, for example `--sample-rates 48000,96000`. The benchmark accepts 8000 to 384000 Hz and positive integer buffer sizes that fit at least one measured block. The bypass case disables all five effect stages while audio flows through the processor. The silence case starts Soft Lotus with silent inputs and measures idle processing.

The benchmark expresses elapsed processing time as a percentage of each block's audio duration. At 256 samples, the reference case and each factory sound must meet both [CPU limits](requirements.md#8-cpu-budget). The average (`avg_cpu_percent`) and nearest-rank 99th percentile (`wall_p99_percent`) have limits of 5% and 8% at 48 kHz, or 9% and 14% at 96 kHz. Exceeding a limit adds `cpu_avg` or `cpu_p99` to `fail_reason`. Override the P99 limits with `--cpu-p99-48` and `--cpu-p99-96`. The older `--cpu-peak-48` and `--cpu-peak-96` options now set the same P99 limits.

Inspect `wall_p999_percent`, `peak_cpu_percent` and `overruns` even when the benchmark passes. An overrun means a block took longer to process than its audio duration. Where `CLOCK_THREAD_CPUTIME_ID` is available, compare `thread_at_wall_peak_percent` with `peak_cpu_percent` to see how much CPU time the slowest block consumed. The independent thread peak may occur on another block. Thread timing includes the two elapsed clock reads and can slightly exceed elapsed time.

The [CSV comparison tool](../SoftLotus/scripts/compare_benchmarks.py) checks average and P99 regressions across matching cases. Both files must include `wall_p99_percent`. If the current CSV repeats a case, the tool compares every occurrence against a single baseline or pairs equal numbers of runs in file order. Other repeat counts cause an error. Use `--p99-ratio` (formerly `--peak-ratio`) to override the default ratio of 1.20. Latency increases and additional overruns are checked separately.

To investigate intermittent peaks, run the following command on an otherwise idle machine.

```sh
build/native/softlotus-benchmark --spike-check --sample-rates 96000 --buffer-sizes 64,256 --output spikes.csv
```

This timing-only mode rotates Velvet Haze, Soft Lotus and a fixed arithmetic loop for ten rounds per configuration. Each case measures eight seconds after warmup. Compare `peak_block` (zero-based after warmup) across rounds with identical settings. Peaks at the same position warrant checking the corresponding DSP state. Misses in the arithmetic control indicate that the environment can also introduce spikes. Its cost depends on the CPU and compiler. Only the two presets use the normal CPU thresholds at 256 frames. Exit code 2 means a threshold failed and the CSV is still available.

To test the software denormal fallback on a machine with hardware flushing, configure a separate build with `-DSOFTLOTUS_BUILD_PLUGIN=OFF -DSOFTLOTUS_FORCE_SOFTWARE_FLUSH=ON` and run the unit tests.

CI uses `softlotus-behavior-run` to check parameter responses and generate listening samples under `build/native/behavior/`. GitHub Actions keeps the `behavior-linux`, `behavior-macos` and `behavior-windows` artifacts for three days. Run `softlotus-benchmark-run` locally to measure CPU usage.

The build uses the [iPlug2OOS CMake template](https://github.com/iPlug2/iPlug2OOS/tree/511622896f88f6fae5ad6ad1e767436696781490).

### Native host timing

With the plug-in, tests and benchmarks enabled, run the native test hosts against the built modules. The target runs VST3 on Linux and Windows, and CLAP on all three desktop platforms.

```sh
cmake --build build/native --config Release --target softlotus-host-benchmark-run
```

The target writes `build/native/benchmarks/host/vst3.csv` and `clap.csv` for the available formats. Each case uses a fresh stereo instance, 256-frame float buffers at 48 and 96 kHz, about one second of warmup and eight seconds of measurement. Only the host's process call is timed. The benchmark runs offline and reports deadline misses without applying the portable DSP pass criteria.

- Both formats measure steady playback and changes to effect order and modulation placement.
- VST3 also measures Mix, Mid Frequency and Decay ramps encoded as one endpoint per block, plus cycling through the six factory programs.
- CLAP also measures a Mix event at every sample, a synchronized delay at 100-140 BPM with per-sample tempo increments, and resuming after a gap of one buffer every 16 blocks.

Compare the average, P99, maximum and overrun count across repeated runs on the same machine. For program, routing and wake cases, `event_blocks`, `event_avg_percent`, `event_peak_percent` and `event_overruns` isolate the blocks that carry the change. `peak_block` counts from zero after warmup. The `audio_hash` includes both output channels and warmup. Use it to check repeatability with the same toolchain and architecture. A different hash warrants a sample comparison.

Continuous Mix, Mid Frequency, Decay and synchronized tempo changes can run through the stereo SIMD path. A fixed buffer holds at most 128 samples of targets within the current callback. Each stage consumes its target at the original sample offset. Mid Frequency sweeps interpolate the four bell coefficients in two double-precision pairs on SSE2 and NEON. The filter uses the resulting four single-precision coefficients for both channels. Silent catch-up after a host gap can advance the same tiles while discarding the output. Unsupported automation lanes, route transitions and partial tiles retain the general processing path.

## macOS standalone app

Run these commands from the repository root. After launch, select an audio input device and grant microphone access in macOS to process external audio.

```sh
git submodule update --init modules/iPlug2
cmake -S . -B build/standalone -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_STANDALONE=ON
cmake --build build/standalone --config Release --target SoftLotus-app --parallel
open build/standalone/out/SoftLotus.app
```

## Render audio examples

The default input is a synthesized arpeggio at 76 BPM. This build uses the same prerequisites as the DSP tests. It needs no plug-in SDKs.

```sh
cmake -S . -B build/audition -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_PLUGIN=OFF -DSOFTLOTUS_BUILD_AUDITION=ON
cmake --build build/audition --config Release --target softlotus-audition
```

Multi-configuration generators such as Visual Studio place the executable under `Release/`, for example `build/audition/Release/softlotus-audition.exe`.

To audition the reference guitar, use FFmpeg to extract the dry excerpt as stereo PCM. With `--reference-pcm`, the renderer uses that performance, with at least six seconds for the tail. Longer Decay settings extend the render to include the selected decay time, rounded up to whole seconds.

```sh
ffmpeg -i "reference.mp3" -ss 7.85 -t 8.90 -map 0:a:0 -ar 48000 -ac 2 -f s16le build/audition/reference-input.s16le
```

To write WAV files directly, pass a zero-based preset index. The argument `preset` selects that patch's Reverb Mix.

```sh
build/audition/softlotus-audition 76 0 preset build/audition/dry.wav build/audition/soft-lotus.wav
```

Add `--reference-pcm build/audition/reference-input.s16le` to render the reference guitar. Use `--no-symphonic` to bypass Symphonic.

### Refresh the listening examples

Install FFmpeg with the libmp3lame encoder and build the audition renderer above. Place the [three reference WAVs](audio/README.md) in `build/audition/guitars/` with the indicated filenames.

```sh
python3 tools/audition/render_samples.py build/audition/softlotus-audition build/audition/guitars
```

The script verifies the source hashes and checks that every preset receives the same input for each performance. It keeps factory settings and applies a constant playback gain per clip. It targets −20 LUFS, lowering the whole set if any clip needs more peak headroom. It checks integrated loudness and true peak after MP3 encoding. The [listening table](audio/README.md) links all 21 clips. The renderer also assembles `soft-lotus-guitar-demo.mp3` from the original WAVs with the same gains. It leaves half a second between dry and processed takes and one second between pairs. Use the printed start times to update the [README](../README.md#listen) if a recording changes. Check the attack and the end of each tail.
