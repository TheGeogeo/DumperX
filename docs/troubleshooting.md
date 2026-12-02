# Troubleshooting

DumperX finds everything it needs at runtime. When a game is unusual (custom engine changes, encryption, obfuscation), a search can fail or return a wrong value. The console names the failing step, and the summary at the end repeats every warning and error.

Only override a value when the dumper does not find it, or finds a wrong one.

## Overriding offsets

Overrides are code changes in `Generator::InitEngineCore()`, in [`Generator.cpp`](../Dumper/Generator/Private/Generators/Generator.cpp), where each one is already written, commented out, above the automatic call it **replaces**. Uncomment the override and comment out that call: the automatic call would otherwise overwrite the value, and later steps depend on earlier ones. Offsets are relative to the base address of the game's module.

### GObjects

Symptom: `GObjects couldn't be found, please overwrite the offset in Generator.cpp.` The dumper then closes the game after 10 seconds.

```cpp
// Replaces: ObjectArray::Init();
ObjectArray::Init(/*GObjectsOffset*/ 0x8A1C2B0, /*ElementsPerChunk*/ 0x10000); // UE4.20 and later (chunked array)
ObjectArray::Init(/*GObjectsOffset*/ 0x8A1C2B0);                              // UE4.11 to UE4.19 (fixed array)
```

If the game encrypts the object pointers of GObjects, register a decryption function before `ObjectArray::Init`. Only use types that exist in the SDK, such as `uint8` and `uint64`:

```cpp
InitObjectArrayDecryption([](void* ObjPtr) -> uint8* { return reinterpret_cast<uint8*>(uint64(ObjPtr) ^ 0x8375); });
```

If the offset is right but the array has a non-standard layout, add the layout to the lists at the top of [`ObjectArray.cpp`](../Dumper/Engine/Private/Unreal/ObjectArray.cpp): `FFixedUObjectArrayLayouts` up to UE4.19, `FChunkedFixedUObjectArrayLayouts` from UE4.20.

```cpp
FChunkedFixedUObjectArrayLayout // Default UE4.20 and later
{
    .ObjectsOffset = 0x00,
    .MaxElementsOffset = 0x10,
    .NumElementsOffset = 0x14,
    .MaxChunksOffset = 0x18,
    .NumChunksOffset = 0x1C,
}
```

### Names

Symptom: `Could not find GNames!`, or names in the output are empty or garbled.

By default, names are read through the engine's `FName::AppendString` function. If that function is wrong, read them from the GNames table instead, or give the offset yourself:

```cpp
// Replaces: CALL_PLATFORM_SPECIFIC_FUNCTION(FName::Init);
FName::Init_Windows(/*bForceGNames*/ true);

FName::Init(/*Offset*/ 0x1A2B3C0, FName::EOffsetOverrideType::AppendString);
FName::Init(/*Offset*/ 0x1A2B3C0, FName::EOffsetOverrideType::ToString);
FName::Init(/*Offset*/ 0x8A0F000, FName::EOffsetOverrideType::GNames, /*bIsNamePool*/ true); // FNamePool (UE4.23+) or TNameEntryArray
```

### ProcessEvent

Symptom: `Couldn't find ProcessEvent!`. The SDK cannot call game functions without it.

```cpp
// Replaces: CALL_PLATFORM_SPECIFIC_FUNCTION(Off::InSDK::ProcessEvent::InitPE);
Off::InSDK::ProcessEvent::InitPE(/*VTableIndex*/ 0x4D);
```

### GWorld

Symptom: `GWorld was not found!`, or `UWorld::GetWorld()` returns a wrong world in your project. Set `CppGenerator::bForceNoGWorldInSDK` in [`Settings.h`](../Dumper/Settings.h): the SDK then gets the world through `UEngine`.

## Warnings worth knowing

| Message | Meaning |
| --- | --- |
| `Defaulting to offset: 0x...` | An offset was not found; the usual engine value is used. Check the generated types that use it. |
| `Property class '...' has the cast flags ... (modified engine), its kind is taken from its name.` | The game's engine moved the type flags of a property kind. The dumper corrects them; no action needed. |
| `FFieldClass::SuperClass could not be verified, ...` | Property kinds added in UE5 are identified without their parent classes. Usually harmless. |

## Dump warnings and errors

A dump reads the live game for a short time, and the game can free objects meanwhile. The dumper reports it instead of crashing the game.

| Message | Meaning and action |
| --- | --- |
| `N captured objects are incomplete (N still loading, N freed during the capture): their types may be incomplete in the SDK. Dump again once the game is stable.` | Some objects were still loading or were freed while the dumper copied them. Dump again, with the game on a map or the main menu and not in a loading screen or a map transition. |
| `N object(s) could not be read and are missing from GObjects-Dump.txt: the game freed them during the dump.` | The listing lacks these objects. The SDK is not affected. Dump again once the game is stable if you need the full listing. |
| `N object(s) could not be read and are missing from GObjects-Dump-WithProperties.txt: the game freed them during the dump.` | The same, for the listing with properties. |
| `The dump stopped on ...: the output of this run is incomplete. Dump again once the game is stable; if it happens again, report it with this log.` | A memory fault (for example `an access violation reading 0x... at <module>+0x...`) or a C++ exception (`the error "..."`, `an unknown C++ exception`) stopped the dump. The game keeps running and no success line is printed. Dump again once the game is stable. If it happens again, [report it](#reporting-issues) with the log: the module and offset tell whether the fault is in DumperX or in game code. |

## The game crashes during the dump

1. Set `LogFilePath` in [`DumperX.ini`](configuration.md): the log keeps every line up to the crash.
2. Build the `Debug | x64` configuration.
3. Start the game, attach the Visual Studio debugger to it, then inject the Debug DLL.
4. When the exception breaks, note the exception, the call stack and the last console lines.

## SDK compilation errors

First check every step of [Using the SDK](using-the-sdk.md). Then:

1. In the *Error List*, select **Build Only**, not *Build + IntelliSense*: IntelliSense often reports false errors.
2. Look at the **first** error in the *Output* window, not the Error List, and at the code it points to. Later errors are often consequences of the first one.
3. A failing `static_assert` on a size or offset means a generated type does not match the game. Report it with the struct name and both values.

## Reporting issues

Open an issue describing the problem in detail, with:

- The game, its engine version, and the dumper commit you built.
- The full console output or log file.
- For a crash: screenshots of the exception and of the call stack (Debug build).
- For an SDK compilation error: screenshots of the first error in the *Output* window and of the code location. If you fixed it, include the fix. If not, upload the entire generated folder, not only `CppSDK`.

If your own DLL crashes, first make sure that the error comes from the generated SDK and not from your code.
