# Working on Image Compression

This is a local Rust + Qt desktop app that converts batches of images to JPEG under a user-selected file-size target. Use [implementation.md](implementation.md) as the source of truth for requirements, workflow, architecture and the phased implementation plan.

## Engineering rules

- Keep codec, size-policy, staging and save logic in Rust, testable without Qt. The Qt shell owns widgets, native dialogs, and UI-thread updates; it must not block the event loop on conversion or saving.
- Keep processing in-process. Do not invoke FFmpeg, ImageMagick or other installed utilities; do not require a separate user-installed Qt or codec package. Target only Windows and Linux x86-64.
- Compare actual encoded bytes, not estimates or allocated disk blocks. An oversized but valid JPEG is a **saveable warning**; a file that cannot produce a JPEG is a **per-file failure**. Do not discard other results for either case.
- Never modify inputs, replace existing outputs, or write to the destination before it is chosen. Keep staged results available after a canceled picker. Clearing rows must never delete saved files.
- Add regression tests for observable changes, using small non-sensitive fixtures. Include error paths, exact byte limits, collisions and partial batches, not just successful conversion.
- Once the build exists, run `cargo fmt --all -- --check`, `cargo clippy --workspace --all-targets -- -D warnings`, `cargo test --workspace`, and the applicable CMake/CTest UI checks before reporting a phase complete. Report any platform or packaging checks not run.
- Keep phase exit checks and documentation in sync with delivered behavior. The Windows installer must bundle the required runtime DLLs and plugins. Do not change the compression fallback to make a test pass.
