# Contributing to DumperX

Contributions are welcome: support for new engine versions or modified engines, better offset detection, new output formats, fixes and documentation.

## Scope

`main` is the generic dumper: every change must work for any Unreal Engine 4 or 5 game. A fix targets an engine version, an engine layout or a modified engine, never a named game.

- **Accepted**: generic mechanisms, including the [offset overrides](docs/troubleshooting.md#overriding-offsets). A new GObjects layout in `ObjectArray.cpp` is accepted when the pull request shows that a game that already worked still finds the same GObjects address; its comment describes the layout or the engine version.
- **Refused**: values that are valid for a single game or build (offsets, decryption keys, filled-in overrides) and workarounds for a named game. Keep those in your local build.

Name the games you tested in the pull request, not in the code.

## Before you start

- Open an issue before a large change, a new output format or a new third-party library.
- To report a bug, see [Reporting issues](docs/troubleshooting.md#reporting-issues).
- To build the dumper, see [Building](docs/building.md). The Visual Studio project is the reference build.
- Test only on games you are allowed to analyze. A project packaged from an Unreal Engine template is an easy test target.

## Making changes

[Architecture](docs/architecture.md) explains how the code is organized and how a dump flows through it.

- Follow the style of the file you edit, and do not reformat code you do not change.
- Print through `Log::` ([`Log.h`](Dumper/Utils/Logging/Log.h)), never through a new `std::cout` or `std::cerr`. Keep every existing message, add only useful ones, and do not slow the dump down.
- Keep the line endings of each file: the repository mixes CRLF and LF files, and `git diff --stat` must count only the lines you changed.
- Add every new source file to `Dumper/Dumper.vcxproj` and `Dumper/Dumper.vcxproj.filters`. CMake and Xmake find source files automatically (re-run the CMake configure step).
- Do not modify the third-party libraries listed in [Credits](docs/credits.md#third-party-code).
- Never submit Unreal Engine source code or code taken from a game.
- When a change affects usage, settings or output, update the matching page in [`docs/`](docs/README.md).

## Testing

There are no automated tests. Test in proportion to what you changed:

| Change | Minimum test |
| --- | --- |
| Documentation only | None. |
| `Generator/` | A dump of one game. |
| `Engine/`, `Platform/`, engine detection in `Settings.cpp` | Dumps of one UE4 game and one UE5 game. If the change depends on an engine version, test one game on each side of that version. |

To compare your build with the current one, stay in the same game session and game state:

1. Inject the current `DumperX.dll`, run a normal dump (F8), then unload it (F6).
2. Inject your build and run a normal dump again. The first [output folder](docs/output.md) is renamed `<folder>_OLD`.
3. Run `git diff --no-index --stat "<folder>_OLD" "<folder>"` and check that only the expected files changed.

Depending on the change, also check that:

- the generated SDK still compiles ([Using the SDK](docs/using-the-sdk.md)), if you changed the C++ generator;
- a multi-capture with a single capture produces the same SDK as a normal dump, if you changed `Snapshot` or `ObjectArray`;
- the `Generating SDK took` line is not slower, if you changed code that runs for every object, property or member.

## Pull requests

- Branch from `main`, and keep one topic per pull request.
- Pull requests are squash-merged: write the title as a [Conventional Commit](https://www.conventionalcommits.org) (`feat:`, `fix:`, `docs:`, `refactor:`, ...).
- In the description, give:
  - what the change does and why;
  - the games and engine versions you tested, and the result of the comparison above;
  - the console output before and after (`LogFilePath` in [Configuration](docs/configuration.md)), when the change affects it.

## License

DumperX has no license. By submitting a contribution, you agree that it is distributed as part of DumperX.
