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

Use the MSYS2-packaged Rust toolchain (`rustc -vV` should report `x86_64-pc-windows-gnu`); it is not pinned by `rust-toolchain.toml`. If a build directory was configured with a different toolchain, use a fresh CMake build directory and Cargo target directory. On either platform, if CMake cannot find Qt, set `CMAKE_PREFIX_PATH` to the Qt installation prefix.

```sh
cargo run                         # build and launch the desktop app
cargo xtask run                    # same, using the explicit workspace task
cargo xtask build                  # build without launching
cargo xtask run -- --smoke-test    # launch and exit automatically
```

The `xtask` uses CMake and Ninja. It writes the executable to `target/xtask/desktop/bin/` by default (or under `CARGO_TARGET_DIR` if set). This is a local development build, not a Flatpak or Windows installer. Plain `cargo build` still only builds the Rust workspace.

### Run the tests

The direct CMake build below also needs Qt Test (included in the MSYS2 `qt6-base` package). On Windows, use the same shell so the Qt DLLs are on `PATH`.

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

## Language

Choose **Settings → Language → English** or **Italiano**, then select **Restart Now** to apply the change or **Later** to keep working. Finish any active batch and save prepared JPEGs before restarting. Dialogs provided by the operating system follow its language, and low-level diagnostic details can remain in English. Custom size entry still uses a decimal point (for example `1.5`).

## Updates

On Windows and Linux, **Settings → Automatically check for updates** controls the background GitHub release check at startup. It is on by default and checks at most once per day after a successful check. **Settings → Check for Updates…** works even when automatic checks are off. Image conversion and saving do not need a connection.

On Linux, the notification links to the release downloads; it does not install anything. On Windows, **Install Update** downloads the official release installer if it has a SHA-256 digest, verifies the download, and opens the normal installer after you confirm. Save any prepared JPEGs first. An unsigned installer may still show a Windows security warning.

## License

Image Compression is licensed under the [GNU General Public License, version 3](LICENSE) (`GPL-3.0-only`). Bundled third-party components have their own licenses.

## Packaging

- [Windows x86-64 installer](packaging/windows/README.md): stage the app and its DLLs, then compile an Inno Setup installer. Clean-VM and redistribution checks are still required.
- [Linux x86-64 Flatpak](packaging/flatpak/README.md): prepare the vendored Cargo build inputs, build in the KDE SDK, then test the installed app’s directory picker and write access through the desktop portal.

**Verification:** The Phase 4 desktop workflow passed the automated Qt tests on native Linux. The earlier Phase 1 Flatpak smoke test does not verify the current desktop workflow. The interactive installed-Flatpak portal check and clean Windows x64 VM check remain release-validation steps.

## GitHub Actions

| Workflow | Trigger | Result |
|---|---|---|
| [Test](.github/workflows/test.yml) | Push, manual, published release | Runs Rust and Qt checks on Linux x86-64 and Windows x64. Does not produce a release binary. |
| [Build Linux Flatpak](.github/workflows/flatpak.yml) | Manual, called by Publish Release | Builds and smoke-tests `ImageCompression-x86_64.flatpak`. |
| [Build Windows Installer](.github/workflows/windows-installer.yml) | Manual, called by Publish Release | Builds the Inno Setup installer and smoke-tests `ImageCompression-Portable-<version>-x64.zip`, which bundles the app, DLLs and plugins. |
| [Publish Release](.github/workflows/release.yml) | Version tag push | Builds both packages and publishes the GitHub Release with all three binaries. |

To trigger a workflow manually, open **Actions**, select the workflow, and click **Run workflow**. The workflow must exist on the default branch. Manual runs never modify a release. Published-release runs build the tagged commit.

Successful packaging builds retain downloadable Actions artifacts. To publish a release, complete the redistribution checks, commit and push the workspace version bump (including `Cargo.lock`), then push a matching tag. For example, for workspace version `1.0.0`:

```sh
git tag -a v1.0.0 -m "Release 1.0.0"
git push origin v1.0.0
```

Do not create a second release manually: the workflow publishes one after both packaging builds succeed and all three binaries are present. The Flatpak is not published to Flathub.
