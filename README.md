<div align="center">

<img src="docs/icon_ue_dumper.png" alt="Dumper-7 logo" width="160">

# Dumper-7

**Runtime SDK generator for Unreal Engine 4 and 5 games.**

[![Build](https://github.com/TheGeogeo/Dumper-7/actions/workflows/build.yml/badge.svg)](https://github.com/TheGeogeo/Dumper-7/actions/workflows/build.yml)
![Platform](https://img.shields.io/badge/platform-Windows-0078D6)
![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-4%20%7C%205-313131)
![C++](https://img.shields.io/badge/C%2B%2B-23-00599C)

[Usage](docs/usage.md) · [Configuration](docs/configuration.md) · [Output](docs/output.md) · [Using the SDK](docs/using-the-sdk.md) · [Troubleshooting](docs/troubleshooting.md)

</div>

---

Dumper-7 is a DLL that you inject into a running Unreal Engine game. It reads the engine's reflection data from memory (every class, struct, enum, function and property the game knows) and generates a C++ SDK that compiles, along with mapping files for other reverse-engineering tools.

No engine source, symbols or hard-coded offsets are needed: the dumper finds the engine structures and their offsets at runtime.

## Features

- **C++ SDK** with the exact sizes, alignments and member offsets of the game, and callable wrappers for the game's functions.
- **Automatic discovery** of GObjects, names, member offsets, `ProcessEvent` and `GWorld`, with [manual overrides](docs/troubleshooting.md#overriding-offsets) when a game needs them.
- **UE4 and UE5 support**, including FProperty-based engines, large world coordinates, case-preserving names, and engines modified by the game's developer.
- **Additional outputs**: `.usmap` mappings, IDA mappings, Dumpspace files and a full object dump.
- **Multi-capture**: combine several game states (main menu, each map) into one SDK, so that level-specific Blueprint classes are included.
- **Runtime configuration** with an optional `Dumper-7.ini`, per game or global.
- **Clear output**: console grouped by phase, optional log file, and a summary of warnings and errors.

## Quick start

1. [Build](docs/building.md) `Dumper-7.dll` in **Release | x64**, or download the `Dumper-7_x64-Release` artifact of the latest [CI run](https://github.com/TheGeogeo/Dumper-7/actions/workflows/build.yml).
2. Start the game and inject the DLL with a DLL injector.
3. In the console that opens, press **F8** for a normal dump, or **F7** for [multi-capture](docs/usage.md#multi-capture).
4. Find the SDK in `C:\Dumper-7\<GameVersion>-<GameName>\`.
5. Press **F6** to unload the dumper.

Then follow [Using the SDK](docs/using-the-sdk.md) to compile the SDK into your own project.

## Configuration

Settings can be changed without rebuilding through a `Dumper-7.ini` file, placed next to the executable you inject into (for most Unreal Engine games, in `Binaries\Win64\`) or in `C:\Dumper-7\`:

```ini
[Settings]
SDKGenerationPath=D:/Dumps
SDKNamespaceName=SDK
MultiCapture=0
SleepTimeout=30
```

See [Configuration](docs/configuration.md) for every key and for the compile-time options of `Settings.h`.

## Documentation

The [`docs`](docs/README.md) folder is the reference documentation:

| Page | Content |
| --- | --- |
| [Usage](docs/usage.md) | Running a dump, multi-capture, keys, console and log file. |
| [Configuration](docs/configuration.md) | `Dumper-7.ini` keys and compile-time settings. |
| [Output files](docs/output.md) | Layout of the output folder and purpose of each file. |
| [Using the SDK](docs/using-the-sdk.md) | Compiling and using the generated SDK in a DLL project. |
| [Troubleshooting](docs/troubleshooting.md) | Offset overrides, crashes, SDK compilation errors, reporting issues. |
| [Building](docs/building.md) | Visual Studio, CMake and Xmake builds, CI. |
| [Architecture](docs/architecture.md) | How the code is organized, for contributors. |

## Reporting issues

Open an issue with the game, its engine version, the full console output or log file, and the steps to reproduce. See [Reporting issues](docs/troubleshooting.md#reporting-issues) for what to attach for crashes and SDK compilation errors.

## Disclaimer

Dumper-7 reads and calls into the memory of the process it is injected into. Injecting it into an online game protected by an anti-cheat can violate the game's terms of service and get your account banned. Use it on games you are allowed to analyze.

## Credits

Based on the original [Dumper-7](https://github.com/Encryqed/Dumper-7) by Encryqed, and on the work of its contributors.
