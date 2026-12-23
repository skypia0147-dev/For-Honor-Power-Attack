# Building For Honor Power Attack

[한국어](BUILDING_KO.md)

## Requirements

- Windows, Visual Studio 2026 (MSVC, C++23) with the C++ desktop workload
- CMake 3.20 or newer
- [vcpkg](https://github.com/microsoft/vcpkg) (manifest mode; the dependencies are in `vcpkg.json`)
- Git (CMake fetches CommonLibSSE-NG)

CommonLibSSE-NG is not part of this repository. `cmake/CommonLibSSE.cmake` fetches the
[alandtse fork](https://github.com/alandtse/CommonLibVR) at a pinned commit and builds it with the project.

## Build

```
cmake -B build -G "Visual Studio 18 2026" -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg root>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release --target ForHonorPowerAttack
```

The plugin is `build/Release/ForHonorPowerAttack.dll`. It goes to `Data/SKSE/Plugins/` with
`dist/SKSE/Plugins/ForHonorPowerAttack.ini`.

To copy the DLL into a mod folder after each build, configure with
`-DFHPA_DEPLOY_DIR=<mod folder>`. The INI is copied only when it is not there yet.
