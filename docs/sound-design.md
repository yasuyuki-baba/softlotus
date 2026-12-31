# Soft Lotus sound design notes

<img align="right" alt="VST® Compatible" src="licenses/vst-compatible.png" width="96">

The VST® 3, CLAP and Audio Unit editions share the same signal path. The current Reverb uses the Hall tuning from the studies below. It retains the C early reflections, E feedback and G return EQ. References to Vocal and Mild Motion document earlier experiments. The six factory presets use a single reverb algorithm.

## Historical reference recordings

The comparison video and reference MP3 used in these studies are outside the repository. The [guitar demos](audio/README.md) use different recordings. To try the current presets, [render the included dry arpeggio](development.md#render-audio-examples).

For the historical comparisons, we used 0:07.85-0:16.75 of the source MP3 as the dry input and 4:05.08-4:35.20 as the full-chain reference. Earlier cuts at 0:07.98-0:16.00 and 4:06-4:35 both ended during the decay. Measurements below refer to the excerpts used at the time.

We decoded the MP3 to 24 kHz stereo and looked for edit points where the peak in each channel stayed below −100 dBFS in consecutive 10 ms windows for at least 80 ms. The gaps after the dry clip and around the full-chain reference met this criterion at 0:16.73–0:17.10, 4:04.47–4:05.09 and 4:35.17–4:36.11. The dry excerpt starts early enough to retain the quiet sound before the attack.

| Stage identified by the contributor | Start–end in the source MP3 (seconds) |
|---|---|
| Compressor | 67.09–79.90 |
| EQ | 80.12–93.00 |
| Delay + reverb | 93.13–115.44 |
| Reverb | 116.09–141.30 |
| Delay | 141.30–200.52 |
| Delay + reverb + Symphonic | 201.10–244.49 |

The 141.30-second boundary is an estimate at a quiet trough. We could not identify a silent edit point there.

## Symphonic programs and parallel routing

Velvet Haze and Crystal Rain build on the Warm Strings and Symphonic Hall programs on printed pages 82 and 91 of the reference manual. The parallel Reverb + Delay controls appear on page 18.

- Velvet Haze uses a -4 dB compressor threshold. The original threshold stops at -6 dB, so this program adds 2 dB of Threshold Trim to preserve existing automation. Symphonic precedes Hall and stereo echo is off.
- Crystal Rain puts Symphonic first. The reference uses 64% R/D, 59% MIX and +2 dB LVL. We interpret R6 as six steps toward the right on a centered 100-step balance control, giving the left return 88% gain.

The reference manual on printed page 18 describes R → D as delay after reverb. In this mode the delay takes the full mixed reverb output. We place modulation before or after the pair and apply the serial Hall stereo compensation only when Symphonic directly follows Hall. These are modeling choices.

The last three presets use original dream pop settings. Output Mix brings back the unprocessed attack alongside the wet signal.

- Prism Drift keeps the 95% octave return. Symphonic runs at 0.9 Hz and 72% depth for gentler movement. Output Mix is 45%.
- Velvet Haze uses a 4:1 ratio and 9 ms attack to ease compression on strong notes. Reverb Mix is 100% and Output Mix is 55%.
- Crystal Rain leaves 30 ms before the reverb starts. Reverb Share is 72% and delay feedback is 22% to keep repeats behind the next note. Parallel Mix is 100% and Output Mix is 45%.

The manual specifies the order, direction of the balances and displayed values. Linear blends, the balance law and reusing the Hall network at its default high decay in R+D are modeling choices. Both returns are wet only. Lowering Parallel Mix adds the signal entering the pair, including any upstream processing. Parallel and serial routing switch through a brief fade to the pair's unprocessed input. No latency compensation is needed.

## Live preset and A/B changes

The following timings are engineering choices for switching sounds during playback. They do not change the stored presets.

- After a full bypass, fade the input written into the stereo delay over 5 ms. Otherwise an abrupt start can reach the output at the first repeat, after the 30 ms bypass fade has ended. Starting a session with delay enabled preserves the initial attack.
- When switching between serial and parallel paths or reversing the order, fade the inputs to downstream stages through the common signal before the delay and reverb pair. This keeps each stage from recording a step that would return later. When changing modulation type or position, taper the modulation input for 5 ms on both sides of the handoff.
- When leaving Reverb First, keep pending echoes if the delay contains no reverb return. After a return enters the delay, including during a bypass fade, wait for a full buffer overwrite with no new return or feedback copy. Track the most recent wet write separately for each channel. Check both taps during a time change and account for the feedback filter even at zero feedback. A repeat from newer, independent input does not extend the wait. Until then, restart the delay recording at the handoff with a 5 ms fade to prevent feedback into the same tank. Keep the reverb tail running.
- When Symphonic moves ahead of a stage it previously followed, clear its short audio buffers and preserve the modulation phases. Fade the new source in over 5 ms even when changing only the order of Delay and Reverb.
- When the delay/reverb order and modulation position change together, both fades briefly expose the signal before the pair. Reduce that signal by up to 6 dB during the handoff, proportional to the active reverb mix and the modulation fade. This limits peaks when switching from Velvet Haze to Soft Lotus.
- When enabling an empty serial reverb at 100% Reverb Mix, fade from bypass over the reverb pre-delay plus 180 ms. This gives the reflections time to build. The fade into bypass still takes 30 ms.

To check these transitions, play a sustained chord and compare Velvet Haze to Endless Bloom and Crystal Rain to Soft Lotus in both directions. Listen through the first repeats. The processor tests also check waveform continuity and short-window energy at 48 and 96 kHz.

## Chorus programs (retired)

Mild Motion and Lush Strings use Chorus before reverb without stereo echo. The reference manual lists their settings on printed pages 87 and 89. The DLY field delays only the reverb send.

| Program | Chorus speed / PMD / AMD / mix / level | Reverb type / time / HF / DLY / mix / level |
|---|---|---|
| Lush Strings | 0.2 Hz / 100 / 0 / 75% / 0 dB | Hall / 3.2 s / 5 / 125 ms / 50% / +2 dB |
| Mild Motion | 0.7 Hz / 65 / 60 / 70% / +4 dB | Vocal / 2.0 s / 6 / 30 ms / 25% / 0 dB |

### Modeling and comparison

The retired presets used pitch/amplitude codes of 96/0 for Lush Strings and 62/37 for Mild Motion. Model assumptions include a 72-step sine cycle, the earlier Symphonic scale of 1.6 ms per 74 pitch units, and a unipolar AM range of twice the amplitude code divided by 127. The values 0/-32/+32 are treated as time offsets around an estimated 15 ms centre. A cubic delay reads one shared mid voice and two channel-specific voices. We attenuate the shared voice to 0.30 relative to each outer voice and normalize the sum for equal uncorrelated power. The reduced common voice is a Soft Lotus tuning choice.

Vocal blends a pair of taps 16.000 and 17.024 ms after Wet PreDelay into the early reflection inputs at 35%. The stereo assignment, blend, damping and width are estimates. Hall uses a separate pair as described below.

For a mono 220 Hz sine at 48 kHz with Mild Motion, the 95th minus 5th percentile of 50 ms stereo power over seconds 2-12 was 6.37 dB in the first plug-in model, 10.95 dB with equal-weight A, and 17.10 dB with equal-weight B (offsets 0/-80/+80). The tuned version measured 6.39 dB. With Lush Strings the same figures were 6.26, 11.69, 9.91 and 7.36 dB. On the same 20-second guitar excerpt the side/mid ratio moved from -2.06 to -2.45 dB for Lush Strings and from -2.14 to -3.41 dB for Mild Motion. These are comparisons of models, not measurements of hardware fidelity.

## Factory settings

Soft Lotus follows the Japanese settings table on printed page 55 and the program 40 display at 0:06 in the factory demo. Both show Reverb → Delay → Symphonic. The English table on printed page 89 reverses the first two stages. The numeric settings agree.

Changing only the routing reduced the output level difference between D4 and D♯4 from 27.8 to 8.8 dB in the plug-in. We measured stereo RMS over seconds 1-3 of equal-level sine tones at 48 kHz. The demo contains different performances, so it cannot establish the hardware level difference.

| Processing order | Manual setting |
|---|---|
| Compressor | THR −40 dB, RAT 1/2 (manual notation), ATK 1.1 ms, LVL +15 dB |
| EQ | Low +1 dB, mid 1 kHz / −5 dB, high 0 dB, LVL 0 dB. Distortion off. |
| Reverb → Delay | L 250 ms, R 380 ms, FB 72%, L/R centered, DMX 70%, RVT 3.4 s, RMX 100%, LVL 0 dB |
| Symphonic | SPEED 1.6 Hz, DEP 75%, MIX 55%, LVL +5 dB. |
| External control assignments | CTRL1 controls Volume. CTRL2 controls Symphonic MIX. |

The retired Pearly Chords and Staccato Vibe programs used the reference settings on printed pages 87 and 91. Both enable Infinite Ratio and retain the compressor’s attack and release behavior. Pearly Chords bypasses Symphonic. Staccato Vibe bypasses Hall Reverb.

## High-frequency emphasis

The input shelf uses R108 (2.2 kOhm), R109 and R110 (10 kOhm each) and C107 (6.8 nF) from the analog schematic. The return uses R156 (100 Ohm), R154 (4.7 kOhm), R158 (11 kOhm) and C142 (4.7 nF). We match each pole and zero at the host sample rate and normalize DC gain. The model excludes fixed amplifier gains, coupling capacitors and converter filters.

Pre-emphasis precedes the compressor and its linked detector. De-emphasis follows the entire routed chain, before peak limiting. This placement lets high frequencies drive compression and delay feedback. Shimmer shifts energy into a band with stronger attenuation. The shelves remain active with all five stages off and together give about -0.29 dB at 5 kHz relative to DC. The original input feeds Output Mix directly.

## Current implementation and listening comparison

After the hall and delay, two three-phase delay stages in series approximate Symphonic. The direct signal stays stereo. Only the modulated path starts from the channel average. Modulation continues on the remaining harmonics after the strings are muted. The 190 ms tap remains removed. Soft Lotus keeps Symphonic LVL at the manual setting of +5 dB. The Hall stereo width matrix uses unity weights for centered audio to remove a gain boost from the implementation. Match output loudness separately when comparing dry and processed audio. For a listening comparison, start with Soft Lotus and change only Symphonic MIX from 55% to 65% on the same dry input. The latter value is a listening experiment. The hardware voice count and the origin of the high component in the recording remain unverified.

## Differences from the earlier prototype

Before the serial routing change, the early prototype omitted input compression and the 1 kHz cut. It used left/right delays of 245/329 ms, 10.5 s decay, 0.27 Hz modulation and 11% Shimmer. The reference settings table lists no octave-up pitch-shift stage. It does not specify how DEP 75% maps to milliseconds, the internal voice count or the phase relationships. Delay cross-feed follows the interpretation in the reconstruction project.

DMX balances the direct and delayed sound. RMX balances the direct and reverberated sound. In Soft Lotus, RMX at 100% sends only the reverb return to the delay. DMX at 70% blends the repeats with that return before Symphonic. The old prototype also added 32% dry signal at the final stage. Relating the hardware decay and feedback scales to the prototype requires measurements of decay and return level.

## Next listening comparisons

Select **Soft Lotus** and turn off **Sync** in Stereo Delay. Mute the strings and listen for the left echo at 250 ms and the right echo at 380 ms. With Sync on, the echoes follow the host tempo (250 and 375 ms at 120 BPM). Hold the final chord to hear the 1.6 Hz motion.

Use the same clean guitar notes, short muted chords and arpeggios at the same input level for each take. Compare the dry attack and the signal sent to the reverb with compression and EQ on and off. Then keep delay and reverb fixed while switching Symphonic on and off and varying its speed. Match perceived output loudness. Paired dry and processed recordings from the hardware would allow measurements of early reflections by channel, decay curves and the modulation period of sustained notes.

## Measurements from the historical comparison video

Times are relative to the beginning of the external MP3. Stage labels follow the contributor's breakdown. The video also includes a plug-in recreation, so the observations describe the recorded audio.

| Excerpt | Measurement and interpretation |
|---|---|
| 1:08–1:20 compressor | Median crest factor in active 50 ms windows was 9.7 dB versus 9.1 dB in the dry excerpt. The input waveforms could not be time-aligned, so this difference cannot establish ratio or release. |
| 1:21–1:33 EQ | The 250 Hz–1 kHz band contained 74% of the active signal energy. The performance contributes to that spectrum, preventing a transfer-function estimate of the depth or Q of the 1 kHz cut. |
| 1:34–1:55 delay + reverb | A 249.8 ms repeat persists in the tail. Full-band RMS in successive one-second windows from 1:49 was about −25, −29, −40, −52 and −63 dBFS. This tracks the combined decay of repeats and reverb. |
| 1:56–2:20 reverb | Between the seconds starting at 2:17 and 2:19, 180–800 Hz fell by 23 dB and 1–3 kHz by 29 dB. The higher band recedes first. String decay contributes to the result, precluding a direct RT60 measurement. |
| 2:21–3:21 delay | Attack peaks at 2:45.47, 2:45.85, 2:46.10, 2:46.48 and 2:46.73 alternate at roughly 380 and 250 ms, consistent with the cross-feed implementation. The 2:21–2:50 excerpt is particularly useful for measuring spacing. |
| 3:22–4:04 delay + reverb + Symphonic | Median normalized autocorrelation at 249.8 ms was 0.25 versus 0.50 for delay + reverb. This indicates how distinct the repeats are. The performances differ and the channel difference is small, limiting inference of modulation depth or stereo phase. |

Waveform analysis used the channel average at 24 kHz. We band-limited autocorrelation to 1.2–6 kHz, measured two-second windows at one-second intervals, and normalized to lag zero in each window. Band-energy comparisons used 50 ms Hann windows with power within 30 dB of the excerpt maximum.

For the specified dry input (0:05–0:25), the stereo prototype render and the 0:25–0:49 reference had energy shares of 6.22% versus 17.07% at 1–2 kHz, 0.92% versus 1.97% at 2–3 kHz, and 0.04% versus 0.17% at 3–5 kHz. The strong highs heard on the synthesized arpeggio did not recur on the guitar input. That comparison gave no basis for lowering the global LPF further. An autocorrelation peak around 250 ms also appears in the latter part of the specified dry excerpt, so its fully dry status is unconfirmed.

## Tuning early reflections and decay with guitar

We filtered early reflections tapped from the left and right diffusion stages with a 1.15 kHz high-pass and a 1.9 kHz low-pass, then mixed them into the late reverb. A first-order 2.6 kHz low-pass in delay feedback darkened successive repeats. The recording guided these frequencies and the reflection level.

Processing the same 20-second input changed the 1–2 kHz energy share from 6.22% to 17.55% and the 2–3 kHz share from 0.92% to 1.86%. The 3–5 kHz share was 0.04% versus 0.17% in the reference. Comparing one-second windows immediately after the input ended and two seconds later, 180–800 Hz fell by 15.1 dB and 1–3 kHz by 21.8 dB. Differences in performance and active stages limit comparison with the isolated reference reverb to the decay trend. The tuning also affects other presets using the shared reverb and delay.

## Retuning against 4:06–4:35

Stereo RMS over the final three one-second reference windows (starting at 4:32, 4:33 and 4:34) was approximately −33, −44 and −55 dBFS. With the 8.02-second dry input, consecutive one-second windows from 8 seconds measured −16, −24 and −32 dBFS before the update and −18, −26 and −38 dBFS after it. The performances and input cutoff times differ, so these figures describe the decay trend.

To carry the guitar's definition into the tail, we sent midrange early reflections into the hall and reduced their direct mix. Light attenuation below about 650 Hz in delay feedback kept later repeats from accumulating bass. At this stage the early prototype used a 3.8 kHz LPF. The small channel difference in the recording gave insufficient evidence to estimate stereo width.

Using the same 50 ms band metric, the 1–2 kHz share was 19.1% in the 29-second reference. In the first eight seconds of the prototype performance, it changed from 22.0% to 20.2%. At 2–3 kHz it changed from 2.67% to 3.35% versus 2.73% in the reference, leaving a discrepancy in this band.

## Tuning the blocks against six isolated excerpts

We passed the 8.90-second dry recording through each stage combination at 48 kHz stereo. Active 50 ms windows had mean power at least 5% of the clip maximum. The band ratio is 1–3 kHz power relative to 180–800 Hz in dB, summed across channels using Hann-windowed FFTs. The decay interval is the time in seconds between the last window above −10 dB and the last above −35 dB relative to peak window power. Performance length and the way the last note ends influence this measure, which cannot establish RT60 or a stage transfer function.

| Active stages | Band ratio in dB (reference / before / after) | Decay interval in seconds (reference / before / after) |
|---|---|---|
| Compressor | −8.62 / −6.54 / −6.54 | 2.10 / 1.05 / 1.05 |
| EQ | −8.05 / −8.56 / −8.39 | 2.15 / 0.85 / 0.85 |
| Hall | −4.81 / −0.20 / −1.74 | 1.60 / 1.75 / 1.75 |
| Delay | −5.93 / −7.09 / −6.96 | 3.70 / 2.05 / 2.35 |
| Delay + hall | −6.85 / −2.72 / −3.96 | 2.15 / 2.35 / 2.55 |
| Delay + hall + Symphonic | −6.77 / −2.96 / −4.45 | 2.80 / 2.25 / 2.75 |
| Full chain (reference from 4:05.08) | −4.81 / −5.12 / −6.73 | 2.95 / 2.10 / 2.55 |

We retained the manual settings and tuned the estimated internal values. We narrowed the 1 kHz EQ cut to Q=1.25, raised the delay feedback low-pass from 2.6 to 3.8 kHz and halved the amount of bass subtracted. We reduced both the direct mix of midrange early reflections and their send to the late hall. Symphonic's base delay fell from 17 to 14 ms. These are recording-based approximations.

For the three-stage chain, both band ratio and decay moved closer to the reference. The full chain became darker than the reference, and the two-stage chain decayed more slowly. Raising compressor release from 120 to 180 ms changed the median crest factor in 50 ms windows only from 8.84 to 8.85 dB (reference 10.08 dB), so we retained 120 ms. The small channel difference in the reference prevented an estimate of hardware stereo width.

## Delay feedback and hall reflection retuning

An A/B comparison with the same 8.90-second guitar input led to two internal changes. Delay feedback retains more of the low notes and its low-pass frequency rises from 3.8 to 6.5 kHz. The Hall early-reflection filters move from 1.15/1.9 kHz to 1.4/2.2 kHz. The manual parameter values and the Hall width normalization remain in place.

The delay-only decay interval increased from 2.35 to 2.85 seconds against 3.70 seconds in the reference. The full-chain interval increased from 2.50 to 2.85 seconds against 2.95 seconds. The full-chain midrange ratio moved from -6.82 to -6.61 dB against -4.81 dB. The delay-and-hall combination without Symphonic now has a longer decay than the reference (3.05 versus 2.15 seconds). These are relative-window measurements on different performances.

## Equalizer

The reference manual (printed pages 13-14) illustrates shelves below 280 Hz and above 6.3 kHz with a variable mid peak. The drawing suggests broad mid-band coverage. We chose Q=1.0 for the mid peaking filter. With a -5 dB cut at 1 kHz, this gives about -1.6 dB at 500 Hz and 2 kHz.

The reference manual gives nominal frequencies. The model uses first-order reciprocal shelves at 280.6 and 6349.6 Hz.

A host can retarget the Mid EQ on every sample during a 30 ms ramp. Near 100 Hz at high sample rates, reusing rounded coefficients as each new starting point can accumulate enough error to push a pole outside the unit circle. Keep the ramp and its targets in double precision. Round only the coefficients applied to the audio. The response at fixed settings stays the same.

### Earlier bandwidth comparison

An earlier version used Q=2.0 instead of 1.25. This narrows the cut around the manual's 1 kHz and -5 dB setting. On the same guitar excerpt, the full-chain midrange ratio moved from -6.61 to -6.29 dB against -4.81 dB in the reference. The EQ-only ratio moved from -8.39 to -7.98 dB against -8.05 dB. The full-chain decay interval measured 2.85 seconds in both renders.

## Low-frequency delay feedback

The original low shelf in the cross-feedback path subtracted 11% of a one-pole 100 Hz low-pass signal from each return before saturation. This gave about 1 dB attenuation per pass at DC. The dry input and first taps are unchanged. This is a tuning choice. The reference manual does not specify this filter.

With that original shelf, the same 8.90-second stereo guitar input at 48 kHz and the Soft Lotus preset, energy in the 120-300 Hz band fell by 0.12 dB during playing, 0.48 dB from 0.25 to 1 second after the input stopped and 0.75 dB from 1 to 1.75 seconds after it stopped. In a delay-only test with a 20 ms windowed sine burst, the ninth echo retained 4.3% of the first echo's RMS level at 82 Hz and 6.2% at 220 Hz.

The current shelf subtracts 9% at a 125 Hz corner. The delay excerpt at 2:21-2:50 suggested slightly faster bass decay across the 630 ms cross-feed cycle. The performance and recording prevent an exact filter estimate. Audition B used 150 Hz and 9%, which reduced the ninth 220 Hz echo below 6% of the first. Lowering the corner to 125 Hz retained 6.03% at 220 Hz and 5.84% at 196 Hz in the 48 kHz burst test. At 82 Hz the ninth echo rose slightly to 4.35%.

On a 10-second guitar excerpt with Soft Lotus, the 120-300 Hz band changed by -0.02 dB during playing and -0.15 dB from 2 to 3 seconds after the input stopped, relative to the 100 Hz shelf. The first echo and all preset controls are unchanged.

## Hall bass decay

Each late comb uses a 300 Hz one-pole low shelf in its feedback loop. The low-frequency RT60 target is 70% of the Decay setting. This is an internal tuning choice, independent of the HF parameter. The early reflection path is unchanged.

With the delay shelf already enabled, the 80%, 70% and 60% targets reduced 220-250 Hz energy by 1.40, 2.35 and 3.52 dB respectively in the 0.25-1 s window after the 8.90 s guitar clip. We chose 70% to moderate the change in the adjacent 300-800 Hz band (-1.27 dB). The 800-3000 Hz band changed by -0.19 dB.

For a Hall-only impulse at 48 kHz, a -5 to -35 dB fit to the integrated decay in one-third-octave bands gave an estimated RT60 of 2.93 s at 235 Hz (previously 3.66 s) and 3.19 s at 2 kHz (previously 3.22 s). The crossover is gradual, so the measured ratio near 235 Hz differs from the low-frequency target.

## Hall comb spacing

We searched integer tap lengths within 25 samples of the original reference values at 44.1 kHz. The eight left taps still total 11024 samples and each right tap adds 23 samples before rate conversion. The existing feedback calibration, diffusers and processing loop are unchanged. These lengths are a design choice for Soft Lotus.

We screened candidates for closely spaced resonances, note-to-note variation and decay at 235 Hz and 1 kHz. Some candidates reduced the A major pad tail below the existing benchmark threshold. We rejected them and kept the threshold. Both comparison renders used the delay shelf and 70% Hall bass decay.

For MIDI notes 28-72, each 500 ms stereo unison sine burst had 0.1 peak amplitude and 20 ms cosine fades. We compared stereo RMS 50-750 ms after note-off against input RMS. With the full Soft Lotus chain at 48 kHz, the C#4 to D4 gap fell from 11.33 to 3.70 dB and the largest adjacent gap fell from 11.33 to 8.74 dB (now G1 to G#1). The standard deviation across the 45 levels fell from 4.08 to 3.50 dB. The mean also fell by 0.99 dB.

The strongest narrow Hall peak in the 80-350 Hz range moved from 276.4 Hz (+5.93 dB) to 342.7 Hz (+5.85 dB). This remains a potential coloration. A separate Hall-only check at five-cent intervals across the same pitch range used the measured small-signal impulse responses resampled to 1.6 kHz. The 90th to 10th percentile spread of burst tail levels fell from 8.25 to 7.48 dB.

## Symphonic level motion

The reference manual supplies SPEED, DEP, MIX and LVL. A later technical guide describes Symphonic as layered three-phase modulation (p. 58). Its insertion diagram sums the effect input and preserves the stereo direct path (p. 65). The exact reference signal path remains unknown. Listening tests guided the serial design below.

The G modulation core uses three independent pairs of serial taps. Both stages start at 120, 0 and 240 degrees. G scales both sets of base delays by 0.85. The resulting first taps are 3.825, 5.44 and 7.055 ms. Each feeds its own second tap at 3.723, 6.103 or 8.483 ms respectively. The original version mixed each outer voice and the shared center voice at equal weight.

Prototype G used larger excursions than the current model. At SPEED 1.6 Hz and DEP 75 the G sweeps were +/-1.6 ms at 1.6 Hz and +/-2.68 ms at 0.8 Hz. The half-speed ratio and shorter tap times come from listening comparisons and modulation analysis of the reference recording. Routing, phase angles and physical units are modeling choices.

The 220 Hz sustained tone test reports the range of 50 ms stereo power measurements after the initial second. G measured about 1.91 dB with the earlier Mix curve. The linear Mix in Y measured 8.76 dB with the octave layer and 8.86 dB after its removal. This is a provisional listening metric. The test checks signal continuity and modulation without imposing a tonal target.

Symphonic Mix now uses a linear coefficient. MIX 55% gives 45% direct and 55% wet before voice weighting and power correction. The earlier curve gave about 22% wet. The wet weights preserve the audition calibration through MIX 55% and approach unit combined power per channel at full mix.

When modulated copies reinforce or cancel, the power of their sum differs from the sum of their separate powers. A linked 12 ms estimate of both powers corrects 80% of the gain difference within a bounded range. The reference follows the incoming performance and the delayed taps, with no fixed loudness target or lookahead. This approximation also responds to persistent correlations. Hall and delay feedback remain independent of this stage.

## Symphonic octave comparison

The original Y audition included a pitch shifter with two overlapping double-speed reads of the modulated voices. The follow-up A/B comparison kept Y's Hall, delay and linear Symphonic Mix settings. A retained the octave and B removed it. Soft Lotus now uses B across all presets.

With the same 48 kHz guitar recording, A measured -20.7 LUFS and B measured -20.8 LUFS. In the first two seconds after muting, the 472 Hz band (+/-12 Hz) was about 0.2 dB above the 236 Hz band (+/-6 Hz) in both versions. The guitar part contains multiple notes, so this comparison cannot isolate a single harmonic. With a pure 236 Hz sine input the corresponding levels were -23.1 dB in A and -61.6 dB in B. The listening decision favors the upper harmonics already present in the guitar and its tail.

## Hall diffusion and upper-band motion

The selected D prototype adds four short unity-magnitude all-passes to the early reflections and five to the diffuse return. The early field retains 15% of its side signal and the late field retains 50% before the existing width matrix. A 16 ms delay on the late field leaves the direct path and the onset of the early reflections in place. The 48 kHz tap lengths and the two filter poles scale with sample rate.

The Hall damping coefficient is scaled by 0.67. Two modulated taps (18 and 29 ms, +/-1.6 ms at 0.39 and 0.57 Hz) add slow motion to a band of the late return outside the feedback loop. These are listening choices, independent of Symphonic. The manual does not specify these internals.

At 48 kHz, normalized echo density over seven 20 ms windows from 10 to 150 ms rose from 0.62 to 0.93. In the 235 Hz burst test, the level change between the two windows shifted from -19.8 to -17.0 dB. The narrower field and late offset alone gave -18.9 dB, adding diffusion gave -17.8 dB, and adding upper-band motion and the damping change gave -17.0 dB. A separate one-third-octave impulse analysis (linear fit from -5 to -35 dB) estimated RT60 at 235 Hz as 3.04 s before and 2.96 s after. The automated test uses a simpler single biquad and two threshold crossings, so its absolute estimate differs.

## Combined audition Y

The original Y render combines Hall F, Symphonic Mix E and delay D. The reference manual supplies the preset controls. The internal filter coefficients and time correction are estimates.

- Hall computes each feedback gain from the rounded sample length of its own comb, including the stereo offset. A 1.04 multiplier on the decay target compensates for damping. The bass target remains 70% of that time. An 8 kHz low-pass filters only the stereo Hall return after width adjustment.
- Symphonic uses the linear Mix described above. The global Output Mix and Reverb Mix controls keep their existing behavior.
- The delay cross-feed weights the current and previous samples by 3890/4095 and 205/4095. This replaces the 6.5 kHz feedback filter and leaves the initial echo intact. The two taps are one sample apart at every rate, so the response in Hz varies with sample rate.

On the same 48 kHz stereo guitar, the Soft Lotus render measured -20.7 LUFS before listening normalization, compared with -18.6 LUFS previously. At -21 LUFS for both X and Y, switching only the delay from X to Y raised the 4-8 kHz level by 3.5 dB over 8.9-12 s. In the isolated Hall burst check, the change between windows measured -14.73 dB at 235 Hz and -15.46 dB at 1 kHz. The narrow 235 Hz tone sustains longer than in the earlier diffusion study.

## Hall density audition C

The selected C version adds a parallel cascade of nine all-pass filters per channel between the early reflections and diffuse tail. The right delays have progressively larger offsets, from 4 to 36 samples at 48 kHz. This path feeds the existing stereo width matrix outside the comb feedback loops. The decay targets stay at the Y settings. The all-pass filters have a direct term, so a small signal now appears at the echo tap before the existing 17.9 ms reflection. The delay times and host latency are unchanged.

These are listening choices. On the 48 kHz reference guitar with Soft Lotus, the stereo side-to-mid energy ratio rose from -6.1 to -4.1 dB. Loudness rose from -20.8 to -18.9 LUFS before matching the audition clips to -21 LUFS. Over seconds 9-12, the standard deviation of the 50 ms levels after subtracting a centered 650 ms moving average dropped from 1.06 to 0.68 dB. The isolated Hall burst levels changed by -18.4 dB at 235 Hz and -16.9 dB at 1 kHz between the two test windows. The separate low-band impulse decay estimate remained around 2.76 seconds.

## Staccato Vibe peak handling

Staccato Vibe bypasses Hall and runs Symphonic at full Mix. The delay output gain and overlapping Symphonic voices can drive the linked output limiter even when the final samples stay below full scale. With the reference guitar scaled to -1 dBFS peak, the earlier build reached +0.92 dBFS immediately before limiting and -1.34 dBFS at the output. This establishes limiter activity but does not establish the cause of distortion in a host.

The Symphonic input already predicts the delayed voices' peaks. From 55% to 100% Mix, the per-voice target now falls from 0.67 to 0.33 and the hold increases from zero to 20 ms to cover both stages. These values are engineering choices. The direct path, compressor timing and preset settings stay unchanged. The same 48 kHz guitar now peaks at -3.47 dBFS and measures -13.2 LUFS, down from -10.5 LUFS. At -18 dBFS input peak both builds rendered identical PCM.

## Factory preset comparison with the first reference video

The first stereo reference video and our 48 kHz guitar render use different performances. The ratios below are observations for these excerpts, not measurements of the hardware transfer function. We compared RMS side to mid in dB, starting the plug-in excerpt at 0.5 s and matching each video excerpt's duration.

| Program | Video interval (s) | Video | Previous | Revised |
| --- | --- | ---: | ---: | ---: |
| Soft Lotus | 0.35-19.30 | -1.7 | -4.6 | -1.5 |
| Lush Strings | 31.50-38.40 | -3.6 | -2.2 | -3.2 |
| Mild Motion | 70.00-77.60 | -7.6 | -3.5 | -7.6 |
| Pearly Chords | 107.90-112.70 | -9.4 | -11.9 | -11.9 |

Chorus sends 7% plus 42% of the normalized AM code to the opposite channel. This reduces the side signal without changing the sum. Symphonic after serial Hall adds a high-passed (1050 Hz) pair of cascaded all-passes (4.7 and 7.9 ms) in opposite polarity to the direct stereo path. Its gain depends on Hall mix and modulation mix. Neither the Hall feedback loop nor the factory values change. These are tuning choices.

Chords-Clouds and Staccato Vibe do not appear in the first video. In prototype B, above 1.6 Hz both Symphonic delay excursions scaled by 1.6 divided by Speed to limit pitch motion while retaining the programmed LFO frequencies. This follows audition B. For a 440 Hz test tone, the central 90% of power in 380-500 Hz spanned -48 to +42 cents for Chords-Clouds and -42 to +35 cents for Staccato Vibe. These are spectral spreads, not instantaneous pitch or hardware measurements.

## Symphonic E and the second reference video

In the second reference video, spectral patterns repeated at about 2.36 Hz for Chords-Clouds (221-255 s) and 2.95 Hz for Staccato Vibe (369-397 s). Both halves of each excerpt gave similar rates. The manual specifies 2.4 and 3.0 Hz respectively, with 100% modulation mix. Both recordings of the startup sound showed motion around 1.6 Hz. Neither the recordings nor the related control routine establish an exact hardware LFO topology.

In audition E both serial stages shared one three-phase oscillator at SPEED. At DEP 75 and 1.6 Hz the excursions are about +/-0.417 and +/-0.698 ms. This keeps audition D for the two fast programs and reduces pitch motion below 2.4 Hz. The time scale and breakpoint are estimates. Chorus retains its own scale.

Synchronous motion can cause both wet voices to cancel the direct signal simultaneously. For modulation mix m in [0, 1], the upper bound on the reference-to-mixed power ratio rises from 1.58 to 6.25 following 4m(1-m). The 80% correction therefore peaks at 2.2 times amplitude. The endpoints keep the previous bound. With a sustained 220 Hz sine the isolated Symphonic level range fell from 15.01 to 9.87 dB. For the Soft Lotus half-second burst test, energy at 3-4 seconds fell from 1.303% to 1.178% of energy at 1-2 seconds. The feedback path is unchanged.

## Symphonic center voice balance (phase audition G)

Both stages start at matching phases. The reference recordings do not establish the relative voice levels.

Phase audition G kept the shared oscillator and reduced the center voice when the direct path is audible. For modulation mix m from 0 to 1, the center-to-outer amplitude ratio is 1 - 1.6m(1 - m). This gives 0.604 at 55% and unity at 100%. The two squared weights still sum to 0.795 per channel before the existing mix and gain stages. Both weights are calculated when settings change.

With the same 220 Hz sustained tone and 50 ms windows, the isolated Symphonic level range fell from 9.87 dB to 6.45 dB. On the 48 kHz guitar comparison, Soft Lotus, Sweet Swirl and Symphonic Hall changed. All other factory renders matched the previous version sample for sample.

## Hall early reflections (audition C) and Vocal diffusion

Divide each numerator by 4096 to get the early all-pass gain used in this comparison.

| Mode | Tap times after Wet PreDelay (ms) | Gain numerators |
| --- | --- | --- |
| Hall | 10.976, 12.480 | 2838, 2961, 2854, 2854 |
| Vocal | 16.000, 17.024 | 2740, 2048, 2875, 2858 |

The second Vocal stage uses a gain of 0.5. The signal flow and stereo assignment are modeling choices.

Hall routes the pair at 35% into two feed-forward paths with weights of 0.30 and 0.12. The comb input and feedback stay unchanged. Vocal now uses the same routing. Switching modes ramps the gains with the existing mode crossfade.

The untrimmed C render reached 2.0026 times the dry energy in the 76 BPM audition test. A factor of 0.995 (-0.044 dB) on the Hall return keeps the output within the existing level budget. Both modes share this trim.

## Shared Hall and Vocal model before the late reverb study

Both modes use the Hall C signal path, including damping, width, early/late balance and feedback. Only the two reflection times, four diffusion gains and four early all-pass lengths vary. The fixed taps crossfade over 30 ms using shared delay history.

At 48 kHz this experiment used all-pass lengths of 29/61/109/163 samples for Hall and 36/11/166/159 for Vocal.

For Mild Motion, the factory video at 70.0-77.6 s measured -7.59 dB side/mid. On the same 48 kHz stereo guitar input at 112 BPM, seconds 0.5-8.1 measured as follows before listening-level matching.

| Model | Vocal only RMS (dBFS) | Full preset RMS (dBFS) | Full preset side/mid (dB) |
| --- | ---: | ---: | ---: |
| Previous Vocal | -24.24 | -23.52 | -7.56 |
| Shared path with Hall lengths | -21.40 | -23.40 | -7.33 |
| Shared path with estimated Vocal lengths | -21.31 | -23.41 | -7.34 |

The full preset changes much less than the isolated return at the factory 25% mix. The video uses a different performance and cannot establish which delay lengths are correct. The other eight factory presets rendered identical 16-bit PCM against the trimmed Hall C build.

## HIGH and TIME in the late reverb (first study)

The reference manual describes HF 1-10 as the relative high-frequency reverb time. Higher values bring it closer to the overall time.

- For TIME between 0.3 and 5 seconds, estimate the loop period as -TIME times log(gain) / log(1000). At 3.4 seconds the four estimates are 90.1, 83.1, 70.7 and 55.4 ms for Hall and 79.8, 73.6, 67.9 and 53.2 ms for Vocal.
- The study modeled HIGH settings 1 through 10 with a bilinear one-pole low-pass filter. The approximate cutoffs were 4, 5, 6, 7, 8, 8.5, 9, 9.5, 10 and 11 kHz.

Audition B applies the cutoffs directly. C compensates the bilinear filter for shorter loops. D keeps the existing one-pole structure and matches C's magnitude at 6 kHz. Both use a representative 31.5 ms / 75 ms ratio, retaining the existing per-comb TIME calculation and low-frequency damping. With the 76 BPM audition, wet program to dry energy ratios were 1.983 (A), 2.475 (B), 2.185 (C) and 1.953 (D). Only A and D met the existing 2.0 ceiling.

For an isolated stereo Hall impulse at TIME 3.4 s and HIGH 5, filter around 6 kHz (0.94-1.06 times center, fourth-order Butterworth bandpass prototype). Integrate energy backwards, normalize at 320 ms and multiply the -5 to -25 dB interval by three to estimate RT60. This measures the plug-in tail, not a hardware recording.

| Rate | A (previous) | B | C | D |
| --- | ---: | ---: | ---: | ---: |
| 44.1 kHz | 0.831 s | 0.747 s | 1.529 s | 1.549 s |
| 48 kHz | 0.943 s | 0.772 s | 1.556 s | 1.508 s |
| 96 kHz | 2.070 s | 0.727 s | 1.586 s | 1.608 s |

## Four-loop late reverb (audition E, selected)

The shared early reflection paths stay in place. Each mode now uses a four-line feedback delay network with a short all-pass in each loop and normalized Hadamard feedback. This replaces the stereo comb banks, their bass correction and their output all-passes. The mode-specific feedback periods supersede the shared tail and the HIGH D filter described above.

- Use the four feedback gains at 3.4 seconds to estimate each period. Hold these lengths fixed as TIME changes. Subtract the inner all-pass length from the main delay. The inner lengths in 31,250 Hz units are 45/45/73/26 for Hall and 49/72/66/10 for Vocal.
- Use the high half of the TIME and HIGH scale product, then transform the HIGH pole to the host rate and preserve DC gain. Interpolate between adjacent control settings. Beyond the 0.3-5 s span, raise the loop's 5 s DC gain to the power 5 / TIME, up to the 40 s maximum listed for RVT on printed pages 16 and 18 of the reference manual. The extrapolation is a modeling choice. At 48 kHz with HIGH 10 and a 40 s setting, fitting a line to 100 ms stereo power levels from 2 to 20 seconds after an isolated impulse gave estimated 235 Hz octave-band decay times of 38.0 s for Hall and 38.1 s for Vocal. The corresponding 1 kHz estimates were 31.7 and 31.4 s.
- Smooth feedback coefficients over 30 ms. Run both modes on the same sends and crossfade their outputs over 30 ms so a switch retains the original excitation without sweeping delay lengths. The network topology, internal spacing interpretation, channel signs and 13.68 return scale are experimental choices.
- With a 48 kHz Hall impulse, TIME 3.4 s and HIGH 10, E measured 3.39/3.27/2.02 s at 235 Hz/1 kHz/6 kHz using the late-window estimator above. HIGH D with the old combs measured 2.85/3.37/2.61 s. The separate two-second regression test integrates from the beginning of the impulse and measured 2.96 s at 235 Hz. Burst levels between the test windows changed by -17.60 dB at 235 Hz and -19.36 dB at 1 kHz.
- With the same 48 kHz stereo guitar at 112 BPM, all nine programs in that test bank matched the offline E prototype sample for sample in 16-bit PCM. The 76 BPM Soft Lotus energy ratio was 1.782. The stereo reference video has a different performance, so matching these tests does not establish hardware fidelity.

## Symphonic fractional delays

Both serial stages use four-point Catmull-Rom interpolation, using the same arithmetic in scalar and SIMD paths. This is a listening and engineering choice. The modulation rates, depth mapping, voice weights, timing and output protection are unchanged.

For a repeatable probe, start with Soft Lotus, bypass compression, EQ, delay and reverb, and set Symphonic Mix to 100% and its level to 0 dB. Feed both channels the same four-second 8 kHz sine at 0.05 peak. Compare the stereo mean square over the final three seconds with the input. The numbers below include the voice summing and level correction.

| Interpolation | 44.1 kHz | 48 kHz | 96 kHz |
|---|---:|---:|---:|
| A. Linear | -1.95 dB | -1.66 dB | -0.46 dB |
| B. Catmull-Rom | -0.39 dB | -0.30 dB | -0.08 dB |
| C. Cubic Lagrange | -0.46 dB | -0.35 dB | -0.08 dB |
| D. Six-point Lagrange | -0.16 dB | -0.12 dB | -0.06 dB |

With the complete Soft Lotus preset at 48 kHz, B raised 8-12 kHz energy by 0.32 dB on clean guitar, 0.30 dB on driven guitar and 0.32 dB on a synthesized pad. D added only another 0.05-0.07 dB over B on these clips and required two more reads per tap. The recordings used identical input per comparison, seven seconds of playing and three seconds of decay. These spectral differences do not establish a listening preference.

## Hall onset density

With Symphonic interpolation held at Catmull-Rom, the full Hall impulse was already diffuse after the first reflections. The 150-350 ms normalized echo density at 48 kHz was 1.00. Averaging from 10 to 150 ms hid a sparser 10-30 ms onset. We now check the first window separately, counting absolute samples above each channel's RMS and dividing the fraction by 0.31731.

The four listening versions used the same Soft Lotus settings. A retained the previous response. B reduced the undiffused early reflection gain from 0.48 to 0.16 and raised the four-stage scatter gain from 0.86 to 1.02. C shifted more energy to the parallel diffusion path, dropping onset energy by 2.61 dB. D changed only the late all-pass lengths and left the onset unchanged. B uses empirically tuned gains. The reflection times, feedback network, late modulation and Vocal settings are unchanged.

| Rate | A onset density | B onset density | B onset energy relative to A |
|---|---:|---:|---:|
| 44.1 kHz | 0.707 | 0.875 | -0.01 dB |
| 48 kHz | 0.727 | 0.918 | +0.03 dB |
| 96 kHz | 0.733 | 0.904 | +0.07 dB |

For a four-second stereo impulse response with only Hall active at 48 kHz, fitting the reverse-integrated energy from -5 to -35 dB gave a broadband decay estimate of 3.02 s for both A and B. Stereo side-to-mid energy changed from -5.52 to -5.54 dB. On the same seven-second clean guitar excerpt with three seconds of decay, the change in overall RMS stayed below 0.02 dB across all nine presets. Mild Motion and Staccato Vibe were sample-identical.

### Selected Hall balance (C)

The listening comparison favored C for its softer first reflections and wider stereo field. Hall uses gains of 0.19 for the direct reflection, 0.72 for the four-stage scatter path and 0.82 for the body entering the parallel diffuser. During this audition, the gains crossfaded to the earlier Vocal values. The reflection times and feedback sends are unchanged.

At 48 kHz, C measured 0.914 onset density and 3.01 s broadband decay. From 50 to 200 ms, the side-to-mid energy ratio rose from 0.342 in B to 0.442 in C. Across 44.1, 48 and 96 kHz the ratio stayed between 0.43 and 0.45. On the clean guitar comparison, switching from B to C changed the Soft Lotus stereo RMS by +0.11 dB and the mono fold-down by -0.01 dB. Across all nine presets the absolute mono RMS change stayed below 0.10 dB on this excerpt.

## Frequency-dependent Hall decay

This comparison keeps the selected Hall C reflection balance and the two Catmull-Rom stages in Symphonic. Each Hall feedback line subtracts a fraction of its own 300 Hz low-pass output before recirculation. For decay times above 3.4 seconds, the fraction scales by 3.4 / TIME. The treble adjustment multiplies the prewarped cutoff by a factor that rises linearly from unity at HIGH 1 to the listed maximum at HIGH 10. Recompute the loop weights for the new pole. These are experimental tuning choices. During this audition Vocal retained its original filter. The first reflections stayed unchanged.

| Audition | Bass subtraction | Maximum cutoff factor | 235 Hz | 1 kHz | 6 kHz |
|---|---:|---:|---:|---:|---:|
| A. Previous Hall C | 0% | 1.00 | 3.20 s | 3.23 s | 2.20 s |
| B. Balanced trial | 4.5% | 1.35 | 2.74 s | 3.17 s | 2.49 s |
| C. Shorter bass | 8% | 1.65 | 2.47 s | 3.12 s | 2.66 s |
| D. Longer treble | 2.5% | 1.75 | 2.93 s | 3.22 s | 2.73 s |
| E. Selected | 4.5% | 1.75 | 2.74 s | 3.19 s | 2.72 s |

E combines the bass reduction from B with the treble setting from D. Relative to D, the 235 Hz decay shortens by 0.19 seconds while the 6 kHz decay changes by only 0.01 seconds.

Estimates use a 48 kHz stereo impulse, Hall alone, TIME 3.4 seconds and HIGH 10. Fit a line to log power in 100 ms windows from 0.3 to 1.6 seconds through fourth-order Butterworth octave-band filters. The regression tests separately check the narrow 235 Hz integrated decay and the level change between 0.2-0.7 and 1.0-1.5 seconds after a windowed burst starts. Their values differ from the octave-band estimates.

On the full Soft Lotus clean guitar clip, 0.4 to 1.8 seconds after the playing stopped, E changed the 80-300 Hz band by -0.71 dB and the 4-8 kHz band by +1.23 dB relative to A, before loudness matching. The delay and source spectrum also affect this comparison. On the same clean guitar, the largest absolute stereo RMS change across the nine presets was approximately 0.10 dB.

## Hall return tone (G)

The selected G audition keeps the E feedback settings and the C reflection balance. Two fixed bell filters follow the 8 kHz Hall low-pass on the wet return. The first adds 1.3 dB at 760 Hz (Q 0.95) for a rounded vowel-like tone. The second cuts 2.8 dB at 2.3 kHz (Q 1.1) to soften upper-mid emphasis. Both settings were chosen by listening. The filters run outside the feedback network and follow the existing Hall-to-Vocal crossfade. Vocal bypassed these bells during the G audition. The dry path and host controls are unchanged.

With the same clean guitar and Soft Lotus settings at 48 kHz, G changed the 600-950 Hz, 1.8-3.2 kHz and 6-8 kHz bands by +0.97, -2.28 and -0.27 dB relative to E before loudness matching. The isolated Hall 6 kHz octave-band decay estimate changed from 2.72 to 2.71 seconds. The five stereo renders matched the G audition sample for sample before encoding.

## Shared Hall and Vocal processing

Both modes now use the selected C reflection mix, E frequency-dependent decay and G return tone. The common settings are listening choices. The two mode profiles retain the distinct reflection offsets, diffusion lengths and gains, loop spacings and TIME table offsets described above. Each network keeps its own delay and filter history. The HIGH and bass ramps advance once per sample for both networks, including during bypass. The shared return EQ follows the mode crossfade.

At 48 kHz, TIME 3.4 s and HIGH 10, the same octave-band impulse measurement gave these decay estimates.

| Mode | 235 Hz | 1 kHz | 6 kHz |
|---|---:|---:|---:|
| Vocal before | 3.27 s | 3.15 s | 2.15 s |
| Vocal shared | 2.77 s | 3.09 s | 2.70 s |
| Hall before and after | 2.74 s | 3.19 s | 2.71 s |

Hall impulse responses matched sample for sample at 44.1, 48 and 96 kHz. On the 48 kHz clean guitar excerpt, only Mild Motion changed among the nine factory presets. Its stereo RMS rose by 0.02 dB. Existing sessions using Vocal also receive the new balance. Parameter IDs and stored settings are unchanged.

## Four-loop diffusion (audition I)

Each feedback path keeps its estimated main delay, inner diffuser and TIME/HIGH coefficients. Three additional short all-pass stages per path scatter the return before damping and feedback. Their lengths and modulation are listening choices. The extra stages add group delay to each pass. No resynthesis or pitch shifting is involved.

At 48 kHz the four sets of lengths in samples are (23, 53, 107), (31, 67, 89), (8, 73, 113) and (29, 59, 97). A normalized two-port rotation keeps the sum of output and stored energy equal to the incoming and delayed energy as the coefficients move. Resetting the oscillators when the tail clears makes the next attack repeatable.

The prototype used 17 samples for the first added stage in loop three. Reducing it to 8 brought the Soft Lotus C#4 versus D4 tail energy difference from 7.17 to 5.26 dB at 48 kHz. In the isolated 1 kHz burst test, the later window measured 15.37 dB below the first, compared with 11.62 dB for the prototype and 20.72 dB before the added diffusion. This single-frequency comparison includes interference and modulation. It does not measure broadband reverb time.

## Continuous reverb decay (current)

The four feedback paths have nominal periods of 90.075, 83.055, 70.693 and 55.396 ms. These retain the earlier tuning at 3.4 s, rounded to microseconds. Each period includes its inner diffuser. The two reflection offsets and the four diffuser spacings are also timing targets from the previous design. For an all-pass with an initial impulse response of -g, the direct energy fraction is g squared. Taking the square root of 48%, 52.25%, 48.55% and 48.55% sets the four gains.

For a loop period P and decay time T in seconds, the signal makes T/P passes before it should reach 0.001 of its starting amplitude. The ideal gain per pass is therefore `exp(-ln(1000) * P / T)`. In listening presets with longer tails the ideal law raised the measured tail level by up to 0.48 dB. Multiply the exponent by `1 + 0.022 * d² / (0.25 + d²)`, where d is T minus 3.4 seconds. This empirical correction preserves the reference decay and approaches 2.2% extra attenuation in the exponent away from that setting.

High Decay sets the base cutoff to 4-8 kHz in 1 kHz steps, then 8.5, 9, 9.5, 10 and 11 kHz. Prewarp the cutoff at the host sample rate, interpolate adjacent poles and apply the existing brightness adjustment. With the resulting pole p, each numerator tap gets half the loop gain times (1 - p) for unity filter gain at DC. Ramp the loop attenuation and pole independently over 30 ms. During either ramp, compute the numerator from the current pole and attenuation on each sample. This keeps the filter normalized when both controls move at different rates. Reuse the final gains once the ramps settle.

A sustained tone can excite a narrow resonance in the tank. The host tail estimate reserves 24 dB for this effect, based on a maximum of 20.5 dB of extra headroom needed across 453 tone tests at 44.1, 48 and 96 kHz. For example, feed the isolated reverb a 1346 Hz sine at 0.4 peak for two seconds at 48 kHz with Decay at 8 s and High Decay at 10. Extending the reported tail from 12.35 to 15.62 seconds reduces the peak left after the cutoff from about -78 to -106 dBFS. This changes only how long the host is asked to keep processing.

We compared the continuous decay model with the earlier lookup tables using the same stereo guitar take at 48 kHz and 120 BPM for every factory preset. Across six 35-second renders, the largest RMS difference was 0.015 dB or less, and the largest difference over seconds 23-35 was under 0.08 dB. For an impulse check, bypass compression, EQ, delay and Symphonic in Soft Lotus. Test (Decay, High Decay) pairs (0.3, 1), (1, 5), (2.6, 5), (3.4, 10), (5, 10), (8.4, 8) and (40, 10) at 44.1, 48 and 96 kHz. Integrate stereo energy backwards in octave bands centered at 235 Hz, 1 kHz and 6 kHz. Fit a line from -5 to -25 dB and extrapolate to 60 dB. The largest relative change was 0.85% or less across the 63 comparisons. These are measurements of the plug-in, not listening test results.

## Symphonic dual-rate audition D (earlier tuning)

Each of the two serial stages uses a 4.064 ms base delay for all three voices. The first oscillator runs at Speed and the second at one tenth of Speed. Their three phases start together at 120, 0 and 240 degrees. Both depth calculations still use the front-panel Speed. At the Soft Lotus defaults the two rates are 1.6 and 0.16 Hz. At zero depth all paths coincide at 8.128 ms.

The fixed 10-to-1 rate ratio, common delay and serial routing were listening choices.

## Symphonic sweep depth (current)

Both stages scale linearly from zero. At 75% Depth, the fast stage sweeps +/-0.41667 ms and the slow stage sweeps +/-0.6982 ms around their base delays. These are tuning targets from the previous Soft Lotus sound. The slow stage stops increasing at 0.715 ms, near 77% Depth. The fast stage continues to increase up to 100%.

Above 2.4 Hz, multiply both excursions by 2.4 / Speed before converting milliseconds to samples. For a sine sweep of amplitude A and frequency f, the maximum delay slope is 2*pi*f*A. Shortening the excursions keeps that slope bounded as Speed rises. Both stages use the same scaling factor to preserve their balance.

## Symphonic voice balance D (current)

Keep the two 4.064 ms stages. Run the second at 5/51 of Speed for all settings. At 1.6 Hz the second rate is about 0.157 Hz and the pair repeats after 51 fast cycles (31.875 seconds).

Audition D uses a compromise center-to-outer ratio of 1 - 0.8m(1 - m) for mix m. This gives 0.802 at 55% and unity at full wet, preserving the previous sum of squared weights. No extra pitches are generated by Symphonic.

## Shimmer

Soft Lotus has Shimmer off. Lotus Choir gives the upper voices more space with 68% Shimmer, 42 ms of reverb pre-delay and an 8.4-second decay. High Decay at 8 shortens the brightest part of the tail. Delay Mix at 44% and Feedback at 52% soften the repeats. Symphonic runs at 0.7 Hz with 55% depth and 62% mix.

Endless Bloom pairs 38% Shimmer with a 14-second decay and slower motion. Prism Drift raises Shimmer to 95% and sets Symphonic Mix to 82%. These settings are original tuning choices inspired by long-tail and strong-shimmer programs. The octave comes from the late reverb. In Lotus Choir and Prism Drift, the stereo delay repeats the octave along with the rest of the tail. In Endless Bloom, the delay feeds the reverb, so the echoes enter the octave stage. Symphonic follows both stages in all three programs.

The optional octave path taps the late stereo return after diffusion and before the early reflections are mixed back in. Four octave voices use overlapping double-speed reads. Each pair of read heads shares a slow fractional delay drift (0.137-0.223 Hz, 0.7 ms excursion either side of center). Its slope limits the pitch variation from this drift to about 1.1 cents. Staggered entry delays and different gains across eight all-pass stages spread the attacks and tails.

Before stereo summing, each voice has two moving formants. Their nominal centers are 720/1220, 810/1460, 925/1770 and 875/1590 Hz. The two peaks move in opposite directions. The stereo band-pass shapes the combined voices. The return joins the wet signal outside the feedback network. All timing and filter choices here are listening estimates.

At 50%, the real-time path approximates the offline choir study. The study used a long noise convolution. The all-pass cascade gives a different phase response and avoids block latency. Before the voice balance update, on the same 48 kHz guitar excerpt, the RMS of the difference from the unshifted output measured -8.15 dB relative to the unshifted output, compared with -8.00 dB for the study. This is a level comparison only.

The octave return keeps its 2220 Hz low-pass cutoff through 50% Shimmer. Above halfway, the square of the remaining normalized travel interpolates the filter's prewarped coefficient toward 5400 Hz. The 30 ms amount ramp drives both gain and tone. The original reverb and the pre-shift anti-alias filter stay unchanged. These endpoints are listening choices.

## Stereo reflections (audition C)

After de-emphasis, take the center of the processed stereo signal through two 300 Hz high-pass stages. Delay it by 1631 samples at 48 kHz, then diffuse it through five all-pass filters. Scale all six lengths with sample rate. Combine 69% of that reflection with 13% of the existing difference signal high-passed at 240 Hz. Add the result to the left channel and subtract it from the right. The reflections cancel in mono. A separate trim reduces the processed level by up to 0.82 dB at full width to compensate for the added stereo energy. The linked peak limiter follows this stage. The final dry path bypasses it.

These are listening choices. The audition used 260 Hz for the center filters. Raising the cutoff to 300 Hz kept the C#4 and D4 tail balance within 6 dB at 44.1, 48 and 96 kHz. With a stereo guitar take at 48 kHz and 120 BPM, Soft Lotus left-right correlation fell from 0.316 to 0.097. Across the six factory presets, the stereo RMS level changed by less than 0.06 dB and the mono fold-down level fell by 0.18-0.82 dB.

The send and return fade together over 30 ms. The amount follows Reverb Mix and reaches full strength at 40% Symphonic Mix with Reverb Mix at 100%. Parallel routing also scales it by Parallel Mix and by Reverb Share up to 50%. Bypassing either stage invalidates the reflection history once the fade completes.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
