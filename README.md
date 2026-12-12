# Image Compression

A Rust + Qt desktop app for batch image compression. The [Rust conversion core](crates/core/src/lib.rs) converts individual images, and the [batch core](crates/core/src/batch.rs) stages, retries, and saves results without overwriting existing files. Run `cargo test --locked -p image-compression-core` to exercise both on image fixtures. **The window is still the Phase 1 packaging prototype; it does not convert images yet.** Its **Check destination access…** button tests the native directory chooser and write access to a `Compress` subdirectory. Use an empty test directory; the check leaves the subdirectory in place, but removes its temporary probe file.

See [implementation.md](implementation.md) for the full specification and plan.

## Build and test locally

Use an x86-64 Linux toolchain (GNU) or an x64 MSVC developer environment on Windows. Install Rust 1.88 or newer, CMake 3.24 or newer, Ninja, and Qt 6.8 or newer with Widgets. If CMake cannot find Qt, pass `-DCMAKE_PREFIX_PATH=<Qt install prefix>`; for a shared Qt build on Windows, also put Qt's `bin` directory on `PATH` when running the app or tests.

```sh
cargo fmt --all -- --check
cargo clippy --locked --workspace --all-targets -- -D warnings
cargo test --locked --workspace
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure --no-tests=error
```

Launch `build/image-compression` on Linux or `build/image-compression.exe` on Windows. A window should show **Default target from Rust: 1000000 bytes**. The CTest smoke test opens the minimal window and checks the Rust bridge; it does not exercise the native chooser.

## Packaging prototypes

- [Windows x86-64 single executable](packaging/windows/README.md): build with static Qt and MSVC runtime, then test the executable alone on a clean Windows x64 VM. Read the licensing notes before attempting redistribution.
- [Linux x86-64 Flatpak](packaging/flatpak/README.md): prepare the vendored Cargo build inputs, build in the KDE SDK, then test the installed app’s directory picker and write access through the desktop portal.

**Phase 1 verification:** Native Linux tests passed, and the Phase 1 x86-64 Flatpak built offline in the KDE SDK, installed, and passed its Qt-to-Rust smoke test. The interactive Flatpak directory-picker and write check, and the standalone executable launch on a clean Windows x64 VM, are still pending.
