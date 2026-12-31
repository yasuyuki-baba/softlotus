# Soft Lotus Reverb plug-in instructions

Use these priorities when working on this repository.

## Required reading

Read `docs/requirements.md` and `docs/roadmap.md` before making implementation, design or specification decisions. Propose and implement changes consistent with those documents. Keep CI/CD documentation in sync with `.github/workflows/*.yml`.

## Project goals

- Build Soft Lotus Reverb for desktop DAWs. Support VST3 and CLAP on Linux, macOS and Windows, plus AU on macOS.
- Preserve the six factory programs and 43 host parameter bindings.
- Tune the reverb for shoegaze guitar, using the reference recording to guide the decay and modulation.

## User interface

- Use Basic (six main controls) and Advanced (detailed editing) tabs in the standalone, CLAP, VST3 and AU editors. Keep preset selection common to both tabs.
- Switching tabs preserves the settings. Both tabs control the same parameters.
- Expose the active parameters to the DAW. Follow `docs/requirements.md` for supported session and preset formats and parameter numbering.

## DSP design

The default route is `Input -> Pre-emphasis -> Compressor -> EQ -> Chain PreDelay -> Reverb -> Stereo Delay -> Symphonic -> De-emphasis -> Stereo Reflections -> Peak Limiter -> Output Mix`. Also test reverse and parallel routing and both modulation positions. Preserve the dry input for the final mix. Protect the feedback path against oscillation and clipping. Avoid redundant calculations during real-time processing.

## Quality criteria

- Verify stable behavior at 48 and 96 kHz. Parameter changes must avoid clicks and sudden level jumps.
- Address noise, denormals and internal clipping. Handle NaN and infinity, cap and soft-clip feedback, and limit the processed signal to -0.5 dBFS before Output Mix.
- Keep added latency at zero samples and report the audible tail separately.
- For one instance at a 256-sample buffer, target average/P99 CPU of 5%/8% at 48 kHz and 9%/14% at 96 kHz. Track the maximum and investigate missed deadlines separately.

## Test matrix

- Maintain minimum CI coverage on every change, including Linux, macOS and Windows builds and required document checks.
- Evaluate quality with the required manual matrix of two DAWs per OS, 48 and 96 kHz, and 128- and 256-sample buffers.
- Before release, run the extended matrix including 44.1 kHz, 64- and 512-sample buffers, and long-running stability tests.

## Automated tests

Add or update unit or integration tests for each feature, behavior change or bug fix. If automation is impractical, document the reason and alternative verification in the PR or change description. Keep CI targets such as `softlotus-test-run` passing.

## Compatibility

Preserve preset and state compatibility by default. For an intentional compatibility change, record `change_id`, `policy`, `reason`, `migration` and `effective_version` in `SoftLotus/tests/fixtures/compatibility_breaks.json`. Add or update a regression test to identify unintended breaks.

## Making changes

Follow existing naming, structure and style. Keep changes small and focused. When adding a parameter, implement its save/restore behavior and UI binding together.
