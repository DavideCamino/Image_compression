# Image Compression

A local Rust + Qt desktop app that converts batches of PNG, JPEG, WebP and TIFF images to JPEG under a per-image size target. It does not modify the source files or overwrite existing outputs.

Select an image to preview its original on the right. With multiple selected rows, the preview follows the most recently selected one. Drag the divider to adjust the preview and list widths.

See [implementation.md](implementation.md) for the full specification and plan.

## Build and test locally

Use an x86-64 Linux toolchain (GNU) or a VS 2022 x64 developer prompt on Windows. Install Rust 1.88 or newer, CMake 3.24 or newer, Ninja, and Qt 6.8 or newer with Widgets. If you use `rustup`, it automatically selects the Rust version in `rust-toolchain.toml`. If CMake cannot find Qt, set the `CMAKE_PREFIX_PATH` environment variable to the Qt installation prefix.

```sh
cargo run                         # build and launch the desktop app
cargo xtask run                    # same, using the explicit workspace task
cargo xtask build                  # build without launching
cargo xtask run -- --smoke-test    # launch and exit automatically
```

The `xtask` uses CMake and Ninja. It writes the executable to `target/xtask/desktop/bin/` by default (or under `CARGO_TARGET_DIR` if set). This is a local development build, not a Flatpak or standalone Windows release. Plain `cargo build` still only builds the Rust workspace.

### Run the tests

The direct CMake build below also needs Qt Test. For a direct shared Qt build on Windows, put Qt's `bin` directory on `PATH` when running the app or tests.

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

- [Windows x86-64 single executable](packaging/windows/README.md): build with static Qt and MSVC runtime, then test the executable alone on a clean Windows x64 VM. Read the licensing notes before attempting redistribution.
- [Linux x86-64 Flatpak](packaging/flatpak/README.md): prepare the vendored Cargo build inputs, build in the KDE SDK, then test the installed app’s directory picker and write access through the desktop portal.

**Verification:** The Phase 4 desktop workflow passed the automated Qt tests on native Linux. The earlier Phase 1 Flatpak smoke test does not verify the current desktop workflow. The interactive installed-Flatpak portal check and clean Windows x64 VM check remain release-validation steps.

## GitHub Actions

| Workflow | Trigger | Result |
|---|---|---|
| [Test](.github/workflows/test.yml) | Every push | Rust formatting, Clippy, Rust tests, and CMake/CTest on Linux x86-64 and Windows x64. |
| [Build Linux Flatpak](.github/workflows/flatpak.yml) | Published GitHub release | Builds and smoke-tests `ImageCompression-x86_64.flatpak` for the release commit. |
| [Build Windows EXE](.github/workflows/windows-exe.yml) | Published GitHub release | Builds static Qt, runs CTest, and produces a single `image-compression.exe` for the release commit. |

Both release workflows build regardless of upload settings. After the redistribution requirements in the packaging guides are satisfied, set the repository Actions variable `RELEASE_BINARY_UPLOAD_APPROVED` to `true` under **Settings → Secrets and variables → Actions → Variables** to retain downloadable binaries. The binaries appear under **Artifacts** on the corresponding workflow runs; they are not attached to the GitHub release or published to Flathub.
