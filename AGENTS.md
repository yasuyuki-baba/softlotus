# Working on Soft Lotus Reverb

## Communication and project context

- Read the [product requirements](docs/requirements.md) and [roadmap](docs/roadmap.md) before making design or implementation decisions. The [repository instructions](.github/copilot-instructions.md) cover UI, compatibility and release checks.
- Use English for code and commit messages. Follow the language of the document when editing existing prose. Use ASCII hyphens for dash punctuation in English.
- Name new branches with a purpose prefix and a short lowercase, hyphenated topic, for example `feature/guitar-audition`, `fix/feedback-decay`, `docs/build-guide` or `chore/update-iplug2`. Validate locally and let normal pushes run CI.

## Product and architecture

- Keep the project directory named `SoftLotus/`, matching the plug-in's CMake target and entry filenames. Use lowercase names for directories grouped by purpose, such as `dsp/`, `resources/`, `scripts/` and `tests/`. Match the on-disk casing in includes, CMake and documentation.
- Keep the portable C++20 signal path in [SoftLotus/dsp](SoftLotus/dsp). The plug-in, benchmark and audition renderer should exercise the same DSP. Keep iPlug2 host integration in [SoftLotus/SoftLotus.cpp](SoftLotus/SoftLotus.cpp), editor bindings and layout in [SoftLotus/ui](SoftLotus/ui), and session serialization and migrations in [SoftLotus/state](SoftLotus/state). Preserve the SDK-free build and the external `IPLUG2_DIR` override when changing CMake.
- Keep host parameter order, ranges, defaults and factory preset slots stable. Start parameter changes in [SoftLotus/Parameters.h](SoftLotus/Parameters.h) and check editor bindings, automation, preset recall and state restore together. Keep the main controls accessible in one view.
- Keep allocation, blocking locks and I/O out of audio callbacks. Smooth parameter changes and preserve feedback bounds, finite output, denormal handling and host latency reporting.
- Keep external audio product names, model numbers and branded reference links out of documentation. Describe sounds and settings using Soft Lotus terminology.
- For changes to Soft Lotus, consult the [sound design notes](docs/sound-design.md). Identify which values come from the manual and which were tuned by ear or estimated. Check other presets when changing a shared stage.

## Validation

- For a DSP-only change, run the portable tests from the repository root:

  ```sh
  cmake -S . -B build/core -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_PLUGIN=OFF
  cmake --build build/core --config Release --target softlotus-tests
  ctest --test-dir build/core -C Release --output-on-failure
  ```

- For host, editor or preset changes, follow the native build and CTest commands in the [developer guide](docs/development.md). Build the affected formats and report which platforms and hosts were checked.
- Add or update a regression test for behavior changes. If an automated test cannot cover the change, describe the alternative check in the PR. Record intentional preset or state compatibility breaks and their migration in the [compatibility fixture](SoftLotus/tests/fixtures/compatibility_breaks.json).
- For audio comparisons, render the same input at the same tempo, sample rate, preset and mix before and after the change. Match listening levels and specify mono or stereo. Use the [audition procedure](docs/development.md#render-audio-examples) for listening checks and the `softlotus-benchmark-run` target for CPU, latency and tail behavior.

## Documentation and distribution

- Keep build and audition instructions in the developer guide, product decisions in the requirements and research sources beside the relevant findings. Keep machine-specific paths and temporary renders out of these documents.
- When changing CI or release behavior, update the corresponding [workflows](.github/workflows) and documentation together. Preserve licenses and notices for bundled assets.
