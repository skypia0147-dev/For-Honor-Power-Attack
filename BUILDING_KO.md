# For Honor Power Attack 빌드

[English](BUILDING.md)

## 준비물

- Windows, Visual Studio 2026(MSVC, C++23)과 C++ 데스크톱 워크로드
- CMake 3.20 이상
- [vcpkg](https://github.com/microsoft/vcpkg)(매니페스트 모드, 의존성은 `vcpkg.json`)
- Git(CMake가 CommonLibSSE-NG를 받아 옴)

CommonLibSSE-NG는 이 저장소에 들어 있지 않습니다. `cmake/CommonLibSSE.cmake`가
[alandtse 포크](https://github.com/alandtse/CommonLibVR)의 고정 커밋을 받아 함께 빌드합니다.

## 빌드

```
cmake -B build -G "Visual Studio 18 2026" -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg 루트>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release --target ForHonorPowerAttack
```

결과물은 `build/Release/ForHonorPowerAttack.dll`입니다. `dist/SKSE/Plugins/ForHonorPowerAttack.ini`와 함께
`Data/SKSE/Plugins/`에 넣습니다.

빌드할 때마다 모드 폴더로 DLL을 복사하려면 `-DFHPA_DEPLOY_DIR=<모드 폴더>`로 구성합니다.
INI는 그 자리에 없을 때만 복사합니다.
