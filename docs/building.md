# Building

Dumper-7 is a Windows DLL. Build it in the **Release | x64** configuration unless you are debugging the dumper itself, or the game is a 32-bit executable (`Win32` platform).

## Requirements

- Windows, x64.
- Visual Studio 2026 with the **Desktop development with C++** workload (platform toolset `v145`). The project compiles as C++23.

## Visual Studio (reference build)

The solution is the build used by the CI.

1. Open `Dumper-7.sln`.
2. Select the `Release` configuration and the `x64` platform.
3. Build the `Dumper-7` project.

The DLL is written to `x64\Release\Dumper-7.dll`.

### Command line

From a *Developer Command Prompt for VS*:

```bat
msbuild Dumper\Dumper.vcxproj /p:Configuration=Release /p:Platform=x64
```

Built this way, the DLL is written to `Dumper\x64\Release\Dumper-7.dll`.

### Debug build

Use the `Debug | x64` configuration to investigate a crash of the dumper: attach the Visual Studio debugger to the game, then inject the Debug DLL. See [Troubleshooting](troubleshooting.md#the-game-crashes-during-the-dump).

## CMake and Xmake

`CMakeLists.txt` (with `CMakePresets.json`) and `xmake.lua` are provided as alternatives. They are not built by the CI, so they can lag behind the Visual Studio project. Both compile as C++23; CMake 3.20 or later is required.

### CMake

```bat
cmake --preset vs2022
cmake --build --preset vs2022-Release
```

Presets exist for `clang`, `vs2022`, `vs2019` and `vs2017`, each with a `-Release` and a `-Debug` build preset. Output goes to `out/build/<preset>/`.

In Visual Studio, *File > Open > Folder* detects the presets. In VS Code, use the [CMake Tools](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cmake-tools) extension.

### Xmake

```bash
xmake f -p windows -a x64 -m release
xmake build
```

Output goes to `Bin/Release/` (or `Bin/Debug/` with `-m debug`). To generate a Visual Studio project: `xmake project -k vsxmake2022 -m "debug;release"`.

Xmake support was contributed by [Omega172](https://github.com/Omega172).

## Continuous integration

| Workflow | Trigger | Result |
| --- | --- | --- |
| [`build.yml`](../.github/workflows/build.yml) | Push to `main`, `v*` tags | Builds Release x64 and uploads the `Dumper-7_x64-Release` artifact (DLL and PDB). |
| [`pr-build.yml`](../.github/workflows/pr-build.yml) | Pull requests to `main` | Compile-only check. |
