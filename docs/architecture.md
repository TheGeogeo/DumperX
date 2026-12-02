# Architecture

This page gives contributors a map of the code. It describes how a dump flows through the project, not every class.

## Overview

DumperX runs inside the game process. It reads the engine's reflection system directly from memory: every `UObject` is listed in the global object array (GObjects), and the `UClass`, `UStruct`, `UEnum`, `UFunction` and property objects describe every type of the game. The dumper first finds the engine structures and the offsets of their members, then analyzes the types, and finally writes them out in several formats.

```mermaid
flowchart LR
    A[DllMain] --> B[Logger and<br>DumperX.ini]
    B --> C{Mode}
    C -- normal --> D[Engine core<br>+ one capture]
    C -- multi-capture --> E[Engine core<br>+ captures]
    D --> F[Analysis]
    E --> F
    F --> G[Generators]
    G --> H[(Output folder)]
```

## Repository layout

```text
Dumper/
├── main.cpp            Entry point: startup, mode selection, generation, unload
├── Settings.h/.cpp     Compile-time settings, DumperX.ini loading, detected engine settings
├── Platform/           OS and CPU specific code (Windows, x64 only)
├── Engine/             Reading the engine
│   ├── OffsetFinder/   Finding member offsets and engine functions
│   └── Unreal/         Wrappers over engine types, GObjects, names, snapshots
├── Generator/          Turning engine types into files
│   ├── Managers/       Analysis shared by all generators
│   ├── Wrappers/       Uniform view over engine types and predefined types
│   └── Generators/     One class per output format
└── Utils/              Logger, JSON, Zstandard, UTF conversion, Dumpspace writer
```

## Pipeline

### 1. Startup

[`main.cpp`](../Dumper/main.cpp) starts a thread from `DllMain`. The thread opens the logger, loads [`DumperX.ini`](configuration.md), and chooses a normal dump or a multi-capture.

### 2. Engine core

`Generator::InitEngineCore()` in [`Generator.cpp`](../Dumper/Generator/Private/Generators/Generator.cpp) runs these steps in order, each depending on the previous ones:

| Step | Code | How |
| --- | --- | --- |
| GObjects | `ObjectArray::Init` | Scans the module's data sections for a structure that matches a known object-array layout. |
| Names | `FName::Init` | Finds `FName::AppendString` from known string references and code patterns, with GNames (`FNamePool` or `TNameEntryArray`) and `ToString` as fallbacks. |
| Offsets | `Off::Init` | Finds each member offset by looking for values known in advance in well-known objects (for example the number of values of a known enum), or for valid pointers shared by several objects. |
| ProcessEvent | `Off::InSDK::ProcessEvent::InitPE` | Searches the `UObject` vtable for the function that handles `UFunction` calls. |
| GWorld, FindFunctionChecked, FText | `Off::InSDK::*` | Values used by the generated SDK. |
| Engine settings | `Settings::Init*Settings` | Detects version-dependent layouts: large world coordinates, weak pointer tag, property kinds added in UE5, ... |

The results land in the `Off::` namespace ([`Offsets.h`](../Dumper/Engine/Public/OffsetFinder/Offsets.h)) and in `Settings::Internal`. From then on, the wrappers of [`UnrealObjects.h`](../Dumper/Engine/Public/Unreal/UnrealObjects.h) (`UEObject`, `UEClass`, `UEStruct`, `UEProperty`, ...) read game memory through these offsets, and most of the code works through them.

[`Platform/`](../Dumper/Platform) provides the memory primitives: module and section lookup, pattern and string-reference scans, pointer validation, vtable iteration. Platform-specific functions are called through `CALL_PLATFORM_SPECIFIC_FUNCTION`, which selects the `_Windows` variant.

### 3. Analysis

`Generator::InitInternal()` runs on the copies of the capture (see [Capture](#capture)) and builds the information that every generator shares:

| Manager | Role |
| --- | --- |
| `PackageManager` | Groups types by package, tracks dependencies between packages, and resolves cyclic dependencies. |
| `StructManager` | Unique names, sizes, alignments and padding of structs and classes. |
| `EnumManager` | Unique enum names and value names, underlying types. |
| `MemberManager` | Member and function names, collisions with C++ keywords and with each other, predefined members. |

The [wrappers](../Dumper/Generator/Public/Wrappers) give generators one interface over both real engine types and the predefined types the SDK needs but the engine's reflection does not describe (such as `FField` and the `FProperty` classes).

### 4. Generation

The output folder and the GObjects dumps are prepared once, by `Generator::SetupDumperFolderAndDumpObjects()`: a normal dump calls it itself before the switch to the copies, multi-capture leaves it to the first `Generator::Generate<T>()`. Each `Generate<T>()` then runs one generator. A generator is a class with static members that satisfies the `GeneratorImplementation` concept in [`Generator.h`](../Dumper/Generator/Public/Generators/Generator.h): folder names, predefined members, and a `Generate()` function.

| Generator | Output |
| --- | --- |
| `CppGenerator` | C++ SDK |
| `MappingGenerator` | `.usmap` mappings |
| `IDAMappingGenerator` | IDA mappings |
| `DumpspaceGenerator` | Dumpspace JSON files |

To add an output format, write a class that satisfies the concept and call `Generator::Generate<YourGenerator>()` in `main.cpp`. See [Output files](output.md) for what each generator writes.

## Capture

[`Snapshot.cpp`](../Dumper/Engine/Private/Unreal/Snapshot.cpp) copies the reflection objects of the current game state into memory owned by the dumper, and rewrites the pointers inside each copy so that they point to other copies. `Snapshot::Activate()` makes `ObjectArray` iterate these copies instead of the game's GObjects. Because the copies have the same layout as the game's objects, the analysis and the generators run unchanged.

A normal dump takes one capture right after the engine core, writes the object listings from the live objects, activates the copies, then runs the analysis and the generators. Multi-capture takes a capture on each key press and activates the copies when the user asks for generation.

## Error boundary

`main.cpp` runs the whole dump inside one boundary on the dumper thread. A memory fault or an uncaught C++ exception on that thread stops the dump with an error and unwinds the stack, so files are closed and locks released, and the game keeps running. The `__try` helpers that read the game handle their own faults first.

## Logging

All output goes through [`Log`](../Dumper/Utils/Logging/Log.h): levels (info, success, warning, error, prompt), sections per phase, timed steps with a progress bar, an optional log file, and a final summary of warnings and errors. Lines written to `std::cerr` are captured as info lines.
