# Soft Lotus Reverb roadmap

## Current scope

Soft Lotus Reverb is an atmospheric reverb for shoegaze guitar. The [product requirements](requirements.md) define the release criteria. The [sound design notes](sound-design.md) explain the reference settings and tuning decisions.

- The [installation table](../README.md#install) lists the supported plug-in formats for Linux, macOS and Windows.
- On macOS the [standalone app](development.md#macos-standalone-app) hosts the same AUv3 effect that external hosts load.
- The [iPad development build](development.md#ipad-app-and-auv3) combines an AUv3 effect and standalone monitoring. Verify the simulator checks, signed hardware input, host interoperability and touch layout before offering an iPad release.
- The shared DSP combines compression, EQ, stereo delay, reverb and Symphonic. Diffusion and modulation produce the floating upper harmonics.
- Basic and Advanced share the signal flow, preset library, A/B comparison and 43 host parameters. Six factory programs ship as XML and are embedded in the plug-in.

## Beta preview

Before publishing a preview, verify the following on the release candidate.

- Run the Release builds and automated tests on all three platforms. Check host state recall, bus layouts, latency and tail reporting.
- Run the [native editor test](development.md#test-the-native-editor-on-linux). Check that Basic and Advanced agree after automation, preset edits, A/B switches and session reloads.
- Run the [ThreadSanitizer checks](development.md#threadsanitizer) for concurrent host and editor changes.
- Review the generated audio and parameter responses. Listen to held chords, muted attacks and decaying tails in all six programs. Check switching between serial and parallel routing and re-enabling bypassed stages.
- Measure CPU at 48 and 96 kHz with 256-sample buffers. Compare active playback, bypass and silence. Investigate deadline misses and confirm zero added latency.

## Formal beta

Record host versions and results for at least two DAWs on each supported OS. Cover 48 and 96 kHz with 128- and 256-sample buffers. Check insertion, automation, session reload, preset management and mono/stereo routing. Resolve reproducible audio dropouts, state loss and crashes before release.

## Release verification

- Extend testing to 44.1 kHz, 64- and 512-sample buffers, additional hosts and long sessions.
- Install each release archive in a clean environment. Verify factory XML installation, preservation of user presets, plug-in discovery and the [installation instructions](INSTALL.md).
- Check the release version, archive contents, notices and checksums against the [delivery requirements](requirements.md#13-ci-and-delivery).
