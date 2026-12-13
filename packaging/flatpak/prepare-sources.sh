#!/bin/sh
# Stage the current workspace and vendor its locked dependencies before building.
set -eu

package_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$package_dir/../.." && pwd)
if [ ! -f "$root/Cargo.lock" ]; then
    printf '%s\n' 'Missing workspace Cargo.lock; obtain the Phase 1 lockfile before vendoring.' >&2
    exit 1
fi

staging=$(mktemp -d "$package_dir/.build-input.XXXXXX")
trap 'rm -rf -- "$staging"' EXIT
trap 'exit 1' HUP INT TERM

cp -R -- "$root/CMakeLists.txt" "$root/Cargo.toml" "$root/Cargo.lock" "$root/LICENSE" \
    "$root/app" "$root/cmake" "$root/crates" "$root/xtask" "$staging/"
(
    cd -- "$staging"
    # Cargo prints a portable source replacement when run beside the vendor directory.
    mkdir -p .cargo
    cargo vendor --locked --versioned-dirs vendor > .cargo/config.toml
)

rm -rf -- "$package_dir/.build-input"
mv -- "$staging" "$package_dir/.build-input"
printf 'Prepared %s\n' "$package_dir/.build-input"
