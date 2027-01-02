# Soft Lotus developer guide

[Overview](../README.md) · [Contributing](../CONTRIBUTING.md) · [Requirements](requirements.md) · [Roadmap](roadmap.md)

Run commands from the repository root. See [EffectChain.cpp](../SoftLotus/dsp/EffectChain.cpp) for the processing order.

## Source layout

The root CMake project loads iPlug2 from `modules/iPlug2` and adds the [SoftLotus](../SoftLotus) plug-in project. The entry files and `config.h` sit alongside `SoftLotus/resources/` and `SoftLotus/scripts/`, following the iPlug2OOS project layout. DSP, visualization, benchmarks and tests live in `SoftLotus/dsp/`, `visualization/`, `bench/` and `tests/` respectively. The audio rendering tools live in `tools/audition/`.

## Plug-in identity

Keep the manufacturer code `BABA` and plug-in code `Slts` stable. They identify the Audio Unit (`aufx Slts BABA`) and form the last eight bytes of the VST® 3 processor ID. The CLAP ID is `io.github.yasuyuki-baba.SoftLotus`.

## Prerequisites

Install CMake 3.25 or later, Python 3.9 or later, Git and a C++20 compiler. Use Xcode on an Apple Silicon Mac running macOS 12 or later or Visual Studio with the Desktop development with C++ workload on Windows. For plug-in development on Debian or Ubuntu, install the following packages.

```sh
sudo apt-get install build-essential cmake ninja-build pkg-config \
  libfreetype-dev libfontconfig-dev libx11-dev libx11-xcb-dev libxcb1-dev \
  libxi-dev libxext-dev libxrender-dev libxrandr-dev libxfixes-dev libxcursor-dev \
  libgl-dev libegl-dev libgtk-3-dev libasound2-dev
```

### Native plug-ins and tests

On macOS, use Xcode for the app and extension. Replace the configure command below with `cmake --preset macos-xcode -B build/native`.

```sh
git submodule update --init modules/iPlug2
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --config Release --parallel
ctest --test-dir build/native -C Release --output-on-failure
```

Use `cmake --preset linux-ninja`, `cmake --preset macos-xcode` or `cmake --preset windows-vs2022` to configure with the same generator as CI. Presets write to `build/<preset-name>/` by default. Set `-B` to pick a different build directory and pass `--config Release` when building with Xcode or Visual Studio.

### Test session state

[SessionXML.h](../SoftLotus/state/SessionXML.h) writes UTF-8 XML into the host's state stream. The root is `<SoftLotusSession version="1" pluginVersion="1.2.3" active="A">`. Each initialized side (`A` and optionally `B`) has a zero-based factory `slot`, a `Current` element and an optional named `Reference` for a user preset. Both elements use the preset layout (`version="1"`) with 43 values in plain units. The session and preset layouts are versioned independently. The active side must exist. The reader checks the entire state before applying any values. It limits sessions to 16 KiB and 512 occurrences of `<`.

The plug-in takes a consistent snapshot before formatting XML. iPlug2 uses a private slot index to recall preloaded factory values without parsing XML. VST3 appends its 32-bit bypass flag to the XML. CLAP streams the XML directly. AUv3 stores it in `fullState["data"]`. Run `softlotus-session-xml` and the host tests to check A/B round trips, truncated documents and rejection of unsupported state without changing the current sound.

On Windows and Linux, the VST3 integration test checks all 43 live values at startup and after each factory program change. It checks reset defaults separately and verifies that program changes refresh the host's parameter cache without sending automation edits. It also exercises processor-only program changes, automation in the same block, immediate session saves and concurrent state recall during mono-to-stereo bypass.

VST3 hosts can send a program to the processor and controller in either order. [VST3Notifications](../SoftLotus/VST3Notifications.h) keeps the recent explicit automation points for each control and factory slot separately, including Bypass. A delayed Bypass callback must preserve pending Mix and program notifications. Tests cover a complete bank of program changes, repeated changes on the same slot and an immediate session save after stopping playback.

The processor keeps up to 24 explicit points per control and slot in fixed storage. It initially expects at most four delayed program callbacks per slot. A matching older point can confirm a longer sequence. This leaves room for an intentional reselection when a host drops early callbacks. The association includes points before the program and points in the immediately preceding automation block. If a program still awaits a callback and has no subsequent override in its block, points in the next block can also belong to that program. A block without control points ends this association. Factory values and interpolated samples do not create pending notifications. Each match consumes one point. A new independent stopped edit, a state or preset recall, or a new processing run clears outstanding matches. VST3 supplies no identifier linking a controller callback to a processor point. If the first stopped edit exactly matches an outstanding point, the plug-in can interpret it as that notification.

The portable `softlotus-adapters` test checks the scope and expected match counts of the CLAP source changes. Native configuration also checks the pinned iPlug2 anchors before compiling the generated copies.

Run the host tests through CTest. For VST3 and CLAP, the [launcher](../SoftLotus/tests/run_host.py) sets `SOFTLOTUS_TEST_PRESET_ROOT` to a fresh temporary folder for each process and checks that the plug-in installed its factory presets there. Running the test binaries directly uses your personal preset library.

VST3 and CLAP tests exercise short stream reads and writes, channel layouts, tempo changes and fixed latency across resets. Both formats interrupt a block between automation points to verify that an older edit cannot overwrite restored state. VST3 checks multiple program changes in one block, delayed controller updates across playback stops, mixed program and parameter notification order, single-precision echoes, fresh edits after processor-only changes, and bypass readback before and after idle. It also checks automation offsets, constant and changing segments, bus activation across layout changes and non-finite input during bypass. CLAP repeats the restore check during a parameter flush and checks that fractional stepped values select the same note during processing, display and flush. It verifies that a stopped, active plug-in reports each tail change once. It also checks echo timing through tempo changes, fades and sleep, including echoes that reach Symphonic just before Delay fades out.

On macOS, `softlotus-au` registers the built app and loads its embedded AUv3 in a Swift test host. The [shared checks](../SoftLotus/tests/AUv3Checks.swift) cover factory presets, parameters, state recall and offline rendering in three layouts. The [Mac host](../SoftLotus/tests/mac/AUHost.swift) also checks parameter text, tail changes, edited A/B recall, failed restores and bypass audio.

### Extend the preset format

[PresetXML.h](../SoftLotus/PresetXML.h) reads and writes version 1 for standalone presets and both session sides. Each of the 43 keys must occur once. `delayLeftNote` and `delayRightNote` use indices 0 to 17 in groups of three (straight, dotted, triplet) for denominators 1, 2, 4, 8, 16 and 32. The audition renderer uses its BPM argument for synced delays.

The plug-in accepts UTF-8 XML with or without a byte order mark. Preset files are limited to 8,192 bytes and 150 occurrences of `<`. Names must fit in 48 UTF-8 bytes. The reader skips extra parameter elements. Saving a user preset drops those extra elements. The preset menu reports unreadable files and filename mismatches under **File issues**. When changing the schema, update the shared reader, writer, factory generator, XML sources and host tests together.

### Test the native editor on Linux

Linux CI and release builds enable the native editor tests. Each test starts its own Xvfb display and uses a temporary preset library.

The NanoVG renderer needs direct GLX rendering, OpenGL 3.2 and GLSL 1.50. [LinuxEditor.cpp](../SoftLotus/ui/LinuxEditor.cpp) rejects forced indirect rendering before the first GLX call. On X servers with multiple independent screens, even a GLX query can fail inside Mesa when a driver is missing or one screen uses indexed color. The editor first checks that each screen has a TrueColor or DirectColor default visual of at least 15 bits. It then loads `libEGL.so.1` dynamically and checks that EGL can initialize each screen. This check uses the editor's private display and does not bind a context. Plug-in discovery and single-screen editors do not need EGL.

On all displays the editor checks the screen's `GLX_ARB_create_context_profile` extension before creating a context and verifies direct rendering afterward. The [iPlug2 adaptation](../SoftLotus/LinuxEditor.cmake) validates the parent, creates the child with a checked XCB request and verifies NanoVG initialization before laying out controls. If the host destroys the parent first, the editor stops drawing and uses an unmapped window to release its GL resources. Error handling stays local to the editor's X11 connection.

A host may already have an EGL context current on the GUI thread. Before binding GLX, the editor saves and releases that context. After the GLX scope ends it restores the host's display, context and separate read and draw surfaces. If binding fails the editor skips the GL operation. The [EGL test host](../SoftLotus/tests/HostEGL.h) verifies both OpenGL and OpenGL ES bindings, the viewport and GL errors across attachment, drawing, scaling and removal.

Both formats reject a zero window ID when embedding. CLAP still supports explicit floating windows. Repeating `set_parent` with the same parent keeps the existing editor. Call `hide` before moving it to another parent. Size and scale callbacks check whether the child still exists before resizing, even if the next GUI tick has yet to process its destruction.

[VST3 and CLAP resize handling](../SoftLotus/EditorResize.cmake) keeps the embedded view and reported size aligned with the host window. The tests restore dimensions before attachment, deny a larger window on a tab change or scale request, and resize the hidden CLAP editor. A denied tab resize keeps the current height and leaves the controls accessible. A denied scale change keeps the previous scale.

The CLAP and VST 3 graphics tests cover forced indirect rendering and automatic fallback on one and two X11 screens, with indirect GLX both allowed and disabled. They also cover missing GLX, OpenGL 3.1, GLSL 1.40, mixed color depths, invalid or cross-screen parents and parent destruction followed by a scale change. VST 3 also checks a late resize and successful attachment with 16-bit and 24-bit screens. CLAP checks repeated parent requests, reattachment after hiding and floating windows.

The full CLAP editor test drives the plug-in with XTest and checks individual Basic knob edits, A/B recall, factory and user preset reselection, user preset files, tab switching, resizing and reopening at 200% scale. Preset Undo tests cover browsing, independent edits on A and B, user references and clearing the backups on session restore. In Advanced it checks signal flow switches, threshold automation gestures and menu selections. The delete test answers the GTK confirmation on that display. Run it through CTest so the launcher isolates input and files.

The test records host gestures for wheel, drag, text and reset edits. It moves Shimmer while the host sends two automation events and checks that the editor, host and saved session agree. If the host rejects an edit and then automates the same control, retrying must preserve gesture boundaries, edits to other controls and newer manual edits. Factory navigation must request a parameter rescan and mark the session dirty. Loading a session from the host must refresh the values without marking the project as edited.

```sh
sudo apt-get install xvfb libxtst-dev libgl1-mesa-dri
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_TEST_EDITOR=ON
cmake --build build/native --target softlotus-editor-tests softlotus-vst3-tests --parallel
ctest --test-dir build/native -R '^softlotus-editor' --output-on-failure --no-tests=error
```

To run only the graphics compatibility checks, use `ctest --test-dir build/native -L graphics --output-on-failure --no-tests=error`. The full CLAP test uses the default layout and English menu positions. When changing those controls, check the rendered editor and update the test coordinates as needed.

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

CI runs on pushes to `main`, pull requests against any branch and manual dispatches. CI and release jobs cache the staged VST3 and CLAP SDKs by OS, architecture and the hash of the root `CMakeLists.txt`. Changing an SDK revision invalidates the cache. External actions are pinned to full commit SHAs. If the Release build, CTest, macOS validation or packaging fails, the check annotation includes an excerpt from the log. Open the failed step for the full output.

CI and release builds use the same [build and test action](../.github/actions/build-and-test/action.yml). Add `-DSOFTLOTUS_BUILD_AUDITION=ON` to include the command-line renderer and its integration tests locally.

On macOS both workflows enable `SOFTLOTUS_ENABLE_PLUGIN_VALIDATION` and run `softlotus-validate`. Keep `IPLUG_DEPLOY_PLUGINS` off and use a clean test account without Soft Lotus installed. The target runs pluginval on VST3 and auval on the embedded AUv3. The [AUv3 launcher](../SoftLotus/scripts/validate-audio-unit.sh) verifies the app signature, registers the build in place with Launch Services and PlugInKit and removes temporary registrations on exit. The extension keeps Factory in its sandbox.

To check [user preset sharing](user-guide.md#user-preset-locations) on a fresh Mac account, run the signed `SoftLotus.pkg` on the startup volume with only **Standalone app and AUv3** selected. Before first launch, verify that the logged-in user can write to `~/Library/Application Support/Soft Lotus/Presets/User/`. Open the app, rescan Audio Units and open AUv3 in a DAW. In both editors, verify that no picker appears, User is disabled and **Save As...** is available.

In the app, select **Save As...** and click **Cancel** in **Choose a User Preset Folder**. Check that no name field opens or file appears. Retry **Save As...** and confirm the suggested VST3 and CLAP User folder with **Choose Folder**. Type a preset name without clicking the editor again. Press Return, quit the app and DAW, then rerun the installer with CLAP selected. Verify that the preset file is unchanged and loads in CLAP.

In AUv3, cancel **Choose User Preset Folder...** and verify that **Save As...** goes straight to naming. Load the saved sound, save the project and select **Forget User Preset Folder**. Reopen the project and app. Check that User stays disabled, the files remain intact and session recall, audio and Factory still work. Test manual selection of both `User` and its `Presets` parent. For external folders the extension stores a security-scoped bookmark in its sandbox and resolves it for each menu or file operation.

The iPlug2OOS layout uses a pinned Git submodule at `modules/iPlug2`. The submodule tracks the `integration2` branch of the iPlug2 fork. Each build directory stages VST3 SDK 3.8.0, CLAP 1.2.10 and the pinned CLAP helpers in its own `sdks/` folder. CMake fetches them on first configure and leaves the submodule untouched. To use an existing iPlug2 checkout with the SDKs installed, pass `-DIPLUG2_DIR=/path/to/iPlug2`.

[IPlugAdaptations.cmake](../SoftLotus/IPlugAdaptations.cmake) adapts build-directory copies of the iPlug2 numeric key filter and parameter parser. The editor accepts a decimal point or comma and keeps its current value on invalid input. VST 3 and CLAP use the same [numeric parser](../SoftLotus/ParameterText.h) but report conversion failures to the host and leave its output argument untouched. Parameters with a 0.1 step display one decimal place. The VST3 Preset parameter displays factory names and accepts a name or a normalized number from 0 to 1. Both decimal separators work for this parameter too. These display rules leave automation precision and the decimal point in XML unchanged.

The [Apple targets](../SoftLotus/apple/AudioUnit.cmake) share AUv3 adaptations. The build lets the CLAP plug-in process automation at its sample offsets. [CLAP processing](../SoftLotus/ClapProcessing.cmake) retains the last valid tempo and restarts the silence countdown when a tail becomes audible. [CLAP edit delivery](../SoftLotus/ClapEditor.cmake) retries rejected host events. The [edit queue](../SoftLotus/ClapEdits.h) preserves gesture pairs across state changes and coalesces excess edits by parameter if the queue fills. Check these adaptations when upgrading iPlug2.

The build produces `SoftLotus.vst3` and `SoftLotus.clap` in `build/native/out/` on Linux, macOS and Windows, plus `SoftLotus.app` with its AUv3 extension on macOS. GitHub Releases packages each platform as `soft-lotus-reverb-<OS>.tar.gz` with a copy of the **Factory** folder. The plug-in can install these files on its own. The archive also includes a `licenses/` folder with notices for iPlug2, the VST3 SDK, the CLAP SDK and helpers, Roboto and M PLUS 1p. The macOS archive and disk image also include the MetalNanoVG MIT license from the pinned framework.

The NanoVG editor uses Roboto with [M PLUS 1p Regular](https://github.com/google/fonts/tree/main/ofl/mplus1p) as a fallback for Japanese names. The unmodified font is distributed under the [SIL Open Font License 1.1](../SoftLotus/resources/fonts/LICENSE-MPLUS1p.txt). Include both font licenses with every format. Windows embeds both font files. Linux and macOS load the copies in the plug-in resources.

Every archive includes [iPlug2-dependencies.txt](../SoftLotus/resources/iPlug2-dependencies.txt). It covers WDL, NanoVG, NanoSVG, stb, Khronos and FontStash, including Bjoern Hoehrmann's UTF-8 decoder. It also covers both GLAD versions (0.1.28 for GL2 on Windows and 0.1.18a0 for GL3 on Linux), Destroy FX AU Utilities and Red Sweater Software's macOS text entry code.

For the decoder, keep both the 2008-2010 credit in FontStash and the 2008-2009 copyright in the [full MIT notice for the same table](https://github.com/ngtcp2/sfparse/blob/b9673f9c5d010955c9ce310856c22f8d1505383f/sfparse.c#L769-L817).

Packaging compares the archived notices with the originals byte for byte. It also checks the SHA-256 of the entire reviewed `iPlug2-dependencies.txt` after collapsing whitespace to single spaces. When updating iPlug2 or changing graphics backends, compare each notice with its upstream source before updating `DEPENDENCY_NOTICES_SHA256` in [the release verifier](../SoftLotus/scripts/verify_release.py).

The [VST Compatible logo](licenses/vst-compatible.png) is the unmodified [official artwork](https://github.com/steinbergmedia/vst3_doc/blob/6d4737c9e70750056e731d88d49aa06eefc8a1a4/artwork/VST_Compatible_Logo_Steinberg_negative.png) from the pinned SDK documentation. Follow the [trademark guidelines](https://github.com/steinbergmedia/vst3sdk/blob/9fad9770f2ae8542ab1a548a68c1ad1ac690abe0/VST3_Usage_Guidelines.pdf) when publishing documentation, release notes or videos. When updating the [demo video](video/soft-lotus.mp4?raw=true), check the closing card for the logo, the ® symbol and the attribution in the video itself. The SDK's MIT license covers its code. Steinberg retains the rights to the mark and logo.

Soft Lotus uses GPL-3.0-or-later. Every archive includes the GPL text and `licenses/SoftLotus.txt`. On a GitHub tag build, the notice gives the clone command for the matching release tag and pinned iPlug2 submodule. Branch builds and local builds direct recipients to the distributor for the exact source, even if you set `SOFTLOTUS_VERSION` manually. Make the corresponding source, dependency revisions and build scripts available to every binary recipient. For a private repository, supply source access or distribute the matching source alongside the binaries. For an untagged build, retain the exact checkout and any local changes. GitHub source ZIPs omit submodule contents.

The verifier checks both modules in the Linux and Windows archives. It matches the x86-64 ELF or PE headers to the target and requires the VST3 binary in `Contents/x86_64-linux` or `Contents/x86_64-win` respectively.

CI and CD build Linux binaries on Ubuntu 24.04. Before changing the runner, check both plug-ins against the glibc 2.38 baseline. Linux packaging requires GNU `readelf` from `binutils`. CMake omits build-time library search paths from the Linux VST3 and CLAP modules. Packaging rejects either module if it contains an ELF `RPATH` or `RUNPATH` entry. The verifier checks the highest GLIBC symbol version required by each shipped module and rejects builds requiring newer than glibc 2.38. Build on a compatible distribution or sysroot if the check fails.

[TextEntry.cmake](../SoftLotus/TextEntry.cmake) keeps editor text and its undo history in Unicode code points and binds clipboard commands to the current input field. [PresetParser.cmake](../SoftLotus/PresetParser.cmake) checks incomplete end tags and numeric character references in a build-tree copy of WDL's XML reader.

For a focused Linux check, follow the [native editor setup](#test-the-native-editor-on-linux) with `SOFTLOTUS_TEST_EDITOR=ON` and the default NanoVG/GL3 renderer. Run the preset and editor tests separately so CTest reports an error if the editor tests are missing. The three editor tests check displayed preset names, text entry in two editors and synchronous VST3 saves during A/B changes.

```sh
cmake --build build/native --target softlotus-preset-tests softlotus-editor-tests softlotus-vst3-tests --parallel
ctest --test-dir build/native -R '^softlotus-(embed-)?presets$' --output-on-failure --no-tests=error
ctest --test-dir build/native -R '^softlotus-editor-(clap-(preset-names|text-entry)|vst3-session)$' --output-on-failure --no-tests=error
```

Edit [the factory XML files](../SoftLotus/resources/presets) to change the shipped sounds. CMake runs `SoftLotus/scripts/embed_presets.py` to add `pluginVersion` to the copies in `out/Factory`, embed those bytes and compile the settings for fallback and offline rendering. Leave this attribute out of the source files. The User preset writer also records the current build. A missing or different build number has no effect on decoding. The list in `SoftLotus/CMakeLists.txt` fixes the program order. Each version 1 XML file uses a `SoftLotus` root with a name matching the filename stem and one element per parameter ID in plain units.

At startup the plug-in refreshes the build stamp only when a local file matches the current factory source, allowing for line endings and the generated `pluginVersion` attribute. An unsupported file stays on disk and the plug-in uses its built-in sound. Test factory changes with a fresh library to avoid picking up locally edited values.

On Linux, copy `SoftLotus.vst3` to `~/.vst3/` and copy `SoftLotus.clap` together with `SoftLotus.clap.resources` to `~/.clap/`. Keep the CLAP resource directory alongside the plug-in so the editor can load both fonts. Alternatively, pass `-DIPLUG_DEPLOY_PLUGINS=ON` at configure time to deploy to the local plug-in directories.

A release tag such as `v1.0.0` sets the build version to `1.0.0`. CMake generates the plug-in version header, macOS bundle metadata and Windows resource values from this number. Use three decimal components without leading zeros. The maximum is `65535.255.255` because the plug-in version uses 16, 8 and 8 bits.

New build directories default to `0.0.0`. To check release metadata locally before tagging, configure with `cmake -S . -B build/native -DSOFTLOTUS_VERSION=1.0.0` and rebuild. CMake caches the value. Pass `-DSOFTLOTUS_VERSION=0.0.0` to return to a development build.

The packaging script sets a 022 umask and normalizes permissions on the macOS and Linux distribution copies. Before writing a checksum, the verifier checks every entry in both platforms' tar archives. Directories and plug-in executables require mode `0755` and other files require `0644`. Windows archives skip the POSIX mode check. On macOS the installer script also checks each component root, executable and resource before packaging and after expanding the final package. On a fresh Mac, install all formats and test them from a standard user account.

Packaging requires the default `SOFTLOTUS_ENABLE_TESTS=ON` and `BUILD_TESTING=ON`. For single-configuration generators such as Ninja or Unix Makefiles, set `-DCMAKE_BUILD_TYPE=Release` when configuring. Packaging stops if that setting is missing or selects another configuration. It rebuilds the Release plug-ins and reruns the CLAP and VST3 host tests (CLAP and AUv3 on macOS) before staging.

The verifier checks the archived binaries, Windows file and product versions, macOS bundle versions, factory XML and font bytes. It compares license notices with the project files and configured SDKs, and rejects duplicate entries, unexpected files and empty directories left in bundles by previous builds. A manual release run on a branch creates artifacts for inspection without publishing a release.

After a native Release build, run `bash SoftLotus/scripts/package-release.sh Linux` (or use `macOS` or `Windows` on that platform). CI and CD run the same command after validation. Packaging uses the configured version and the verified plug-in payload in the [iPlug2OOS release formats](https://github.com/iPlug2/iPlug2OOS/blob/7497b0e913fdd1aa0537c1748bafb7a0c61442c3/.github/workflows/release-native.yml).

- macOS uses `pkgbuild`, `productbuild`, `pkgutil` and `hdiutil`. The DMG contains a system-wide PKG with separate choices for the app with AUv3, VST3 and CLAP. The script checks the arm64 architecture and bundle signatures, compares the expanded plug-in files with the staged files and verifies the disk image.
- Windows uses Git Bash and Inno Setup 6.3 or later. Put `ISCC.exe` on PATH or use the default Inno Setup 6 location. The ZIP contains an x64 installer with selectable VST3 and CLAP components.
- Linux ships the manual tarball only. Copy the VST3 bundle to `~/.vst3/` and the CLAP file and resource directory to `~/.clap/`.

### macOS signing and notarization

Local builds, pull requests and ordinary manual CI builds use ad hoc plug-in signatures and unsigned installers. No signing credentials are required for them.

Set up the `macos-signing` environment in this repository. Restrict deployments to trusted `main` and release tags, and restrict creation of `v*` tags to trusted release maintainers. Do not add these credentials as repository-wide secrets.

- Set `APPLE_TEAM_ID` as an environment variable.
- Add `APPLE_SIGNING_P12_BASE64` (base64 of the password-protected PKCS#12 containing both Developer ID Application and Developer ID Installer identities and their private keys) and `APPLE_SIGNING_P12_PASSWORD` as environment secrets.
- Add `APPLE_NOTARY_EMAIL` and `APPLE_NOTARY_PASSWORD` (the Apple Account app-specific password) as environment secrets.

From `main`, run **CD Release** with **Sign and notarize a macOS candidate from main without publishing a release** selected. Select the artifact option only if you want to download the candidate. No tag or GitHub Release is created. The signing job runs on a GitHub-hosted Mac and removes its temporary keychain after packaging. It signs VST3, CLAP, the embedded extension, the containing app, the product package and the disk image, then submits the disk image to Apple. It verifies the stapled ticket and recomputes the DMG checksum before uploading anything.

A pushed release tag on `main` history publishes only after the signed macOS job and the Linux and Windows builds succeed. Test installation, upgrades and removal on a clean Mac before publishing. Verify that a preset saved in the standalone app appears in the AUv3 menu. Repeat with VST3 and CLAP.

All platforms also provide a manual tarball. The script stages the bundles, notices and guide in a temporary directory under `dist/`. Packaging adds the VST Compatible logo to the offline copy of the [installation guide](INSTALL.md). The tar archive and the installers use the same copy. Each tar entry has UID and GID 0 and empty user and group names. Follow the guide to verify the checksum in `dist/`.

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

The Shimmer path interpolates four octave voices together using SSE2 or NEON. Reverb uses the same branchless interpolation for fractional reflection and modulation taps. Output Mix uses the same interpolation for a single float sample and a full tile. The DSP and its header templates disable automatic multiply-add contraction on GCC and Clang so processing a partial tile preserves the same rounding. Targets without SSE2 or NEON use scalar interpolation. Compare renders on the same architecture and compiler, especially during changes to Shimmer and pre-delay.

The commands below use the executable built by `softlotus-benchmark-run`. For multi-configuration generators, use `build/core/Release/softlotus-benchmark` on macOS or Linux and `build/core/Release/softlotus-benchmark.exe` on Windows. Keep the output paths unchanged.

To cover all six factory sounds and four additional cases at both rates, run the following command. It keeps the CSV, listening samples and reports in a separate `buffers/` directory.

```sh
build/core/softlotus-benchmark --buffer-sizes 64,128,256,512 --output build/core/benchmarks/buffers/metrics.csv
```

Specify sample rates in Hz, for example `--sample-rates 48000,96000`. The benchmark accepts 8000 to 384000 Hz and positive integer buffer sizes that fit at least one measured block. The bypass case disables all five effect stages while audio flows through the processor. The silence case starts Soft Lotus with silent inputs and measures idle processing.

The benchmark expresses elapsed processing time as a percentage of each block's audio duration. At 256 samples, the reference case and each factory sound must meet both [CPU limits](requirements.md#8-cpu-budget). The average (`avg_cpu_percent`) and nearest-rank 99th percentile (`wall_p99_percent`) have limits of 5% and 8% at 48 kHz, or 9% and 14% at 96 kHz. Exceeding a limit adds `cpu_avg` or `cpu_p99` to `fail_reason`. Override the P99 limits with `--cpu-p99-48` and `--cpu-p99-96`. The older `--cpu-peak-48` and `--cpu-peak-96` options now set the same P99 limits.

Inspect `wall_p999_percent`, `peak_cpu_percent` and `overruns` even when the benchmark passes. An overrun means a block took longer to process than its audio duration. Where `CLOCK_THREAD_CPUTIME_ID` is available, compare `thread_at_wall_peak_percent` with `peak_cpu_percent` to see how much CPU time the slowest block consumed. The independent thread peak may occur on another block. Thread timing includes the two elapsed clock reads and can slightly exceed elapsed time.

The [CSV comparison tool](../SoftLotus/scripts/compare_benchmarks.py) checks average and P99 regressions across matching cases. Both files must include `wall_p99_percent`. If the current CSV repeats a case, the tool compares every occurrence against a single baseline or pairs equal numbers of runs in file order. Other repeat counts cause an error. Use `--p99-ratio` (formerly `--peak-ratio`) to override the default ratio of 1.20. Latency increases and additional overruns are checked separately.

To investigate intermittent peaks, run the following command on an otherwise idle machine.

```sh
build/core/softlotus-benchmark --spike-check --sample-rates 96000 --buffer-sizes 64,256 --output build/core/benchmarks/spikes.csv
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

## iPad app and AUv3

The iPadOS 16+ target builds a SwiftUI app and an embedded AUv3 audio effect (`aufx Slts BABA`). The app loads the same extension a host sees. Only the extension links the C++ DSP and Metal editor. The app manages live input and saves its own session on backgrounding. See [iPad controls and monitoring](user-guide.md#ipad).

Use an Apple Silicon Mac with Xcode 15 or later, the iOS SDK, an installed iPad simulator runtime and the prerequisites above. From the repository root, run the two builds in separate build directories.

```sh
git submodule update --init modules/iPlug2
bash SoftLotus/scripts/build-ipad.sh simulator
bash SoftLotus/scripts/build-ipad.sh device
```

The simulator script creates a temporary iPad, installs the app and checks AU discovery, the six factory presets, 43 parameter addresses and session recall. An offline impulse must leave a finite wet tail with stereo, mono-to-stereo and mono routing. A second launch checks the editor and shared preset files and saves `build/ipad-simulator/iPad.png`. No microphone is needed. The script deletes its simulator when finished.

The device script creates an unsigned archive at `build/ipad-device/SoftLotus.xcarchive`. Both scripts verify the app, extension, identifiers, versions, architecture and bundled resources. The [iPad workflow](../.github/workflows/ipad.yml) runs these checks separately from desktop packaging. It uploads only the simulator screenshot.

### Run on a physical iPad

1. Set `SOFTLOTUS_APP_ID` to a bundle ID registered to your team before running the device script. The default is `io.github.yasuyuki-baba.SoftLotus`. The app and extension share `SOFTLOTUS_VERSION` (default `0.0.0`) and `SOFTLOTUS_APP_BUILD` (default `1`).
2. Open `build/ipad-device/SoftLotus.xcodeproj` and select the `SoftLotus` scheme. In Signing & Capabilities, assign your team and the appropriate provisioning profile to each target. The extension ID is the app ID followed by `.AUv3`.
3. Register `group.<app-id>` and enable that App Group on both targets. Enable Inter-App Audio on the containing app for hosting. Only the app requests microphone access, and only when the user starts monitoring.
4. Build and run on the iPad. Keep the output level low. Test a mono guitar input and a stereo interface with headphones. Check permission denial, built-in speaker protection, unplugging, interruptions and backgrounding. Verify that monitoring stays off until restarted by the user.
5. Open the effect in an AUv3 host. Test tempo sync, automation, bypass, session recall including A/B, shared user presets, rotation and a compact editor. Check tails and audio stability at 44.1, 48 and 96 kHz where the interface supports them.

## macOS standalone app

Build on an Apple Silicon Mac with Xcode. The app embeds `SoftLotusUnit.appex` and loads it through AVAudioEngine. For live input, follow the [monitoring instructions](user-guide.md#macos).

```sh
cmake --preset macos-xcode -B build/native
cmake --build build/native --config Release --target SoftLotus
open build/native/out/SoftLotus.app
```

Switch from **Basic** to **Advanced** and back. Check that the standalone window grows taller and returns to its original height without changing width. Repeat in VST3, CLAP and macOS AUv3 hosts that accept or decline resize requests. Verify that the editor respects the host's final size. In a small AUv3 window, scroll to **Output Mix** and adjust it.

The `softlotus-audio-settings` and `softlotus-editor-sizing` tests check device selection, channel maps, estimated latency, preferences and window geometry without audio hardware.

On a physical Mac, connect headphones and a multichannel interface. Keep the volume low.

1. On first launch, check that monitoring is off. Open **Audio Settings** with the gear beside **Monitor** and with **Command-comma**. Verify **System Default** for both devices and hardware defaults for sample rate and buffer size.
2. Test separate input and output devices. On the interface, test one channel in **Mono**, then a **Stereo** input pair and a different output pair. Confirm the routing and check that macOS default devices stay unchanged. Verify that settings require **Stop** before editing and survive preset changes and relaunch.
3. Select a supported rate and buffer size. Check the hardware values before and after **Monitor**. Verify the round-trip estimate against the input and output buffer durations. Restore the original hardware settings after testing.
4. Check microphone permission denial and built-in speaker protection, including an aggregate output that includes built-in speakers. Select the current default output explicitly, then switch the system default and verify that monitoring stops. Unplug the headphones or disconnect the selected interface during monitoring. Verify that monitoring stops without switching devices and stays off until you reconnect or reselect a safe route and click **Monitor**.
5. If the interface exposes only stereo to the app, select **Automatic** input and output **1 + 2**. Check that **Monitor** changes to **Stop** and stays there. Stop monitoring and select an unavailable pair. Verify that monitoring stays off and the message identifies the affected input or output.

## Render audio examples

The renderer uses the same prerequisites as the DSP tests. It needs no plug-in SDKs.

```sh
cmake -S . -B build/audition -DCMAKE_BUILD_TYPE=Release -DSOFTLOTUS_BUILD_PLUGIN=OFF -DSOFTLOTUS_BUILD_AUDITION=ON
cmake --build build/audition --config Release --target softlotus-audition
```

Multi-configuration generators such as Visual Studio place the executable under `Release/`, for example `build/audition/Release/softlotus-audition.exe`.

To hear a synthesized arpeggio at 76 BPM, render dry and processed WAVs with the first factory preset, Soft Lotus. The preset index starts at 0. The argument `preset` keeps that preset's Reverb Mix.

```sh
build/audition/softlotus-audition 76 0 preset build/audition/dry.wav build/audition/soft-lotus.wav
```

For the [included dry guitar](audio/dry.mp3), decode the MP3 with FFmpeg and use 68 BPM for the synced echoes. The guitar plays at its recorded speed.

```sh
ffmpeg -i docs/audio/dry.mp3 -ar 48000 -ac 2 -f s16le build/audition/guitar.s16le
build/audition/softlotus-audition 68 0 preset build/audition/guitar-dry.wav build/audition/guitar-soft-lotus.wav \
  --reference-pcm build/audition/guitar.s16le
```

You can supply your own recording with `--reference-pcm`. Use up to 20 seconds of raw 48 kHz stereo PCM with interleaved signed 16-bit little-endian samples. The [historical reference recording](sound-design.md#historical-reference-recordings) is external and optional.

For either input, the renderer allows at least six seconds for the tail. Longer Decay settings extend that time to the next whole second. Add `--no-symphonic` to bypass Symphonic.

### Refresh the listening examples

Install FFmpeg with the libmp3lame encoder and build the audition renderer above. Place the [three reference WAVs](audio/README.md) in `build/audition/guitars/` with the indicated filenames.

```sh
python3 tools/audition/render_samples.py build/audition/softlotus-audition build/audition/guitars
```

The script verifies the source hashes and checks that every preset receives the same input for each performance. It keeps factory settings and applies a constant playback gain per clip. It targets −20 LUFS, lowering the whole set if any clip needs more peak headroom. It checks integrated loudness and true peak after MP3 encoding. The [listening table](audio/README.md) links all 21 clips. The renderer also assembles `soft-lotus-guitar-demo.mp3` from the original WAVs with the same gains. It leaves half a second between dry and processed takes and one second between pairs. Use the printed start times to update the [README](../README.md#listen) if a recording changes. Check the attack and the end of each tail.

---

VST is a registered trademark of Steinberg Media Technologies GmbH.
