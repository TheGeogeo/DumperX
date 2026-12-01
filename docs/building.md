# Building

DumperX is a Windows DLL. Build it in the **Release | x64** configuration unless you are debugging the dumper itself.

DumperX supports x64 games only. 32-bit (x86) compatibility was removed because it was too heavy to maintain and new games no longer use it. A 32-bit build stops with a compile-time error.

## Requirements

- Windows, x64.
- Visual Studio 2026 with the **Desktop development with C++** workload (platform toolset `v145`). The project compiles as C++23.

## Visual Studio (reference build)

1. Open `DumperX.sln`.
2. Select the `Release` configuration and the `x64` platform.
3. Build the `DumperX` project.

The DLL is written to `x64\Release\DumperX.dll`.

### Command line

From a *Developer Command Prompt for VS*:

```bat
msbuild Dumper\Dumper.vcxproj /p:Configuration=Release /p:Platform=x64
```

Built this way, the DLL is written to `Dumper\x64\Release\DumperX.dll`.

### Debug build

Use the `Debug | x64` configuration to investigate a crash of the dumper: attach the Visual Studio debugger to the game, then inject the Debug DLL. See [Troubleshooting](troubleshooting.md#the-game-crashes-during-the-dump).

## CMake and Xmake

`CMakeLists.txt` (with `CMakePresets.json`) and `xmake.lua` are provided as alternatives. They can lag behind the Visual Studio project, which is the reference build. Both compile as C++23; CMake 3.20 or later is required.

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
