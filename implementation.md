# Image Compression: specification and implementation plan

## Purpose and scope

A local desktop app for turning a batch of PNG, JPEG, WebP and TIFF files into `.jpg` files. “Size” means the length of the finished file in bytes, metadata included—not pixel dimensions, RAM usage, or a total budget shared by the batch. One target applies independently to every image. The goal is to meet it without sacrificing resolution unnecessarily, **not** to discard photos when the target is impossible.

Release targets: a Windows x86-64 **Inno Setup installer** and a Linux x86-64 Flatpak. On Windows, the single downloadable `.exe` is the installer, not a statically linked application. It installs the app alongside its runtime DLLs and Qt plugins. A portable ZIP of the same files is optional. No macOS or ARM build in the first release. Conversion must not require network access, a system codec pack, FFmpeg or another external program.

## Typical use case and UI behavior

1. Open the app. Click **Add** to pick multiple images or drop files into the window. Select one or more list entries and click **Remove** to exclude them; this never deletes source files. Convert processes all remaining entries, not just the highlighted rows.
2. Select **100 KB**, **250 KB**, **500 KB**, **1 MB** (default), **2 MB**, or a custom positive size in KB or MB. Use decimal units: 1 KB = 1,000 bytes; 1 MB = 1,000,000 bytes. Reject invalid or overflowing values before starting.
3. Click **Convert**. Show per-file progress or status while preparing the JPEGs. A bad input must not stop the rest of the batch.
4. If there are conversion notices, show **one warning dialog with an OK button** before asking for a destination. List affected files and reasons, including oversize results, omitted frames/pages and files that produced no JPEG. Skip this warning for a clean batch.
5. If any JPEG is ready, automatically open a directory picker. Choosing `Photos` saves under `Photos/Compress/`, creating or reusing the folder. Canceling writes nothing to the destination and leaves a **Save** action available without reconversion. If no JPEG was produced, retain the failed rows; there is nothing to save.
6. Save each prepared JPEG, including warned oversized results. Use the source stem plus `.jpg`; on collision try `name (2).jpg`, `name (3).jpg`, etc. Never overwrite an original, a previous result, or another item in this batch. Report write failures separately because they are only known after the picker closes.
7. After saving, ask whether to clear **only rows actually saved**. **Yes** removes those rows, including saved oversized files; **No** leaves them visible. Failed or unsaved entries remain. Neither choice deletes any photo on disk.

## Conversion rules

| Input or condition | Required result |
|---|---|
| Valid JPEG already at or below target | Stage an exact byte-for-byte copy. Keep metadata, including EXIF/GPS, and avoid another lossy encode. A `.jpg` extension alone is not proof of valid input. |
| Other supported input, or JPEG over target | Decode and produce a new JPEG even if a non-JPEG source is already under target. Apply camera orientation to pixels before encoding, composite transparency onto white, and omit EXIF (including GPS). |
| Animated WebP / multipage TIFF | Use only the first rendered frame / first page; report omitted content in the combined warning. |
| First encode exceeds target | Keep pixel dimensions and lower JPEG quality to a reasonable floor first. Then shrink proportionally if needed. Never upscale. Compare the actual bytes of each candidate to the target; equality fits. |
| No candidate fits | Keep the smallest valid JPEG produced, warn with the target and resulting size, and still offer it for saving. If no valid JPEG exists, warn and skip only that file. |

**Initial tuning choice, not a user requirement:** try quality 90 down to 60 in steps of 5 at original resolution. If none fit, reduce the longest edge in bounded steps (for example to 80% of its prior length), recompute the other edge from the original aspect ratio, clamp both to at least one pixel and retry. Always make progress down to 1×1 if needed. Resize from the oriented source rather than repeatedly decoding lossy candidates. Keep the best fitting candidate at the first fitting resolution, or the smallest attempted output for the oversize fallback. Tune these constants against fixtures without changing the order of priorities.

## Architecture and main dependencies

| Component | Choice and responsibility |
|---|---|
| UI | **Qt 6 Widgets** (`Core`, `Gui`, `Widgets`) with a thin C++ shell: list/model with stable row IDs, drop handling, size controls, progress, warnings and native file dialogs. Widgets avoids a QML deployment layer for this small desktop UI. |
| Core and bridge | **Rust stable**, Cargo workspace with a Qt-free core crate and a small `staticlib` bridge using [`cxx`](https://cxx.rs/) / `cxx-build`. CMake builds the Qt executable and links the Rust library and generated bridge. Exchange typed per-file outcomes and opaque staging IDs, not widget pointers or full pixel buffers. Preserve native Unicode paths on both targets. |
| Codecs | [`image`](https://docs.rs/image/) with explicit `png`, `jpeg`, `webp`, `tiff` features for in-process decoding, orientation transforms, resizing, compositing and quality-controlled JPEG encoding. Use [`jpeg-decoder`](https://docs.rs/jpeg-decoder/) for input validation because it requires the JPEG end marker, [`image-webp`](https://docs.rs/image-webp/) for first-frame decoding and frame count, and [`tiff`](https://docs.rs/tiff/) for page inspection. Verify format-specific behavior with fixtures. |
| Batch and storage | A Qt worker object on a `QThread` calls Rust jobs one file at a time; queued Qt signals carry outcomes to the GUI thread. Serial processing bounds simultaneous decoded buffers. Rust `std::fs` and [`tempfile`](https://docs.rs/tempfile/) manage private staging and no-clobber publication; `thiserror` supplies typed errors that map to actionable row messages. |
| Build and test | Cargo with committed lockfile, CMake, Qt Test/CTest for UI state transitions. Native Windows and Linux CI; `flatpak-builder` for Linux releases. Build tools are not runtime dependencies. |

**Batch lifecycle:** queued → converting → staged (within target or oversized) / conversion failed → saved / save failed. Store notices separately from state: a first-frame notice can accompany a successful save. Stage results in a private temporary directory, not beside the originals. Enforce decoder dimension/allocation limits and handle malformed input, low disk space and permission errors per file. On save, write a temporary file in `Compress` and publish with no-replace semantics; retry the next suffix on collision rather than trusting a prior existence check. Retain staged data after a canceled or failed save; clean it when rows are discarded or the session ends. Retry only unsaved items so successful saves are not duplicated.

## Windows migration plan

**Status:** This plan replaces the static MSVC/Qt single-EXE requirement. The UCRT64 Release build, locked Rust tests, Qt workflow tests and Cargo launcher smoke test passed locally on Windows x64 with GCC 16.2.0, Rust 1.100.1, Qt 6.12.1, CMake 4.5.1 and Ninja 1.13.2. The Windows UCRT64 push workflow passed on GitHub. The [installer recipe](packaging/windows/INSTALLER.md) is in place, and the staged app passed a smoke test with MSYS2 off `PATH`. Compiling the installer and validating install/uninstall on a clean Windows VM remain pending. Keep the existing MSVC build path until the replacement is validated. Do not change the Linux build or conversion behavior.

1. **Set up locally first.** Use the MSYS2 **UCRT64** shell and `pacman` to install MinGW-w64 GCC/G++, native CMake, Ninja, shared Qt 6.8+ Widgets and Qt Test, and Rust/Cargo. Verify the Rust version against `rust-toolchain.toml` and check that `x86_64-pc-windows-gnu`, the C++ compiler and the linker use compatible UCRT64 libraries. Record the working package versions and commands. Do not mix MSVC, Git Bash or MSYS runtime libraries into the native build.
2. **Build and test before changing CI.** Add a MinGW branch to `CMakeLists.txt` for the GNU Rust target, `libimage_compression_bridge.a` and required Windows system libraries. Keep the Rust `cxx` bridge static and Qt dynamic. Verify generated headers, `cargo run` and DLL discovery. Run formatting, Clippy, locked workspace tests, a Release build with Qt Test/CTest and the launcher smoke test. Exercise the desktop workflow locally, including paths with spaces and Unicode.
3. **Stage and package.** Collect the Release executable, Qt DLLs, `platforms/qwindows.dll`, other required Qt plugins and all non-system runtime dependencies, including those of the plugins. Check the staged directory without the development toolchain on `PATH`. Review redistribution terms for Qt, compiler runtimes, codecs and other dependencies; include required notices, licenses and source information. Use the Inno Setup command-line compiler to produce `ImageCompression-Setup-<version>-x64.exe` with shortcuts and an uninstaller. Optionally create `ImageCompression-Portable-<version>-x64.zip` from the same directory without recompiling.
4. **Validate on clean Windows x64.** Install, launch from a shortcut, convert and save a mixed batch offline, then uninstall. Require no separately installed MSYS2, Qt, Rust or compiler. Verify that uninstalling preserves originals and saved photos. If shipping the ZIP, extract and test it separately without running the installer.
5. **Build release packages on GitHub Actions.** The Windows push job uses `msys2/setup-msys2` with package caching and runs both Qt tests from a single CMake build. The Windows packaging job uses UCRT64 and Inno Setup instead of the legacy static Qt build. Run the workflow manually to validate the installer before shipping. Both packaging workflows retain downloadable build artifacts when redistribution is approved and also attach them to the published release when triggered by that release.

## Linux deployment

Pin a supported KDE Flatpak runtime/SDK providing Qt; bundle application-specific dependencies and vendor Cargo sources for offline build steps. Use native dialogs through desktop portals and test write access to the selected directory and its `Compress` child without broad home-directory access. Flatpak manages its declared runtime; the user need not install system Qt or codecs.

## Phase 2 conversion interface and limits

`image_compression_core::convert` accepts the bytes of one input and a positive `SizeTarget`. It returns JPEG bytes and saveable notices, or a conversion error with no output. It does not read or write files. The size parser accepts decimal KB/MB values that resolve to an exact positive byte count, without floats. The codec inputs are bounded at 128 MiB compressed, 16,384 pixels per edge and 64 million pixels total, with a 512 MiB decoder allocation limit where supported. These limits are implementation safeguards, not size-target presets or an overall process memory guarantee.

## Phase 3 batch interface

`Batch` owns the input list, stable row IDs and private, on-disk staging. A caller can convert all pending rows or convert one row at a time to report progress. After conversion, `conversion_warnings()` groups each notice or conversion failure with its row. `has_pending_saves()` indicates whether there is anything to publish. A canceled directory picker does not call `save`; staged files remain ready. Repeating conversion at the same target reuses staged bytes, while explicitly converting at a new target replaces unsaved staged results. Saved rows are not retried.

`save` streams staged files into a temporary file in the chosen `Compress` directory before committing each unique name with no-replace semantics. Destination setup errors affect all pending rows; individual write errors leave other rows eligible to finish. Both keep failed rows staged for retry. Removing rows drops their temporary files, and `clear_saved()` only removes saved rows from the batch, leaving all originals and published files untouched.

## Phase 4 desktop integration

The Qt window owns the list, preview, size controls and dialogs. A horizontal splitter lets the user adjust the widths of the left list and right preview. The original source preview follows the most recently selected row that is still selected, and clears when the selection is empty. The worker thread owns the Rust batch for its entire lifetime and reports progress, row snapshots and bounded thumbnails back to the UI thread. Preview uses the conversion decoders off the UI thread and discards results for obsolete selections. Selecting rows affects only Preview and Remove; Convert handles pending rows regardless of selection. Save uses the staged JPEGs even if the size control was edited after conversion. Qt workflow tests drive the window with simulated dialog responses; package-specific native chooser checks are documented separately.

## Phased implementation plan

Build commands and package acceptance checklists are linked from [README.md](README.md).

| Phase | Deliverable | Exit check |
|---|---|---|
| 1. Toolchain and packaging proof | Create Cargo/CMake skeleton and minimal Qt window calling Rust. Pin compatible dependencies; document Qt licensing route and release build inputs. Prototype both package formats early. | The installed app opens and calls Rust in a clean Windows x86-64 VM using only bundled and system libraries; Flatpak launches and can pick a directory and create a child on Linux x86-64. |
| 2. Conversion core | Implement byte-target parsing, input validation, first-frame/page handling, normalization, JPEG pass-through and bounded quality/resize search. | Fixture tests cover all four formats, exact-limit byte identity, EXIF removal/orientation, transparency, omitted content, corrupt input and a deliberately impossible target that returns a valid oversized JPEG. |
| 3. Batch and safe saving | Implement staging, per-row outcomes, aggregate notices, unique names, retry and cleanup independently of the UI. | Temporary-directory tests cover duplicate stems, existing `Compress`, source inside destination, cancellation with no destination writes, partial failures and retry without re-encoding or overwriting. |
| 4. Desktop workflow | Wire Add/drop, multi-remove, presets/custom input, worker progress, combined warning, directory picker, Save retry and clear prompt. | Walk through the seven use-case steps on both platforms. Mixed batches show one warning before the picker; clean batches skip it. The window remains responsive; clearing removes only saved entries. |
| 5. Release validation | Build production artifacts, include required notices, record reproducible build instructions and verify on clean targets. | Run core/UI tests and repeat a mixed-format batch from each packaged app, including drag-and-drop, Unicode names and canceled saves. Confirm Windows installation and removal, portable ZIP launch if offered, Flatpak portal access, and conversion with no external codec tools or network. |
