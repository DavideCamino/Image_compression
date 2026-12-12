# Image Compression

A local Rust + Qt desktop app that converts batches of PNG, JPEG, WebP and TIFF images to JPEG under a per-image size target. It does not modify the source files or overwrite existing outputs.

Select an image to preview its original on the right. With multiple selected rows, the preview follows the most recently selected one. Drag the divider to adjust the preview and list widths.

See [implementation.md](implementation.md) for the full specification and plan.

## Build and test locally

On Linux x86-64, use a GNU toolchain with Rust 1.88+, CMake 3.24+, Ninja and Qt 6.8+ Widgets. Rustup selects the version in `rust-toolchain.toml`.

On Windows x64, open the **MSYS2 UCRT64** shell and install the matching native tools (after updating MSYS2 with `pacman -Syu`):

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base,rust}
export CMAKE_PREFIX_PATH="$(cygpath -m "$MINGW_PREFIX")"
```

Use the MSYS2-packaged Rust toolchain (`rustc -vV` should report `x86_64-pc-windows-gnu`); it is not pinned by `rust-toolchain.toml`. Do not mix in Git Bash, MSVC Qt or another MSYS2 environment. If switching toolchains, use a fresh CMake build directory and Cargo target directory. The existing VS 2022 x64 / MSVC Qt build remains available. On either platform, if CMake cannot find Qt, set `CMAKE_PREFIX_PATH` to the Qt installation prefix.

```sh
cargo run                         # build and launch the desktop app
cargo xtask run                    # same, using the explicit workspace task
cargo xtask build                  # build without launching
cargo xtask run -- --smoke-test    # launch and exit automatically
```

The `xtask` uses CMake and Ninja. It writes the executable to `target/xtask/desktop/bin/` by default (or under `CARGO_TARGET_DIR` if set). This is a local development build, not a Flatpak or standalone Windows release. Plain `cargo build` still only builds the Rust workspace.

### Run the tests

The direct CMake build below also needs Qt Test (included in the MSYS2 `qt6-base` package). On Windows, run from UCRT64 so its Qt DLLs are on `PATH`; for MSVC, add the matching Qt `bin` directory to `PATH`.

```sh
cargo fmt --all -- --check
cargo clippy --locked --workspace --all-targets -- -D warnings
cargo test --locked --workspace
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure --no-tests=error
```

To launch that direct CMake build, use `build/image-compression` on Linux or `build/image-compression.exe` on Windows. CTest runs a launch smoke test and exercises the Qt workflow with simulated dialog responses.

## Try a batch

1. Click **Add** or drop files into the window. Select unwanted rows and click **Remove selected** to exclude them from the batch.
2. Choose a target (default: **1 MB**) or enter a custom decimal size, then click **Convert**.
3. Acknowledge any warnings and choose a destination. JPEGs go into its `Compress` subfolder. If you cancel the picker, use **Save…** to reopen it without reconverting.
4. After saving, choose whether to clear saved rows. This never deletes files.

For a quick test, use `crates/core/tests/fixtures/alpha.png` and `two-frames.webp`, and select an empty destination directory. The animated WebP produces a first-frame warning; both outputs can be saved.

## Packaging

- [Windows x86-64 installer](packaging/windows/INSTALLER.md): stage the MSYS2 UCRT64 app and its DLLs, then compile an Inno Setup installer. Clean-VM and redistribution checks are still required.
- [Legacy Windows static prototype](packaging/windows/README.md): retained for reference; no longer used by GitHub Actions.
- [Linux x86-64 Flatpak](packaging/flatpak/README.md): prepare the vendored Cargo build inputs, build in the KDE SDK, then test the installed app’s directory picker and write access through the desktop portal.

**Verification:** The Phase 4 desktop workflow passed the automated Qt tests on native Linux. The earlier Phase 1 Flatpak smoke test does not verify the current desktop workflow. The interactive installed-Flatpak portal check and clean Windows x64 VM check remain release-validation steps.

## GitHub Actions

| Workflow | Trigger | Result |
|---|---|---|
| [Test](.github/workflows/test.yml) | Push, manual, published release | Runs Rust and Qt checks on Linux x86-64 and Windows x64 (MSYS2 UCRT64). Does not produce a release binary. |
| [Build Linux Flatpak](.github/workflows/flatpak.yml) | Manual, published release | Builds and smoke-tests `ImageCompression-x86_64.flatpak`. |
| [Build Windows Installer](.github/workflows/windows-exe.yml) | Manual, published release | Builds and tests the UCRT64 app, stages its DLLs, and compiles `ImageCompression-Setup-<version>-x64.exe` with Inno Setup. |

To trigger a workflow manually, open **Actions**, select the workflow, and click **Run workflow**. The workflow must exist on the default branch. Manual runs never modify a release. Published-release runs build the tagged commit.

Both packaging workflows build regardless of upload settings. After satisfying the redistribution requirements, set the repository Actions variable `RELEASE_BINARY_UPLOAD_APPROVED` to `true` under **Settings → Secrets and variables → Actions → Variables**. With approval, both manual and release-triggered builds retain Actions artifacts; release-triggered builds also attach the binaries to the release’s **Assets**. The Flatpak is not published to Flathub.
