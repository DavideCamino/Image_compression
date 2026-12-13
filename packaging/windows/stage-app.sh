#!/usr/bin/env bash
# Stage the app and its PE import dependencies from the build environment.
set -euo pipefail
export LC_ALL=C

if [[ ${MSYSTEM:-} != UCRT64 || ${MINGW_PREFIX:-} != /ucrt64 || $# != 2 ]]; then
    echo 'Usage (from MSYS2 UCRT64): bash packaging/windows/stage-app.sh <image-compression.exe> <new-stage-directory>' >&2
    exit 2
fi

repo_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
exe=$(cygpath -u "$1")
stage=$(cygpath -u "$2")
system32=$(cygpath -u "${SYSTEMROOT:?SYSTEMROOT is required}")/System32
plugins=$(cygpath -u "$(qtpaths6 --query QT_INSTALL_PLUGINS | tr -d '\r')")
[[ -f $exe && -d $system32 ]] || { echo 'Missing app executable or Windows System32 directory.' >&2; exit 1; }

# Refuse to reuse a stage so stale DLLs cannot sneak into a new package.
mkdir -- "$stage"
cp -- "$exe" "$stage/image-compression.exe"
cp -- "$repo_root/LICENSE" "$stage/LICENSE.txt"
plugin_files=(platforms/qwindows.dll styles/qmodernwindowsstyle.dll tls/qschannelbackend.dll)
queue=("$stage/image-compression.exe")
for plugin in "${plugin_files[@]}"; do
    mkdir -p -- "$stage/plugins/${plugin%/*}"
    cp -- "$plugins/$plugin" "$stage/plugins/$plugin"
    queue+=("$stage/plugins/$plugin")
done
printf '[Paths]\nPrefix=.\nPlugins=plugins\n' > "$stage/qt.conf"

# Follow imports from both the app and the selected plugins. Do not copy Windows
# system DLLs, and fail if an import cannot be resolved from these two locations.
for ((i = 0; i < ${#queue[@]}; i++)); do
    image=${queue[i]}
    imports=$(objdump -p -- "$image" | awk '/DLL Name:/ {sub(/\r$/, ""); print $3}')
    [[ -n $imports ]] || { echo "No PE imports found: $image" >&2; exit 1; }
    while IFS= read -r dll; do
        if [[ ! $dll =~ ^[[:alnum:]_.+-]+\.[dD][lL][lL]$ ]]; then
            echo "Unexpected PE import name: $dll" >&2
            exit 1
        fi
        case ${dll,,} in
            api-ms-win-*|ext-ms-win-*) continue ;; # Windows API sets
            msys-2.0.dll|cygwin1.dll) echo "Non-native dependency: $dll" >&2; exit 1 ;;
        esac
        if [[ -f $stage/$dll || -f $system32/$dll ]]; then
            continue
        elif [[ -f $MINGW_PREFIX/bin/$dll ]]; then
            cp -- "$MINGW_PREFIX/bin/$dll" "$stage/$dll"
            queue+=("$stage/$dll")
        else
            echo "Unresolved dependency $dll (imported by $image)" >&2
            exit 1
        fi
    done <<< "$imports"
done

printf 'Staged %s binaries in %s\n' "${#queue[@]}" "$stage"
