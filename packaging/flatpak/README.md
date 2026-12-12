# Image Compression Flatpak

This builds a local Linux **x86-64** package, not a Flathub submission. The app ID is `io.github.imagecompression.ImageCompression`. The package uses the KDE Qt 6.11 runtime and SDK (`org.kde.Platform//6.11`, `org.kde.Sdk//6.11`). This KDE SDK is based on Freedesktop 25.08, which selects `org.freedesktop.Sdk.Extension.rust-stable//25.08`; only the build uses the SDK and Rust extension. These are branch pins (receiving runtime updates within the branch), not immutable commit pins.

## Prepare and build

Use an x86-64 Linux desktop with Flatpak, `flatpak-builder`, a host Cargo for vendoring and the host `xdg-desktop-portal` with a working FileChooser backend. Run the following from the repository root after the workspace `Cargo.lock` exists. The first step can download substantial SDK/runtime data; skip it for refs already installed.

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user --arch=x86_64 flathub \
  org.kde.Platform//6.11 org.kde.Sdk//6.11 org.freedesktop.Sdk.Extension.rust-stable//25.08

# Online source preparation (or use an already populated local Cargo cache).
./packaging/flatpak/prepare-sources.sh

# From here on, build inputs are local. Do not pass --install-deps-from.
pkg=packaging/flatpak
id=io.github.imagecompression.ImageCompression
work="$pkg/.flatpak-work"
mkdir -p "$work"
flatpak-builder --user --arch=x86_64 --disable-download --force-clean \
  --state-dir="$work/state" --repo="$work/repo" \
  "$work/build" "$pkg/$id.json"

flatpak build-bundle --arch=x86_64 \
  --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
  "$work/repo" "$work/ImageCompression-x86_64.flatpak" "$id"
flatpak install --user "$work/ImageCompression-x86_64.flatpak"
```

`prepare-sources.sh` snapshots the current root CMake project and Cargo workspace, including `Cargo.lock`, under `packaging/flatpak/.build-input/`. It runs `cargo vendor --locked --versioned-dirs vendor` there and saves Cargo's source-replacement config to `.cargo/config.toml` **inside that snapshot**, leaving the workspace's configuration untouched. Rerun after changing workspace source or the lockfile. To build on an offline machine, transfer the packaging directory including that ignored snapshot after provisioning its SDK/runtime. The build sandbox is not given network access and sets `CARGO_NET_OFFLINE=true` for CMake's `cargo --locked` invocation. CMake manages the Cargo target directory and installs `image-compression` in `/app/bin`; Flatpak adds desktop integration and runs the app's offscreen Qt-to-Rust smoke test after installation into the build tree.

## Verify the installed sandbox

```sh
id=io.github.imagecompression.ImageCompression
flatpak info --user --show-permissions "$id"
flatpak run --env=QT_QPA_PLATFORM=offscreen "$id" --smoke-test
flatpak run "$id"
```

1. Confirm the window opens with **1 MB** selected. Click **Add** and select `alpha.png` and `two-frames.webp` from `crates/core/tests/fixtures` on the **host**. This checks that the installed app can read portal-granted inputs.
2. Make an empty host destination outside the app's private data, e.g. `mktemp -d "$HOME/image-compression-portal.XXXXXX"`. Click **Convert** and verify that the first-frame warning appears before the native destination picker. Cancel the picker and confirm the test directory is still empty.
3. Click **Save…**, choose the test directory, and check that `Compress/alpha.jpg` and `Compress/two-frames.jpg` exist and open. Choose to clear the saved rows and confirm the files remain. Run a second batch to the same location and check that the new filenames have numbered suffixes and the first results are unchanged.

The manifest forces Qt's `xdgdesktopportal` platform theme so the native directory chooser goes through the FileChooser portal. Directory selection requires FileChooser version 3 or newer on the host. The manifest requests Wayland, fallback X11 and IPC for X11; it does not request host/home files, network, devices or broad D-Bus access. Do not add a filesystem override to make the smoke test pass. If the picker is missing or writing fails, check the desktop's FileChooser/Documents portal and backend (`journalctl --user -u xdg-desktop-portal`); confirm the app was launched as an installed Flatpak without user overrides.

Optional static checks, without fetching runtimes:

```sh
pkg=packaging/flatpak
id=io.github.imagecompression.ImageCompression
python3 -m json.tool "$pkg/$id.json" >/dev/null
sh -n "$pkg/prepare-sources.sh"
desktop-file-validate "$pkg/$id.desktop"
appstreamcli validate --no-net "$pkg/$id.metainfo.xml"
xmllint --noout "$pkg/$id.svg"
```

## Release follow-up

The package uses the KDE runtime's dynamically linked Qt (rather than distributing a separate static Qt build). Before public release, confirm the applicable Qt licensing route, provide the application and bundled dependency notices, and add the confirmed project license and release information to AppStream.
