# Configuration

Dumper-7 has two kinds of settings:

- **Runtime settings**, read from `Dumper-7.ini` when the dumper starts. No rebuild needed.
- **Compile-time settings**, in [`Dumper/Settings.h`](../Dumper/Settings.h). Change them and rebuild the DLL.

## Dumper-7.ini

The dumper reads the first file it finds:

1. `Dumper-7.ini` next to the executable the dumper is injected into: a per-game profile. For most Unreal Engine games, this is `<Game>\Binaries\Win64\`, next to `<Game>-Win64-Shipping.exe`, not the launcher in the game's root folder.
2. `C:\Dumper-7\Dumper-7.ini`: a global profile.

The *Config* section of the console shows which file was used, or that none was found.

Profiles do not merge: when a per-game file exists, the global file is ignored, and any key missing from the file used keeps its built-in default. All keys belong to the `[Settings]` section.

| Key | Default | Description |
| --- | --- | --- |
| `SDKGenerationPath` | `C:/Dumper-7` | Output folder. A relative path starts from the folder of the game's executable. The folder is created if missing. Do not use quotes. |
| `SDKNamespaceName` | `SDK` | Namespace of the generated C++ SDK. |
| `SleepTimeout` | `0` | Delay before a normal dump starts. Values under `1000` are seconds, others milliseconds. |
| `DumpKey` | `0` | [Virtual-key code](https://learn.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes) that starts a normal dump. With `SleepTimeout` also set, whichever comes first starts the dump. |
| `MultiCapture` | `2` | `2`: ask at startup. `1`: always use [multi-capture](usage.md#multi-capture). `0`: never; `SleepTimeout` and `DumpKey` apply. |
| `CaptureKey` | `0x76` (F7) | Multi-capture: captures the current game state. Also answers *yes* to the startup question, which captures the current game state right away. |
| `GenerateKey` | `0x77` (F8) | Multi-capture: generates the SDK from all captures. Also answers *no* to the startup question. |
| `LogFilePath` | empty | Also writes the output to this file. A relative path starts from the folder of the game's executable. The file starts with the lines printed before the ini was read. |
| `ShouldAutoUnload` | `0` | Non-zero: unload the dumper after generation instead of waiting for F6. |
| `ExecuteSDKTestScript` | `0` | Non-zero: compile-test the generated SDK after generation (requires Python, MSVC and Clang). |

Integer values accept decimal or hexadecimal with a `0x` prefix.

### Example

```ini
[Settings]
SDKGenerationPath=./SDK
SDKNamespaceName=MyGame
MultiCapture=0
DumpKey=0x77
SleepTimeout=30
LogFilePath=C:/Dumper-7/last-run.log
```

With this file next to the game's executable, the dump starts after 30 seconds or on F8, whichever comes first, and the SDK is written to an `SDK` folder next to the executable.

## Compile-time settings

[`Dumper/Settings.h`](../Dumper/Settings.h) documents every option next to its declaration. The most useful ones:

| Setting | Effect |
| --- | --- |
| `General::DefaultModuleName` | Module that contains the engine, when it is a DLL rather than the main executable. |
| `Generator::bCreateUniqueBackups` | Keeps every previous output folder with a timestamp suffix instead of a single `_OLD` copy. |
| `CppGenerator::XORString`, `XORStringInclude` | Wraps every string of the SDK in your string-encryption macro, such as `xorstr_`. |
| `CppGenerator::PrecompiledHeaderFileName` | Includes your precompiled header first in the SDK's `.cpp` files. |
| `CppGenerator::GetImageBaseFuncBody`, `CallGameFunction` | Customizes how the SDK finds the game's image base and calls game functions. |
| `CppGenerator::bForceNoGWorldInSDK` | `UWorld::GetWorld()` gets the world through `UEngine`. Use it when the GWorld offset is wrong. |
| `CppGenerator::bAddManualOverrideOptions` | Adds `InitManually()` functions to the SDK, to set GObjects and names addresses yourself. |
| `EngineCore::bEnableEncryptedObjectPropertySupport` | Support for games that use encrypted object pointers (`TEncryptedObjectProperty`). |
| `MappingGenerator::CompressionMethod` | Compression of the `.usmap` file (Zstandard by default). |
| `Debug::bGenerateAssertionFile`, `bGenerateInlineAssertionsFor...` | `static_assert`s on struct sizes and member offsets, in `Assertions.inl` or inline. |

Do not change the `Settings::Internal` values: the dumper detects them from the game.
