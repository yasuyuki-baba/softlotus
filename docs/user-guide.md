# Soft Lotus user guide

[Overview and audio](../README.md) · [Installation](INSTALL.md)

For a mono guitar track, select **mono to stereo** in a host that offers this layout. The dry signal reaches both channels at its original level, while the delay and reverb can spread across the stereo field. With a mono output, the plug-in averages the left and right returns. Stereo in and out remains the default.

Click the lotus icon or **Soft Lotus** at the upper left of either view to open **About**. It shows the build version, active plug-in format, credits and links to the product website and GitHub. Click the close button or outside the panel to return to your sound. You can also press Escape if the host passes the key to the editor.

## macOS

For AUv3, [install the app](INSTALL.md#macos) and insert **Soft Lotus Reverb** in a compatible host.

### Standalone monitoring

Connect headphones or an external audio output and turn the volume down. Monitoring starts off. Soft Lotus blocks the Mac's built-in speakers to prevent feedback. If you're monitoring, click **Stop** before changing settings. Open **Audio Settings** with the gear beside **Monitor** or press **Command-comma**.

- Input and output both start at **System Default**. You can choose each device separately without changing the Mac's defaults.
- Select **Mono** and the channel your guitar uses, or **Stereo** and an input pair. Choose the output pair that feeds your headphones or interface.
- Sample rate and buffer size follow the hardware by default. If you choose a rate or buffer size in frames, clicking **Monitor** requests the change on the device. This may affect other apps. Soft Lotus estimates round-trip latency from the input and output buffers. Actual latency can differ.

Soft Lotus saves these settings separately from presets. Click **Monitor** and allow microphone access when prompted. If a selected device is missing or the output becomes unsafe, Soft Lotus won't switch to another device. Reconnect the device or choose a replacement in **Audio Settings**. After sleep or a device change, check the output before restarting monitoring.

## iPad

Install the [iPad development build](development.md#ipad-app-and-auv3) to use Soft Lotus in either of two ways.

- **In a host**, insert **Soft Lotus Reverb** as an AUv3 effect on an audio track. The host supplies the audio, tempo and session state. Leave the standalone app closed.
- **In the standalone app**, connect headphones or an audio interface and turn the output level down. Select **Mono** for a guitar on either input or **Stereo** for a stereo source. Tap **Monitor** and allow microphone access when prompted. The app falls back to mono input if only one channel is available.

Monitoring starts off. The app blocks monitoring through the built-in speaker to reduce the risk of feedback. Tap **Stop** before changing inputs. After a disconnection, interruption or switch to the background, check the output route and tap **Monitor** again. The app saves the current sound when it enters the background.

Both modes share the preset library, Basic and Advanced controls, and A/B comparison. Tap a numeric value to type it, or double-tap a knob or slider to reset it. In a small host window, drag the panel background to scroll. Tap an address in About to copy it.

## Choose a preset

Click the green preset name display to open the library. Use the **<** and **>** buttons to its right to step through the factory presets in either view.

| No. | Preset | What to try | How it works |
|---|---|---|---|
| 1 | **Soft Lotus** (default) | Hold a chord on a string pad or a mellow brass patch. Listen for the sound to grow wider and deeper as it rings out. | A 3.4-second reverb feeds eighth and dotted eighth echoes, followed by Symphonic. |
| 2 | Lotus Choir | Hold a chord, then mute the strings to hear the upper voices bloom. | A 42 ms pre-delay leads into an 8.4-second reverb with 68% Shimmer. Gentle echoes and slow Symphonic motion let the voices hang together. |
| 3 | Endless Bloom | Swell into a chord and leave space before the next change. | A 14-second decay with 38% Shimmer and slow 0.5 Hz Symphonic lets the upper voice linger behind the chord. |
| 4 | Prism Drift | Pick a high melody and let the last note ring. | Stereo delays repeat the 5.6-second tail with 95% Shimmer. Symphonic at 0.9 Hz adds a slow shimmer behind the dry notes. |
| 5 | Velvet Haze | Pick an arpeggio or let chords ring under a vocal. The notes spread into a warm, string-like backing. | A 4:1 compressor with a 9 ms attack feeds Symphonic and a 2.6-second reverb. |
| 6 | Crystal Rain | Pick a clean arpeggio and listen for each note above the echoes. | Symphonic feeds parallel eighth and quarter note echoes and a 3-second reverb with 30 ms of pre-delay. |

The first three presets start fully wet. For dream pop, try the last three with a clean guitar. **Mix** in Basic blends in the original attack. Prism Drift and Crystal Rain start at 45% wet (55% dry), and Velvet Haze starts at 55% wet (45% dry). Turn Mix up to 100% to hear the effect alone.

In Soft Lotus, Symphonic uses three modulated voices across the stereo field. The left and right channels each share the center voice. When Reverb and Symphonic are both active, soft reflections spread out to the sides about 34 ms later. Lower either stage’s Mix to zero to remove this extra width. The original input at Output Mix stays unchanged. For stage settings, measurements and reference clip boundaries, see the [sound design notes](sound-design.md).

## Adjust the sound in Basic

| From left | Knob | Effect |
|---|---|---|
| 1 | Symphonic | Set the Symphonic Mix from 0% to 100%. Speed and Depth stay fixed. |
| 2 | Echo | Set Stereo Delay Mix from 0% to 100%. Use Advanced to change feedback and timing. |
| 3 | Decay | Reverb decay time from 0.3 to 40 seconds, shared with Advanced Decay. |
| 4 | Tone | Set Reverb High Decay from 1 to 10. Turn clockwise to let high frequencies ring longer. EQ stays fixed. |
| 5 | Shimmer | Blend in four choir voices one octave above the reverb tail. At 0% the octave path is off. Above 50%, the octave also gets progressively brighter. |
| 6 | Mix | Balance the original input and the complete effects chain. 0% is dry, 50% blends them equally, and 100% is fully processed. |

Each knob follows one Advanced parameter, including changes from presets and automation. Double-click a knob to restore its parameter default. Hold Shift while scrolling for finer adjustments to continuous controls such as Decay.

Click a numeric value in Basic or Advanced to type a setting. Both `3.4` and `3,4` set Decay to 3.4 seconds. Press Enter to apply the value or Escape to cancel.

Tone moves in ten steps. Tone, Decay and Shimmer are dimmed when Reverb is off.

Click DELAY in the signal flow to enable Echo on Velvet Haze. Chain PreDelay and Output Mix stay available regardless of stage switches.

The macOS standalone window grows taller when you switch to **Advanced** and shrinks back for **Basic**. In VST® 3, CLAP and macOS AUv3, Soft Lotus requests the new height and your DAW decides the final window size. If space is limited, scroll in macOS AUv3 to reach the lower controls. In VST 3 and CLAP, Advanced fits the controls into the available space.

VST 3 and CLAP share the width between views and remember each view's height separately. Reopening the editor on the same plug-in instance keeps the selected view.

An asterisk beside the preset name (for example, `Soft Lotus *`) means the current settings differ from that preset. Select the same preset again from **Factory** or **User** to reload its library settings, including bypassed stages. The asterisk also clears if you manually restore every value.

### Recover an edited sound

When you leave an edited sound using the arrows or preset menu, **↶ Undo preset change** appears beside the preset name. Click it to recover your edits, even after browsing several presets. This also works after reselecting the same preset.

A and B each remember one edited sound. If you edit a second sound before clicking **↶**, click it again to return to that second edit. You can close and reopen the editor without losing this temporary backup. Loading a project clears it. Use **Save As...** to keep a sound in your library.

### Save your own presets

Click the preset name in Basic or Advanced. **Factory** lists the six built-in programs in DAW order. Hosts that use the VST 3 Preset parameter can also display and select those programs by name. **User** lists your saved sounds. Select **Save As...** to save the active side under a new name. Avoid reserved filenames such as `CON`, `AUX` and `LPT1`. **Save**, **Rename** and **Delete** apply only to a saved user preset. Rename keeps unsaved edits separate. Delete asks for confirmation and leaves the current sound playing.

In the macOS AUv3 and standalone editors, **Save As...** opens **Choose a User Preset Folder** if you haven't [selected a folder](#user-preset-locations). Click **Choose Folder** to continue straight to the name field. **Cancel** stops the save and leaves the folder unset, so **Save As...** asks again next time. With a folder selected, **Save As...** skips the picker.

Names can use up to 48 UTF-8 bytes. Most Japanese characters use three bytes each. To change a name, use **Rename** so the filename and the name inside the XML stay in sync. Copy and paste from another application if your host does not support your input method.

If the DAW recalls a different preset or A/B side while you enter a name or confirm a deletion, Soft Lotus cancels the pending change. Reopen the menu on the sound you want to edit.

A session keeps your sound even if its file changes or disappears. Use **Save As...** to keep a separate copy. Selecting a user preset from the menu loads the current file.

If Soft Lotus cannot load a file, choose **File issues** in the preset menu to see why.

### User preset locations

Each saved sound is one XML file. On desktop, you can copy its `.xml` file between the folders below. Keep the filename unchanged.

On macOS, AUv3 and the standalone app share one folder choice. Neither editor asks for a folder when it opens. Until you choose one, **User** stays disabled. **Save As...**, the effect, **Factory** presets and sounds saved in DAW projects still work.

The picker suggests the VST 3 and CLAP folder when available. On the startup volume, `SoftLotus.pkg` creates it for the logged-in user even if you install only the app and AUv3. After a manual install or in another account, open VST 3 or CLAP once or create the folder yourself. Use **Save As...** to grant access.

To select or change a folder without saving, click the preset name and select **Choose User Preset Folder...**. Choose an existing `User` folder or a `Presets` folder that contains one. Press **Shift-Command-G** in the picker to enter a path below.

Cancelling a folder change keeps the current choice. **Forget User Preset Folder** clears it and disables **User** again. Soft Lotus leaves your files in place and never switches to the local folder automatically.

| Platform | User preset folder |
|---|---|
| macOS AUv3 and standalone (optional local folder) | `~/Library/Containers/io.github.yasuyuki-baba.SoftLotus.AUv3/Data/Library/Application Support/Soft Lotus/Presets/User` |
| macOS VST 3 and CLAP | `~/Library/Application Support/Soft Lotus/Presets/User` |
| Windows | `%LOCALAPPDATA%\Soft Lotus\Presets\User` |
| Linux | `$XDG_CONFIG_HOME/Soft Lotus/Presets/User` or `~/.config/Soft Lotus/Presets/User` |
| iPadOS | `Library/Application Support/Soft Lotus/Presets/User` inside the shared App Group |

### Compare two sounds

A starts with your current sound. Switch to **B** for the first time to hear the selected preset without your edits. To start B from your edited sound instead, click **A > B** before switching. You can now adjust B and alternate between A and B in either view.

Each side keeps its own preset and edits. Preset selection affects only the active side. **A > B** or **B > A** overwrites the other side without switching. The two sides share the running reverb and delay tails.

Saving your DAW project stores both sounds and the active side in the project. Reopening it restores the preset names and saved parameter values, even if a user preset file has moved. Soft Lotus records its plug-in version in the project and in newly written preset files.

### Read the visualizer in Basic

Input spreads the waves and sends petals drifting outward. Their glow follows the output. Longer Decay keeps petals visible longer. Modulation depth increases color saturation. Turning Mix toward dry fades the colors to silver.

Play a short chord and watch for small groups of petals opening on either side. The two delay times set when they appear, following the project tempo when Sync is on. **Delay Mix** controls their brightness. At zero **Feedback**, each side blooms once. Raise Feedback to see fading repeats alternate sides. Bypass Delay to stop the repeats.

The colors follow the active stages, including changes you make in Advanced.

| Reverb | Symphonic on | Symphonic off |
|---|---|---|
| Reverb on | Blue-violet and pink | Deep blue |
| Reverb off | Lavender | Silver |

### Edit individual stages in Advanced

| Stage | Controls and settings |
|---|---|
| Compressor | ON, Threshold (dB), Ratio, Attack (ms) and Level (dB). The Threshold slider shows the sum of the DAW Threshold and Threshold Trim parameters, from -60 to 0 dB. Editing the slider uses trim only outside the original -48 to -6 dB range. Select 2:1, 4:1, 8:1 or ∞:1 from the Ratio menu. The DAW still exposes Infinite Ratio separately. Attack still controls how quickly gain reduction takes effect. Release is fixed at 120 ms. |
| Equalizer | ON, Low Gain, Mid Gain, Mid Frequency, High Gain and Level. The low and high shelves are centered at 280.6 Hz and 6349.6 Hz. Mid-band Q is 1.0. |
| Stereo Delay | ON, Sync, left and right times, Mix and Level. Feedback sets the repeat amount. Balance L/R attenuates the opposite channel of the repeats. L=R is centered. L and R indicate the favored channel. Positive DAW values favor the right. |
| Reverb | ON, PreDelay, Decay, High Decay (1-10 menu), Shimmer, Mix and Level. PreDelay (0-335 ms) delays only the reverb send. |
| Symphonic | ON, Speed, Depth, Mix and Level. |
| Output | Chain PreDelay (0-120 ms) delays the processed signal after EQ. Three extra controls appear in parallel routing and become active when Delay or Reverb is on. Output Mix controls the same blend as Basic Mix. The first three presets start at 100% wet, Prism Drift and Crystal Rain at 45%, and Velvet Haze at 55%. |

### Sync echoes to the song

In **Advanced → Stereo Delay**, turn on **Sync** and choose **Left Note** and **Right Note** independently. Choose a length from 1/1 to 1/32. **D** means dotted (one and a half times the length) and **T** means triplet (two thirds). At 120 BPM, 1/8 gives 250 ms and 1/8D gives 375 ms.

Soft Lotus, Lotus Choir and Prism Drift start with 1/8 on the left and 1/8D on the right. Crystal Rain uses 1/8 and 1/4. Endless Bloom uses fixed times. Velvet Haze starts with Delay and Sync off.

Turn Sync off to return to **Left Delay** and **Right Delay** in milliseconds. Both sets of values are saved. Tempo changes leave the preset unedited. Sync starts at 120 BPM until the host supplies a tempo. If tempo information drops out, VST 3, CLAP and AU keep the last valid tempo. Each tap is limited to 12 seconds.

## Signal flow

Basic and Advanced share a signal flow strip below the preset selector. Click a block to switch that effect on or off. Dimmed blocks are bypassed. The strip follows the preset, routing and modulation position. Stacked Delay and Reverb blocks indicate parallel processing.

Stage switches usually fade over 30 ms. If you turn Reverb back on after a full bypass in a serial route with **Reverb Mix** at 100%, the fade takes 180 ms plus **Reverb PreDelay** (up to 515 ms total). This gives the reflections time to build.

Switching Delay fully off clears its history. Stereo Delay time and Chain PreDelay changes crossfade between fixed read positions to keep the echoes in tune.

The dry signal splits off before the treble boost. A complementary treble cut follows the selected routing. These two filters slightly color the processed sound even with all five stages off. Stereo reflections add width when Reverb and Symphonic work together. A peak limiter then acts on the processed signal.

**Output Mix** (Basic **Mix**) blends the dry signal with the processed signal. Set Mix to 0% or bypass the plug-in in your host to hear the original input. At 100%, you hear the full chain, including any direct sound retained by individual stages.

![The dry path meets the processed signal at Output Mix after de-emphasis, stereo reflections and peak limiting. The lower diagram shows the parallel delay and reverb branches.](signal-flow.svg)

Turning Reverb off fades the stage out over 30 ms and clears its tail. While fully bypassed, Reverb stores no incoming audio. If Delay comes first, as in **Endless Bloom**, echoes still in the delay line can reach Reverb after you switch it back on. To let the original tail ring out, leave Reverb on and mute the strings.

### Delay, reverb and modulation order

Click **Routing** at the right end of the signal flow in Basic or Advanced. Choose a diagram to set the order of all three effects together. The highlighted row shows the current route. Click outside the menu to cancel.

| Row | Signal path |
|---|---|
| 1 | Delay → Reverb → Symphonic |
| 2 | Delay → Symphonic → Reverb |
| 3 | Reverb → Delay → Symphonic |
| 4 | Symphonic → Reverb → Delay |
| 5 | (Delay + Reverb) → Symphonic |
| 6 | Symphonic → (Delay + Reverb) |

**Soft Lotus**, **Lotus Choir** and **Prism Drift** use the third row. Their echoes repeat the reverb tail. **Endless Bloom** uses the first row so its 14-second reverb blends the echoes together.

In the last two rows, both effects receive the same signal. Their individual Mix controls scale the wet returns. **Reverb Share** blends those returns from delay only (0%) to reverb only (100%). **Parallel Mix** blends that result with the signal entering the pair, which already includes any upstream processing. **Parallel Level** sets the gain of the combined signal. Switching to a serial route hides these three controls and keeps their settings.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
