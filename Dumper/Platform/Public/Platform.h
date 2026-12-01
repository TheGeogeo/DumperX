#pragma once

// DumperX supports x64 games only. 32-bit (x86) support was removed: it was too heavy to maintain and new games no longer use it.
#if !defined(_WIN64) && !defined(__x86_64__)
#error "DumperX supports x64 only. 32-bit (x86) builds are no longer supported; build the x64 platform."
#endif

#if defined(_WIN32) || defined(_WIN64)

#include "Platform/Private/PlatformWindows.h"

namespace Platform = PlatformWindows;

#define PLATFORM_WINDOWS

// A macro to append the correct postfix for this platform to a function name and call the function with the supplied parameters.
#define CALL_PLATFORM_SPECIFIC_FUNCTION(FunctionName, ...) FunctionName##_Windows(__VA_ARGS__)

#elif defined (__ANDROID__)
#error "The dumper does not support android."
#elif defined (__linux__)
#error "The dumper does not support linux."
#else
#error "Unknown and unsupported platform."
#endif // _WIN32 || _WIN64

