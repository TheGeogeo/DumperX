# Usage

## Running a dump

1. [Build](building.md) `DumperX.dll`.
2. Start the game and wait until it reaches a state where the types you need are loaded, usually the main menu or a map.
3. Inject the DLL into the game process with a DLL injector.
4. A console window opens. By default, the dumper asks which mode to use:
   - **F8**: normal dump, right away.
   - **F7**: [multi-capture](#multi-capture), starting with a capture of the current game state.
5. When generation ends, the SDK is in `C:\DumperX\<GameVersion>-<GameName>\`. See [Output files](output.md).
6. Press **F6** to unload the dumper.

Set `MultiCapture=0` in [`DumperX.ini`](configuration.md) to skip the question and always run a normal dump. With `SleepTimeout` or `DumpKey` set, a normal dump waits for the delay or the key, so you can inject early and start the dump later.

## Keys

| Key | When | Action |
| --- | --- | --- |
| `DumpKey` (none by default) | Before a normal dump | Starts the dump. |
| F7 (`CaptureKey`) | Startup question, then multi-capture | Chooses multi-capture and captures the current game state, then captures each new game state. |
| F8 (`GenerateKey`) | Startup question, then multi-capture | Chooses a normal dump, then generates the SDK from all captures. |
| F6 | After generation | Unloads the dumper. |

Keys are read globally, so they work whether the game window has the focus or not.

## Normal dump

A normal dump copies the reflection data of the game into the dumper's memory first, then generates the SDK from the copies, so the game can change while the SDK is written. Only the engine search, the copy, the game name and version, and the object listings (`GObjects-Dump.txt` and `GObjects-Dump-WithProperties.txt`) read the live game.

Run it when the game is stable, not during a loading screen or a map transition: an object the game frees during the dump cannot be read. The dump then reacts in one of three ways:

- An object freed during the copy, or still loading, is copied incomplete. The dump warns and goes on; the types of these objects may be incomplete in the SDK. Dump again once the game is stable.
- An object freed while an object listing is written is left out of that listing. The dump warns with the number of missing objects and goes on.
- Any other failure stops the dump with an error. The output of this run is incomplete, and the game keeps running. Dump again once the game is stable.

Each message is explained in [Troubleshooting](troubleshooting.md#dump-warnings-and-errors).

## Multi-capture

Many Blueprint classes exist in memory only while the map that uses them is loaded, so a single dump misses them. Multi-capture combines several game states into one SDK:

1. Press **F7** in each game state you want in the SDK: main menu, each map, and so on. Choosing multi-capture with F7 at the startup question already captures the current state. Each capture copies the reflection data loaded at that moment (classes, structs, enums, functions, properties) into the dumper's memory, and prints how many new objects it found.
2. Press **F8** once to generate the SDK from all captures together.

Things to know:

- Nothing is written to the game's memory.
- An object is captured once, identified by its path name. An object that was still loading during a capture, or whose copy misses data that the game freed during the capture, is completed by a later capture.
- Capture when the game is stable, not during a loading screen or a map transition. The console reports the objects a capture could not copy completely, and warns when generation starts if some are still incomplete; capture again once the game is stable to complete them.
- Captured objects keep their index from the game, so a single capture produces the same SDK as a normal dump.
- The game must still be running when you press F8: the game name and version are read from the live game.
- Generation runs only once per injection. Unload with F6 to start over.
- Editor-only metadata (`Metadata.json`) is not captured.

## Console and log file

Every message goes through one logger. The console groups lines by phase (GObjects, Names, Offsets, ProcessEvent, ..., SDK), times each generation step, and ends with a summary of the run's warnings and errors, if there were any.

Set `LogFilePath` in `DumperX.ini` to also write the output to a file. The file is flushed after every line, so it is complete even if the game crashes during the dump. Attach it when you [report an issue](troubleshooting.md#reporting-issues).
