# Install Soft Lotus Reverb

Soft Lotus runs as VST® 3 and CLAP on macOS, Windows and Linux. On macOS, the standalone app also contains the AUv3 effect.

[Verify the download](#verify-a-download) and quit your DAW before installing. On macOS and Windows, choose the installer or the manual archive. Linux uses manual installation. Avoid installing duplicate copies of a format in different folders. Only run software from a source you trust. The Windows installer is unsigned.

For manual installation, extract the matching `.tar.gz` and copy each plug-in as a whole, including any folders inside it.

## macOS

Requires an Apple Silicon Mac running macOS 12 or later. Run your DAW in native Apple Silicon mode. Intel Macs and DAWs running under Rosetta are unsupported.

If you tested a development build that installed `SoftLotus.component`, [save your sounds and move the old component](#if-you-tested-auv2) before installing.

Open `soft-lotus-reverb-macOS.dmg` and run `SoftLotus.pkg`. The installer requires administrator access and offers three choices for all users.

| Installer choice | Installs |
|---|---|
| **Standalone app and AUv3** | `/Applications/SoftLotus.app` including the AUv3 effect |
| **VST® 3** | `/Library/Audio/Plug-Ins/VST3/SoftLotus.vst3` |
| **CLAP** | `/Library/Audio/Plug-Ins/CLAP/SoftLotus.clap` |

For a tagged release, prefer the Developer ID-signed, Apple-notarized DMG. The manual archive does not carry the DMG's notarization ticket. Development builds may be ad hoc signed and unnotarized.

For a manual installation in Finder, choose **Go > Go to Folder** and paste the destination. Create the last folder if needed. These paths install for your account.

| Copy | Destination |
|---|---|
| `SoftLotus.app` (standalone and AUv3) | `~/Applications/` |
| `SoftLotus.vst3` | `~/Library/Audio/Plug-Ins/VST3/` |
| `SoftLotus.clap` | `~/Library/Audio/Plug-Ins/CLAP/` |

For AUv3, open `SoftLotus.app` once to register the extension, then rescan Audio Units in your DAW. You can quit the app. Keep it installed because removing it also removes AUv3.

If macOS cannot verify the developer during a scan, check the release source and [verify the download](#verify-a-download). For a build you trust, look for the blocked plug-in under **System Settings > Privacy & Security** (macOS 12 uses **System Preferences > Security & Privacy > General**). If macOS offers **Open Anyway** for that plug-in, approve it and rescan in your DAW. Keep Gatekeeper enabled. Stop if macOS reports malware or damage.

### If you tested AUv2

The AUv2 development build and AUv3 share the same Audio Unit identifier. The installer leaves `SoftLotus.component` in place. Registering both can cause a conflict. **AUv2 projects do not migrate automatically.**

1. Back up your projects. While AUv2 is still installed, use **Save As** for each sound you want to keep. Save A and B separately if you use both.
2. Quit the DAW. Move any `SoftLotus.component` from `~/Library/Audio/Plug-Ins/Components/` and `/Library/Audio/Plug-Ins/Components/` to a backup folder outside the plug-in search paths.
3. [Install and open the Mac app](#macos). AUv2 used the VST 3 and CLAP preset folder. [Copy compatible user presets](#back-up-and-restore-presets) from there into the AUv3 library.
4. Open a copy of your project. Insert AUv3 where needed, load the saved sounds and check automation before saving.

## Windows

Use a DAW that can load x64 Windows plug-ins. The editor needs a graphics driver that supports OpenGL 2.0 or later and the `GL_ARB_framebuffer_object` extension.

Extract `soft-lotus-reverb-Windows.zip` and run `SoftLotus-Setup.exe` as administrator. Choose **Custom** to select individual formats. The installer uses the 64-bit Common Files directories below.

For manual installation, paste the destination into File Explorer. Windows may ask for administrator permission to copy into Common Files.

| Copy | Destination |
|---|---|
| Entire `SoftLotus.vst3` folder | `%CommonProgramFiles%\VST3\` |
| `SoftLotus.clap` and `SoftLotus.clap.resources` together | `%CommonProgramFiles%\CLAP\` |

## Linux

The prebuilt x86-64 plug-ins require glibc 2.38 or later. Run `getconf GNU_LIBC_VERSION` to check your system. On older distributions, build from source against your system libraries.

Both plug-in formats load the X11, X11-XCB, XCB and GLX runtime libraries during discovery. The editor needs direct GLX rendering with OpenGL 3.2 or later and GLSL 1.50 or later. Software rendering can also meet these requirements.

If the editor does not open, check that your DAW can use direct rendering and that its window is on the default X11 screen. The editor cannot open with forced indirect rendering or inside a window on a separate X11 screen. You can still use the host's parameter controls if available.

Multiple monitors on one X11 screen need no extra setup. If your X server has multiple independent screens (for example, `:0.0` and `:0.1`), each screen needs a TrueColor or DirectColor default visual at a depth of 15 bits or higher, plus `libEGL.so.1` with X11 support. An 8-bit screen can prevent the editor from opening even when the DAW is on a 24-bit screen.

On Wayland, run XWayland and use a DAW that can embed X11 plug-in windows. Install the GTK 3 runtime for confirmation dialogs. If the delete dialog cannot open, Soft Lotus keeps the user preset.

Extract `soft-lotus-reverb-Linux.tar.gz`. Show hidden files in your home directory. Create the folders below if needed. Keep the CLAP resource folder beside the plug-in so the editor can load both fonts.

| Copy | Destination |
|---|---|
| Entire `SoftLotus.vst3` folder | `~/.vst3/` |
| `SoftLotus.clap` and `SoftLotus.clap.resources` together | `~/.clap/` |

## First launch

1. Reopen the DAW, rescan plug-ins if necessary and search for **Soft Lotus Reverb** under audio effects.
2. Insert it on a track. For a mono guitar, choose mono to stereo if your DAW offers it.
3. Play a chord, mute the strings and turn **Mix** down to hear more of the attack.

The plug-in installs its six factory sounds automatically. The archive's `Factory` folder is a spare copy. Save your variations with **Save As**.

## Update or remove

Quit the DAW and standalone app and [back up your presets](#back-up-and-restore-presets). For installer-based updates, run the new installer. On Windows, remove an installer-based installation through **Settings > Apps**. On macOS, remove the installed bundles from the system folders listed above. On Linux or for manual installations, replace or remove the plug-in files and their matching resource folders. Leave your preset libraries in place.

## Back up and restore presets

On Mac, AUv3 and the standalone app share one library. VST 3 and CLAP share another. They do not sync, so back up both if you use both. In Finder, choose **Go > Go to Folder** and paste the path below.

| System | Preset library |
|---|---|
| macOS AUv3 and standalone | `~/Library/Containers/io.github.yasuyuki-baba.SoftLotus.AUv3/Data/Library/Application Support/Soft Lotus/Presets/` |
| macOS VST 3 and CLAP | `~/Library/Application Support/Soft Lotus/Presets/` |
| Windows | `%LOCALAPPDATA%\Soft Lotus\Presets\` |
| Linux | `$XDG_CONFIG_HOME/Soft Lotus/Presets/` or `~/.config/Soft Lotus/Presets/` |

1. Quit the DAW and standalone app. Copy the `.xml` files from each library's `User` folder into separate backup folders. Leave `.softlotus.lock` in place.
2. To restore or transfer sounds, open the destination format once to create its folders, then quit. Copy the XML files directly into its `User` folder. Keep the filenames unchanged and skip any conflicting names.
3. Reopen Soft Lotus and check **User** in the preset menu. If a sound is missing, check **File issues**. For a name conflict, use **Save As** in the source library to create a uniquely named copy, then transfer that file.

## Verify a download

Save the matching `.sha256` file next to the download. For manual archives, substitute the full `.tar.gz` filename in the examples below. From the download folder, use the command for your system. If verification fails, download both files again before installing.

- Linux - `sha256sum -c soft-lotus-reverb-Linux.tar.gz.sha256`
- macOS - `shasum -a 256 -c soft-lotus-reverb-macOS.dmg.sha256`
- Windows PowerShell - compare `(Get-FileHash soft-lotus-reverb-Windows.zip -Algorithm SHA256).Hash` with the first field of the checksum file. Letter case does not matter.

## License and source

Soft Lotus Reverb is distributed under the GNU General Public License, version 3 or later, without warranty. See `licenses/GPL-3.0.txt` for the terms. For tagged releases, `licenses/SoftLotus.txt` includes the command to download the matching source and build scripts. For untagged builds, request the exact source from the distributor. Keep the third-party notices in `licenses/` with the distribution.

VST is a registered trademark of Steinberg Media Technologies GmbH.
