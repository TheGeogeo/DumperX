# Credits

## Original project

DumperX is a fork of [Dumper-7](https://github.com/Encryqed/Dumper-7), the original dumper created by [Fischsalat](https://github.com/Fischsalat) & [Encryqed](https://github.com/Encryqed) and developed with the help of [its contributors](https://github.com/Encryqed/Dumper-7/graphs/contributors). The credit for the dumper itself goes to them.

DumperX is my own vision of this dumper, and it may evolve in directions that Fischsalat does not intend for Dumper-7. The two projects stay connected:

- Any contribution made to Dumper-7 can be brought into DumperX.
- Any improvement made in DumperX will gladly be shared with the original repository.

## Third-party code

DumperX includes the libraries below. Their full license texts are in [Third-party notices](third-party-notices.md), and the copyright and license notices inside their files must stay with them.

| Library | Used for | License | Location |
| --- | --- | --- | --- |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON output (Dumpspace, metadata) | [MIT](third-party-notices.md#nlohmannjson) | `Dumper/Utils/Json/json.hpp` |
| [Zstandard](https://github.com/facebook/zstd) | Compression of the `.usmap` mappings | [BSD](third-party-notices.md#zstandard-zstd) (dual BSD / GPLv2) | `Dumper/Utils/Compression/` |
| [LLVM](https://llvm.org) Unicode tables | Turning game names into valid C++ identifiers | [Apache 2.0 with LLVM Exceptions](third-party-notices.md#llvm-project-unicode-tables) | `Dumper/Utils/Encoding/UnicodeNames.h` |
| [UnrealContainers](https://github.com/Fischsalat/UnrealContainers) | Unreal Engine containers, also written into the generated SDK | [MIT](third-party-notices.md#unrealcontainers) | `Dumper/Engine/Public/Unreal/UnrealContainers.h` |
| [UTF-N](https://github.com/Fischsalat/UTF-N) | UTF-8/16/32 conversion, also written into the generated SDK | None published | `Dumper/Utils/Encoding/UtfN.hpp` |

The Dumpspace output follows the format of [Dumpspace](https://dumpspace.spuckwaffel.com).
