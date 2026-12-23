#!/bin/bash
# Builds crimson_gpu.dll and its shaders for Windows from WSL and puts them into the given folder, next to a program.
#   crimson/gpu/build.sh trials/geometry/out
# Needs on Windows: Vulkan SDK 1.4.357 or newer, CMake, Python, Visual Studio Build Tools.
set -euo pipefail
to="$(realpath -m "${1:?which folder?}")"
cd "$(dirname "$0")"
ps() { powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "$1" | tr -d '\r'; }
# MSBuild does not work on WSL paths, so everything is built on the Windows side. One folder per checkout: lanes build at once.
here="$(pwd | sha256sum | cut -c1-8)"
work_win="$(cd /mnt/c && ps '$env:LOCALAPPDATA')\\crimson-gpu\\$here"
work="$(wslpath "$work_win")"
stamp="$(cat ./* | sha256sum)"
if [ "$(cat "$work/stamp" 2>/dev/null)" != "$stamp" ]; then
    mkdir -p "$work/source"
    cp ./* "$work/source/"
    (cd "$work" && ps "
        \$env:VULKAN_SDK = [Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine')
        \$env:Path = \"\$env:VULKAN_SDK\\Bin;\$env:Path\"
        cmake -S source -B build -G 'Visual Studio 17 2022' -A x64 | Select-Object -Last 3
        if (\$LASTEXITCODE -ne 0) { exit 1 }
        cmake --build build --config Release --parallel 8
        exit \$LASTEXITCODE")
    echo "$stamp" > "$work/stamp"
fi
mkdir -p "$to"
cp -r "$work/build/dist/crimson_gpu.dll" "$work/build/dist/shaders" "$to/"
