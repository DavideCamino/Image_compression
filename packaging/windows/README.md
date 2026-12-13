# Windows x64 installer and portable ZIP

The Inno Setup installer runs per user without administrator access and bundles the required Qt and MinGW DLLs and Qt plugins. It adds a Start menu shortcut, an optional desktop shortcut, and an uninstaller. End users do not install MSYS2, Qt, Rust or compiler tools.

## Build and stage the app

Follow the [Windows build setup](../../README.md#build-and-test-locally), then run from the repository root in the same shell:

```sh
export CMAKE_PREFIX_PATH="$(cygpath -m "$MINGW_PREFIX")"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure --no-tests=error
bash packaging/windows/stage-app.sh build/image-compression.exe build/installer-stage
```

Use a fresh build directory if it was configured with a different toolchain. Choose a new staging directory each time. The script copies the Windows platform and style plugins and follows PE imports from the EXE, plugins and their DLLs. It fails on unresolved imports and does not copy Windows system DLLs. Image previews and conversion use Rust codecs, so Qt image-format plugins are not needed. Import scanning does not prove that the Qt plugins load; test the actual bundle.

## Compile the installer

Install [Inno Setup](https://jrsoftware.org/isinfo.php) 6.3 or newer on the build machine. In PowerShell, from the repository root, set `$iscc` to the actual compiler path and use the version you are packaging:

```powershell
$iscc = 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
$version = '1.5.0'
$stage = (Resolve-Path .\build\installer-stage).Path
$output = (New-Item -ItemType Directory -Force .\build\installer-output).FullName
& $iscc "/DStageDir=$stage" "/DAppVersion=$version" "/O$output" .\packaging\windows\ImageCompression.iss
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup compilation failed.' }
```

The result is `build/installer-output/ImageCompression-Setup-<version>-x64.exe`. For an optional portable ZIP, archive the **contents** of the same staged directory (not just the app EXE).

## Validate before release

1. Test the staged app on the build machine with MSYS2 and Qt off `PATH`, no `QT_*` overrides, and a working directory outside the stage.
2. Restore a clean Windows x64 VM (Windows 10 22H2 or a supported Windows 11 release). Copy only the installer, disconnect networking, and install as a standard user. Launch from the Start menu; test preview, drag-and-drop, a mixed conversion batch, Unicode filenames, and cancellation/retry of the destination picker.
3. Uninstall through Windows Settings. Check that the app and shortcuts are removed and that original images and saved JPEGs remain untouched. If shipping a ZIP, also extract and launch it separately without running the installer.
4. Review the licensing of the staged Qt, runtime DLLs and Rust crates, including transitive dependencies. Before redistribution, document the approved license route and include the required notices, license texts and corresponding source or source information, as applicable, under `licenses/` in the stage. Dynamic linking alone does not clear an artifact for redistribution. Do not upload a local proof build as a release.

The [Build Windows Installer workflow](../../.github/workflows/windows-installer.yml) produces both the setup EXE and `ImageCompression-Portable-<version>-x64.zip` from the same staged files, including `packaging/windows/licenses/` if present. Extract the entire ZIP and run `image-compression.exe`; no installation is needed. CI smoke-tests the extracted app with the build tools off `PATH`. Both files are downloadable from successful runs. Pushing a matching version tag runs the release workflow, which publishes both Windows files and the Flatpak together. Clean-VM testing is still required; an Actions smoke test alone is not release validation.
