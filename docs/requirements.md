# Soft Lotus Reverb plug-in requirements

## 1. Purpose

Build an atmospheric reverb for shoegaze guitar in desktop DAWs and on iPad.

## 2. Sound and character

The defining sound is a dense, spacious tail with floating upper harmonics. Preserve clarity while the player is performing and let the tail spread into the gaps. Aim for an ethereal, floating and mysterious character.

## 3. Scope

### 3.1 Targets

Build VST® 3 and CLAP desktop plug-ins for Linux, macOS and Windows. Deliver the macOS Audio Unit as an AUv3 extension inside the standalone monitoring app. Target Apple Silicon (arm64) only on macOS 12 or later.

Target iPadOS 16 or later with an AUv3 effect and a standalone app that hosts the same extension. Preserve the desktop parameter addresses, six factory slots, presets, A/B session data and DSP. Support touch editing, rotation and compact host windows. Require explicit opt-in to live monitoring and stop it on unsafe output routes, interruptions and backgrounding. Keep the microphone permission in the containing app.

### 3.2 Outside the initial release

AAX, an advanced modulation matrix, and convolution using imported impulse responses are outside the initial scope.

## 4. Functional requirements

Keep stereo in and out (2-2) as the default and mono in and out (1-1) as the second layout. Offer mono in and stereo out (1-2) as the third. Treat a single input as identical left and right signals. Average both processed channels before blending with the dry mono input for 1-1.

Follow Compressor and EQ with Chain PreDelay and the selected routing. Support reverb, Symphonic, and stereo delay. Store the settings for every stage with the preset.

## 5. User interface and controls

Open About from the product logo in Basic or Advanced. Show the build version, active format, credits and links to the product website and GitHub. Embed only the active format's artwork and leave the standalone build unbranded by format. Opening and closing About must preserve the view and session.

Resize the macOS standalone window automatically when switching between Basic and Advanced. Preserve the width and prefer a taller window for Advanced. In VST3, CLAP and macOS AUv3, request the new size and respect the host's final dimensions. Keep scrolling available in macOS AUv3 when the controls exceed the available space.

In the macOS standalone app, open **Audio Settings** from the gear beside **Monitor** or with **Command-comma**. Require monitoring to stop before edits. Default input and output to **System Default** and allow independent device selection without changing macOS defaults. Offer a **Mono** input channel or **Stereo** input pair and an output pair. Save these settings separately from presets.

Follow the hardware sample rate and buffer size by default. Request explicit rates and buffer sizes in frames only on **Monitor**. Warn that shared hardware changes may affect other apps. Show estimated round-trip latency based on buffer durations. Start with monitoring off and require headphones or an external output. If a selected device is missing or the output is unsafe, keep monitoring off or stop it without switching devices. Require a manual restart after reconnection or reselection.

Share A/B comparison across Basic and Advanced. On first use, B starts with the saved settings for A's selected preset unless the user copied A first. Each side retains its own slot and all parameter values. Copy replaces the inactive side. Preset changes and automation affect only the active side. Save the active side and alternate sound with the session.

When a host saves during a preset recall, A/B switch or Undo, return one complete sound and its matching references. Report a user sound to AU hosts by name with preset number -1 while preserving the internal factory slot.

Store the zero-based factory slot in the `slot` attribute of each initialized side (`A` or `B`) in the session XML. Restore the side’s `Current` values without reapplying the factory settings. Keep stage switches available while dimming and disabling bypassed controls. Chain PreDelay applies to the whole processed path.

Basic has one row of six knobs. Each shares one host parameter with Advanced. Symphonic controls its mix, Echo controls delay mix, Decay controls reverb decay (DAW ID 0, 0.3-40 seconds), Tone controls High Decay (1-10), Shimmer blends the octave return and Mix controls Output Mix. Double-clicking resets that parameter to its default. Disable Tone, Shimmer and Decay together when Reverb is off.

Show the lotus visualizer only in Basic. While visible, hold the highest input and output block RMS between frames so short attacks can release petals. Skip measurement while hidden. When returning from Advanced, start with the current settings and discard previous levels and petals. Keep soft waves visible at rest. Use input level to spread the waves and release drifting petals. Let output level control their glow. Fade between palettes based on the reverb and Symphonic bypass switches. Keep the original blue-violet and pink for Reverb with Symphonic. Use Mix and modulation depth to adjust saturation. Repeat petal bursts at the left and right delay times. Let Delay Mix control brightness and Feedback control fading cross-channel repeats. Stop repeats when Delay is bypassed. Show the same interactive signal flow in Basic and Advanced. Let either view toggle the five effects, dim bypassed stages and show parallel branches. Keep the strip in sync with the Advanced controls, preset changes and host automation.

Advanced groups 43 host parameters into 38 panel controls and the shared Routing menu. Display Threshold and Threshold Trim as one -60 to 0 dB slider. Retain both host bindings and their recalled values until edited. Display centered delay balance as L=R and offsets as L or R plus the absolute amount. Use a 1-10 High Decay menu linked to Basic Tone. Hide the three parallel controls in both serial modes without resetting their values.

The Ratio dropdown combines the finite ratio and Infinite Ratio parameters. Offer 2:1, 4:1, 8:1 and ∞:1. Display other recalled ratios unchanged until the user selects a new value. Show all six routes as diagrams in a single Routing menu beside the signal flow in both views. Apply the order and modulation position in one grouped edit. Basic Mix and Advanced Output Mix share a parameter. Group Chain PreDelay, the three parallel controls and Output Mix under Output. Keep Output Mix in the same position across routes. Reverb PreDelay and Mix stay in the Reverb group. Use a linear dry/processed blend and smooth changes over 30 ms. Parallel routing takes precedence over Reverb First.

Apply each preset recall, A/B switch, session restore and compound control edit as a complete set of DSP targets at a block boundary. If a grouped edit overlaps the read, keep the previous complete settings for that block. Only publish changes from a block or CLAP parameter flush if its starting snapshot is still current. A manual edit to one control takes priority over older events for that control. Keep automation on other parameters. Never wait for the editor on the audio thread.

Apply CLAP points and discrete VST3 changes at their sample offsets. Truncate fractional CLAP values for stepped controls consistently in playback, flushes and host displays. Interpolate continuous VST3 values between points in normalized units, starting from the preceding block's final value. Preserve each effect's smoothing. Apply a VST3 program change before individual parameter points at the same offset. During playback, the processor queue determines the sound and saved values. Delayed controller notifications must preserve later edits even when a program change and its control points span adjacent blocks. A processor-only program change must leave the controls editable while stopped. Keep VST3 bypass readback in sync with saved state. Delayed Bypass and program callbacks after playback stops must preserve the last processed settings. Display and parse all six factory names in the VST3 Preset parameter. Reject malformed numbers and normalized preset values outside 0 to 1. For AU, format the current parameter value when the host omits the value. Notify the host after a successful preset change or a restore that changes the current program slot.

In Advanced, Sync switches between manual times and independent left and right note menus. Preserve both pairs. Resolve straight, dotted and triplet lengths from 1/1 to 1/32 at the host tempo, initially 120 BPM. Cap each tap at 12 seconds. Follow CLAP transport events within a block, including tempo increments. Keep the last valid tempo in all three formats when the host omits it or sends an invalid value. Crossfade tempo and division changes over 30 ms. Use the same times for audio, petal echoes and tail reporting.

Estimate the host tail in samples from the current settings. Count alternating delay taps down to -90 dB, allowing an extra dB of attenuation for each dB of positive gain on the delay return and in enabled stages downstream. With nonzero feedback, allow up to 4 dB for transient peaks from the feedback filter. Reduce this allowance by any attenuation from Delay Mix and negative Delay Level. When Symphonic follows Delay, allow up to 3.01 dB more at full Symphonic Mix for two voices adding in phase.

For reverb, start with 1.5 times Decay plus 250 ms. Allow 24 dB for sustained resonances plus any positive gain along the reverb path, including the compressor, EQ bands and upstream levels. Extend the estimate by 1/90 of the base duration per dB. Allow at least 1.5 seconds for the fixed diffusers and extend this minimum by 1/90 per dB above 30 dB of total gain. Include both pre-delays where applicable and allow at least 100 ms for filtering, modulation and transitions. Extend this margin for boosted low-frequency Mid EQ settings that ring longer. Add serial tails and take the longer audible branch in parallel. Report zero for fully dry output.

When CLAP automation replaces a queued editor value, discard the obsolete value while keeping gesture boundaries and other controls intact. Notify hosts that support tail changes during an active parameter flush, even if audio processing has stopped.

Keep CLAP awake through audible fades and tap changes. When a host relies on the plug-in for sleep decisions, count the downstream tail from the end of the transition. Allow sleep as soon as Output Mix reaches fully dry and the output is quiet.

Preserve the hidden wet history during continuous CLAP processing. Use the steady sample clock to detect sleep. Advance through silence for a gap up to the size of the incoming buffer. Discard older history for longer gaps to bound the cost of waking up. If the clock is unavailable, discard history on a stop and restart.

Keep the stereo width coefficient at 0.88 from the first sample. Keep the default Decay at 3.4 seconds.

## 6. Sound design

Use Symphonic on the delay and reverb tails to control the floating sound after the strings are muted. Use the 51:5 Symphonic rate ratio and bypass octave processing at Shimmer 0%. Blend an optional octave above the late reverb independently of modulation. Allow an extra 2.2 seconds of tail when active. The reference settings and implementation estimates are documented in the [sound design notes](sound-design.md).

## 7. Latency and plug-in delay compensation

Add and report **zero samples** of processing latency in every routing and channel layout. Wet pre-delay, echoes and reverb decay are part of the sound. Report the tail separately.

## 8. CPU budget

Target these limits for one stereo instance at a 256-sample buffer. Measure elapsed processing time per block as a percentage of the block's audio duration. At least 99% of measured blocks must meet the P99 limit.

| Sample rate | Average CPU limit | P99 CPU limit |
|---|---|---|
| 48 kHz | 5% | 8% |
| 96 kHz | 9% | 14% |

Keep P99.9, the maximum and the overrun count for diagnostics. Investigate missed deadlines separately and verify zero overruns during live DAW testing.

## 9. Default sound

- Soft Lotus uses 1/8 and 1/8D echoes at -1 dB (250/380 ms when Sync is off), FB 72%, RVT 3.4 s, and Symphonic at 1.6 Hz, 75% depth, 55% mix and +5 dB.
- Smooth parameter changes over **20-50 ms**.

## 10. Fail-safe behavior

Replace non-finite input samples with zero and continue processing. Keep the Mid EQ stable during low-frequency sweeps at high sample rates. If an EQ channel produces a non-finite sample, silence that sample and reset only that channel's filter state. Keep soft clipping in the delay feedback path. Before blending with dry audio, use stereo-linked peak limiting with a **-0.5 dBFS** sample ceiling. Pass ordinary levels unchanged when the limiter is idle. Preserve zero added latency.

## 11. Preset compatibility

Use the XML in `SoftLotus/resources/presets` as the source for the six factory programs. Set `pluginVersion` on the generated copies at build time. Embed these copies and their values in host program order and include the same XML in each release. At instance creation, install missing Factory files and create the User folder. Refresh the build stamp only on a copy matching the current factory source, allowing for LF or CRLF. Preserve local edits and User files. Read local XML first, falling back per program if a file is invalid or inaccessible. Keep disk access and XML parsing out of audio processing and host program changes.

In both views, separate Factory and User in the preset menu. Read user presets from disk at selection time. Keep the current sound if the selected file has disappeared or become unreadable. Report unusable XML files and filename mismatches in the preset menu. Support Japanese preset names and edit Unicode code points without splitting them. Reject invalid UTF-8 before modifying the library. Make Factory read-only in the editor. Save As creates a new user XML file. Save, Rename and confirmed Delete apply only to an unchanged library entry. At confirmation, cancel a pending library edit if the selected preset or A/B side differs from the one that opened the menu. Store the reference values of user sounds with each side in the session so edits can still be detected if the file changes or disappears.

On macOS, never prompt for a folder during AUv3 scans or when the AUv3 or standalone editor opens. With no folder selected, **Save As...** opens **Choose a User Preset Folder**. Suggest the VST3 and CLAP User folder when available. Accept an existing `User` folder or its `Presets` parent. After **Choose Folder**, continue directly to preset name entry. **Cancel** aborts the save and leaves the folder unset, so the next **Save As...** prompts again. With a folder selected, **Save As...** goes directly to name entry.

In these editors, disable User file operations until a valid folder is selected. Share the selection across both hosts outside the DAW session. Cancelling **Choose User Preset Folder...** preserves the current choice. **Forget User Preset Folder** clears it and disables User. Switching or forgetting folders must leave files in place and cancel pending edits to the previous folder.

Never fall back to the sandbox User folder automatically. Keep **Choose User Preset Folder...** available even if access fails. Audio processing, Factory presets in their original location and DAW session recall must work without a User folder.

In Basic and Advanced, compare all 43 current parameters with the selected preset after edits, automation and session recall. Show an asterisk only while values differ. Reselecting the current preset from the menu must restore its library settings, notify the host of each changed parameter and preserve the other A/B side.

Switch presets immediately without a confirmation prompt. When a successful editor recall replaces an edited sound, keep its values, factory slot and user reference for Undo. Keep one edit per A/B side across editor reopenings. Browsing unedited presets and failed recalls leave the backup intact. Show Undo beside the preset name only when available. Undo restores the edit and keeps any edits to the outgoing sound in its place. Exclude these backups from saved sessions and clear both on session restore.

Store DAW sessions as UTF-8 `SoftLotusSession` XML, version 1. Save both initialized sides, their factory slots, all 43 values, any user references and the active side. Validate the entire document before changing the sound. Preserve the VST3 bypass flag. Reject binary sessions and unsupported XML versions without changing either side or the current selection.

Use preset XML version 1 for Factory, User, session values and embedded user references. Require all 43 parameter keys exactly once. Ignore unknown parameter elements. Reject unsupported layouts without modifying the files.

Record the build as `pluginVersion` on sessions and preset files. The `version` attribute identifies the schema. Current XML remains readable when the build number differs or is absent.

| Host ID | Control |
|---|---|
| 28 | Output Mix |
| 29 | Infinite Ratio |
| 30-31 | Pre Reverb, Wet PreDelay |
| 32-37 | Threshold Trim, delay balance, Reverb Share, R+D Mix, R+D Level, Parallel |
| 38 | Reverb First |
| 39 | Shimmer |
| 40-42 | Delay Sync, Left Note, Right Note |

Keep parameter IDs 0-42 stable. Never reuse or redefine existing IDs. The first public release establishes the compatibility baseline.

For intentional compatibility changes, state the policy (breaking or compatible) in the PR, record the reason and migration steps, update `SoftLotus/tests/fixtures/compatibility_breaks.json`, and add or update the corresponding regression test.

## 12. Runtime quality

Verify stable real-time playback at 48 and 96 kHz. Keep CPU use practical under normal conditions and address noise, clipping and denormals.

Fade the reverb stage out over 30 ms on bypass. Fade it back in over 30 ms, except when restarting a fully bypassed serial reverb at 100% Reverb Mix. In that case allow 180 ms plus Reverb PreDelay for the return to build. Once fully off, pass the input through in serial routing and return silence from the parallel reverb branch. Clear the reverb history and discard input that reaches the reverb while it is fully bypassed. Keep upstream delay buffers running so later echoes can enter the reverb after it resumes. With reverb enabled, preserve delayed reflections and the natural tail during silence. Keep modulation phase and parameter smoothing current while idle. After an impulse, the reverb must decay in silence even when Decay and High Decay change simultaneously.

## 13. CI and delivery

Keep the iPad development build separate from desktop releases. Verify the unsigned app archive and exercise the installed extension and standalone editor on the iPad simulator. Test physical audio routes on a signed device build before distribution.

Use GitHub Actions to automate at least the following:

- Linux, macOS and Windows builds and automated DSP and CLAP tests. Run the VST3 integration test on Linux and Windows and the AUv3 host and state tests on macOS. Test the native editor on Linux. Linux CI also exercises software denormal handling and audio behavior.
- The Linux editor requires direct GLX rendering, OpenGL 3.2 and GLSL 1.50. On servers with multiple independent X11 screens, check each default visual, color depth and EGL availability before querying GLX. Reject invalid parents and unsupported rendering without opening a floating window or interrupting the host. Release editor resources even if the host destroys the parent first and then sends resize or scale notifications. Repeated CLAP parent requests must leave at most one editor window open.
- Preserve the Linux host's EGL context and surfaces during attachment, rendering, scaling and removal. Honor dimensions supplied before attachment and while the CLAP editor is hidden. When the host rejects a larger size, keep all controls within the current window and preserve the accepted display scale.
- Required-document checks for `docs/requirements.md` and `docs/roadmap.md`.
- DSP and host latency reporting checks in the automated test suite.
- Generation of input/output WAV files and a listening checklist.
- Expected response checks for mix, pre-delay, compressor level, EQ brightness, Symphonic level and feedback.

Run CI on pushes to `main`, pull requests targeting any branch, and manual requests. Each CI run has one Release build per OS, using Ninja on Linux, Xcode on macOS, and Visual Studio 2022 on Windows. The Linux job also checks that the required documents exist. Require passing checks before merging.

CI and release jobs share the same CMake presets and Release tests. Test the command-line audio renderer on all three platforms. Validate the macOS VST3 with pluginval and the embedded AUv3 with auval before packaging. Include the installation guide, factory XML files and the iPlug2, VST3 SDK, CLAP SDK, CLAP helpers, Roboto and M PLUS 1p notices in each archive. Include the GPLv3 text and the GPL-3.0-or-later grant. For tagged releases, include the command to check out the matching tag and submodule. For untagged builds, direct recipients to the distributor for the exact source. Include the full MetalNanoVG MIT license on macOS. Verify the x86-64 architecture of both Linux and Windows modules and their VST3 bundle paths. Check both Linux plug-ins against the glibc 2.38 baseline before generating checksums.

Provide a selectable package in a macOS disk image and an x64 setup executable in a Windows ZIP. Linux ships only the manual tarball. Keep manual tarballs on every platform. Set the UID and GID of each tar entry to 0 and omit user and group names. Verify mode `0755` for directories and plug-in executables and `0644` for other files in Linux and macOS tarballs. Include the VST Compatible logo beside the notices so the installation guide works offline.

When installing on the macOS startup volume, create `~/Library/Application Support/Soft Lotus/Presets/User/` for the logged-in user even if only the app and AUv3 are selected. Preserve existing presets. AUv3 and the standalone app still require explicit folder access. The Windows installer leaves the per-user preset library to the plug-in.

Derive the release version from a `vMAJOR.MINOR.PATCH` tag. Publish only when the configured project and plug-in versions agree with the tag. Default development builds to `0.0.0`. Verify each archive against the built binaries, factory presets and required notices. Publish a SHA-256 file alongside each archive after rechecking downloaded artifacts. A manual release workflow run on a branch builds and uploads artifacts for inspection.

Use the local DSP benchmark at 48 and 96 kHz with 256-sample buffers to check average and P99 CPU. Confirm that the measured latency is zero.

## 14. Phased test matrix

Start with the smallest automated matrix and the required manual checks.

| Run | Coverage |
|---|---|
| Minimum CI on each change | Linux, macOS and Windows Release, documentation consistency, latency reporting, impulse/sweep/pad/staccato/noise audio artifacts, and automated parameter-response checks. |
| Required manual checks, MVP through beta | At least two DAWs on each OS, 48/96 kHz and 128/256 samples. |
| Extended pre-release checks | 44.1 kHz, 64/512 samples, additional DAWs and long-running stability. |

Beta preview requires the minimum CI matrix, including audio generation. Formal beta requires both minimum CI and the required manual checks.

## 15. Signal flow

`Input -> Pre-emphasis -> Compressor -> EQ -> Chain PreDelay -> Reverb -> Stereo Delay -> Symphonic -> De-emphasis -> Stereo Reflections -> Peak Limiter -> Output Mix`

This is the Soft Lotus preset path. Stereo reflections add width when both Reverb and Symphonic contribute to the processed signal. Output Mix blends the limited signal with the original input. In Delay to Reverb mode, Pre Reverb inserts modulation between the two stages. In reverse and parallel modes, modulation precedes or follows the whole pair. See the [routing table](user-guide.md#delay-reverb-and-modulation-order) for all six combinations.

## 16. Beta acceptance criteria

1. Major DAWs can launch, insert, save and reload the plug-in.
2. Knob changes avoid audible breakup and sudden level jumps.
3. Ship all six factory programs in order - Soft Lotus, Lotus Choir, Endless Bloom, Prism Drift, Velvet Haze and Crystal Rain.
4. Preserve the dense tail and floating high harmonics as held chords decay.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
