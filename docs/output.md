# Output files

Each dump is written to `<SDKGenerationPath>\<GameVersion>-<GameName>\` (by default `C:\DumperX\...`). The game name and version come from `UKismetSystemLibrary::GetGameName` and `GetEngineVersion`.

If the folder already exists, it is renamed to `<folder>_OLD` first, replacing any previous `_OLD` backup. Set `Settings::Generator::bCreateUniqueBackups` to keep every backup with a timestamp suffix instead.

```text
<GameVersion>-<GameName>/
├── CppSDK/                         C++ SDK
│   ├── SDK.hpp
│   ├── SDK/
│   │   ├── Basic.hpp, Basic.cpp
│   │   └── <Package>_classes.hpp, _structs.hpp, _parameters.hpp, _functions.cpp
│   └── ...
├── Mappings/<Version>-<Game>.usmap
├── IDAMappings/<Version>-<Game>.idmap
├── Dumpspace/*.json
├── GObjects-Dump.txt
├── GObjects-Dump-WithProperties.txt
└── Metadata.json                   editor builds only
```

## CppSDK

A C++ SDK that compiles into your own DLL. See [Using the SDK](using-the-sdk.md).

| File | Content |
| --- | --- |
| `SDK.hpp` | Includes every package in dependency order. Convenient, but slow to compile. |
| `SDK/Basic.hpp`, `SDK/Basic.cpp` | Core types and helpers: `UObject` access, `FName`, `FString`, GObjects wrapper, `InSDKUtils`. Always add `Basic.cpp` to your project. |
| `SDK/<Package>_classes.hpp` | Classes of the package. |
| `SDK/<Package>_structs.hpp` | Structs and enums of the package. |
| `SDK/<Package>_parameters.hpp` | Parameter structs of the package's functions. |
| `SDK/<Package>_functions.cpp` | Function bodies. Add the file of each package whose functions you call. |
| `UnrealContainers.hpp` | `TArray`, `TMap`, `TSet`, `FString`, ... with iterators. |
| `UtfN.hpp` | UTF-8/16/32 conversion helpers. |
| `PropertyFixup.hpp`, `NameCollisions.inl` | Support files included by the SDK. |
| `Assertions.inl` | `static_assert`s on struct sizes, alignments and member offsets, grouped in macros. |

When packages have the same name, even with a different letter case, all but one get a numbered suffix in their file names, such as `SDK/<Package>_0_classes.hpp`.

Every generated type keeps the size, alignment and member offsets of the game, with explicit padding where the engine leaves gaps.

## Mappings

`<GameVersion>-<GameName>.usmap`: an Unreal mappings file (names, enums, and the property types of every struct and class), compressed with Zstandard. It is the format read by asset tools such as FModel and CUE4Parse to parse unversioned game assets.

## IDAMappings

`<GameVersion>-<GameName>.idmap`: a binary file with the game's types, vtables, global symbols and the native `exec` functions (names, offsets from the image base and C++ signatures), for annotating the game executable in IDA.

## Dumpspace

`OffsetsInfo.json`, `ClassesInfo.json`, `StructsInfo.json`, `FunctionsInfo.json` and `EnumsInfo.json`, in the format of [Dumpspace](https://dumpspace.spuckwaffel.com), an online SDK browser. `OffsetsInfo.json` also lists the offsets the dumper found (GObjects, GNames, AppendString or ToString, GWorld, ProcessEvent).

## Dumps and metadata

| File | Content |
| --- | --- |
| `GObjects-Dump.txt` | Every object: `[index] {address} FullName`. Useful to look up an object or class name. |
| `GObjects-Dump-WithProperties.txt` | The same, plus each property's offset, class and name. UE4.25 and later only. |
| `Metadata.json` | Editor-only property metadata. Written only for editor builds of a game. |

In a [normal dump](usage.md#normal-dump), the GObjects dumps list the live objects of the game, with their game addresses. In [multi-capture](usage.md#multi-capture) mode, they list the captured copies, and the addresses are those of the copies in the dumper's memory, not of the game's objects.
