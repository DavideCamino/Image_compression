# Windows x64 single-EXE build

This builds a local proof, **not an artifact cleared for redistribution**. The only runtime artifact is `image-compression.exe`. It should need only the Windows components already present in the target OS: no Qt DLLs or plugin directory, VC++ Redistributable install, Rust runtime, codec pack, or external utilities. Do not use `windeployqt` to paper over a missing dependency.

## Build on Windows x64

- Use Visual Studio 2022 or Build Tools 2022 with **Desktop development with C++**, the MSVC v143 x64 tools, and a Windows 10/11 SDK. Start the **x64 Native Tools Command Prompt for VS 2022**, then run `powershell.exe -NoProfile` to inherit that toolchain environment.
- Put CMake/CTest (use CMake 3.28–3.31 for this Qt pin), Ninja, and Rust/Cargo (stable `x86_64-pc-windows-msvc`, honoring any repository toolchain pin) on `PATH`. Use a clean build machine or shell without third-party CMake toolchain overlays such as vcpkg. Internet access may be needed on the build host for the Qt archive and locked Cargo dependencies, not on the runtime VM.
- Review the Qt terms below, then run from the repository root. Choose a short, writable, **not yet existing** work path, preferably outside the checkout. The build takes several GB; use another fresh directory for a fresh proof.

```powershell
.\packaging\windows\Build-Prototype.ps1 -WorkDir C:\w\ic-proof -AcceptQtOpenSourceTerms
```

The script verifies the SHA-256 of the official [Qt 6.8.3 `qtbase` source ZIP](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.zip.mirrorlist), builds Release Qt with `-static -static-runtime`, and configures the app against that install with `-DIMAGE_COMPRESSION_STANDALONE=ON`. The root CMake build selects the static Windows platform plugin and enforces the static MSVC and Rust CRT settings; the wrapper does not replace those checks. After CTest passes, the script copies just the executable to `C:\w\ic-proof\prototype\image-compression.exe`. Keep the toolchain versions (including MSVC, SDK, CMake, Ninja, and Rust), source revision, Qt archive hash and build/test logs with validation results.

## Validate the actual executable

1. Optionally, in the build shell run `dumpbin /headers C:\w\ic-proof\prototype\image-compression.exe` and `dumpbin /imports C:\w\ic-proof\prototype\image-compression.exe`. Verify machine `8664 (x64)` and review normal and delay-load imports. Windows system DLLs/API sets are expected; Qt (`Qt6*.dll`, `qwindows.dll`), redistributable runtime DLLs (`VCRUNTIME*.dll`, `MSVCP*.dll`), and third-party DLLs are failures. This inspection does not prove that run-time plugin loading works.
2. Restore a pristine Windows x64 desktop VM on the intended Windows version, with no developer tools, Qt, separately installed VC++ Redistributables, or codec packs. Copy **only** `image-compression.exe` to an otherwise empty folder. Disconnect the VM from the network and launch from Explorer as a standard user, without Qt environment overrides or a developer `PATH`.
3. Confirm the window opens without missing-DLL or platform-plugin errors, with **1 MB** selected. Copy the fixtures from `crates/core/tests/fixtures` separately as test inputs. Try Add and drag-and-drop, remove a selected row, and convert at least one PNG and the animated WebP. Confirm that the warning precedes the destination picker, canceled saves can be retried, and the resulting JPEGs are under `Compress`. Record the OS build, EXE SHA-256 and results. A developer-machine CTest pass alone does not satisfy the clean-VM exit check.

## Qt terms and release gate

The script uses Qt's open-source configure mode. `-AcceptQtOpenSourceTerms` acknowledges the terms for building this local prototype; it neither grants redistribution clearance nor chooses a license for this app. Qt components have their own licensing; review the [Qt 6.8 license documentation](https://doc.qt.io/qt-6.8/licensing.html), the source archive, and the licenses for the actual linked components, including the Windows platform plugin, Qt-bundled third-party code and Rust crates/codecs.

Before sharing or shipping builds, approve and document a route: a Qt commercial license covering static redistribution and its conditions (use properly licensed inputs and build mode), a compatible GPL route, or LGPLv3 only if all applicable obligations can be met. In particular, have static-link compliance reviewed: notices and license texts, corresponding Qt source (including modifications) or a permitted source offer, and a way for recipients to relink the application with modified Qt (e.g. suitable application object files/source and build materials). Allow use of the relinked build, including any required installation information, and do not prohibit reverse engineering for debugging such modifications. The single EXE requirement is about runtime delivery, not permission to omit compliance materials. **Do not redistribute the prototype until the route, application license and all required materials have been approved.**
