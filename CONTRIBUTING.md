# Contributing to Soft Lotus

<img align="right" alt="VST® Compatible" src="docs/licenses/vst-compatible.png" width="96">

[Developer guide](docs/development.md) · [Product requirements](docs/requirements.md) · [Roadmap](docs/roadmap.md)

## Report a problem

Describe what you heard or saw, what you expected and the shortest steps that reproduce it. Include your OS, host, Soft Lotus version and plug-in format (VST® 3, CLAP or Audio Unit). For audio problems, include the preset, edited controls, channel layout, sample rate and buffer size. For editor issues, include the view and display scale.

A short dry recording and the matching output are useful if you can share them. Remove private session information before attaching files.

## Make a change

1. Start a focused branch from the latest `main`. Use a short name such as `fix/delay-bypass` or `docs/preset-guide`.
2. Follow the [build instructions](docs/development.md#native-plug-ins-and-tests). Add a regression test for a bug fix. If the change needs a manual check, record the steps and result.
3. Keep the shared signal path in `SoftLotus/dsp/`. Keep allocations, blocking locks and file access out of the audio callback. Preserve parameter IDs, factory program order and saved sessions.
4. Update the relevant user or developer guide. Describe sounds using the plug-in's own terminology.

## Check your work

- **DSP** - Run the portable suite below. Compare the same performance before and after at matched loudness. Document the sample rate, tempo, layout, preset and mix. Check bypass, silence and transitions as well as sustained notes. For timing or tail changes, run the [benchmarks](docs/development.md#dsp-tests-and-benchmarks).
- **Editor, presets or host integration** - Run the native suite. Check Basic and Advanced, preset recall, A/B, automation and reopening a session. Attach screenshots for visible changes.
- **Documentation or packaging** - Check relative links and file names on a case-sensitive filesystem. For packaging changes, inspect the archive and verify its checksum.

```sh
cmake -S . -B build/core -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_PLUGIN=OFF
cmake --build build/core --config Release --target softlotus-tests
ctest --test-dir build/core -C Release --output-on-failure
```

## Open a pull request

Describe the user-visible change, the reason for it and how to reproduce the result. List the platforms, formats and tests you ran and any outstanding checks. For an intentional compatibility change, include migration instructions and update the [compatibility fixture](SoftLotus/tests/fixtures/compatibility_breaks.json). Keep temporary renders and local build outputs out of the patch.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
