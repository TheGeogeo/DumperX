#include <Windows.h>
#include <eh.h>
#include <exception>
#include <iostream>
#include <chrono>
#include <fstream>
#include <format>
#include <string>

#include "Generators/CppGenerator.h"
#include "Generators/MappingGenerator.h"
#include "Generators/IDAMappingGenerator.h"
#include "Generators/DumpspaceGenerator.h"

#include "Generators/Generator.h"
#include "Unreal/Snapshot.h"
#include "Logging/Log.h"

enum class EFortToastType : uint8
{
    Default                                  = 0,
    Subdued                                  = 1,
    Impactful                                = 2,
    Lock                                     = 3,
    EFortToastType_MAX                       = 4,
};

/* Reports each key press once, whether the game has the focus or not. */
class FKeyPress
{
private:
	int Key;
	bool bWasDown;

public:
	explicit FKeyPress(int InKey)
		: Key(InKey), bWasDown(IsDown())
	{
	}

	bool WasPressed()
	{
		const bool bIsDown = IsDown();
		const bool bWasPressed = bIsDown && !bWasDown;

		bWasDown = bIsDown;

		return bWasPressed;
	}

private:
	bool IsDown() const
	{
		return (GetAsyncKeyState(Key) & 0x8000) != 0;
	}
};

static std::string GetKeyName(int VirtualKey)
{
	char KeyName[64] = {};
	const LONG ScanCode = static_cast<LONG>(MapVirtualKeyA(VirtualKey, MAPVK_VK_TO_VSC) << 16);

	if (GetKeyNameTextA(ScanCode, KeyName, sizeof(KeyName)) != 0)
		return KeyName;

	return std::format("0x{:X}", VirtualKey);
}

static bool AskForMultiCapture()
{
	const std::string CaptureKeyName = GetKeyName(Settings::Config::CaptureKey);
	const std::string GenerateKeyName = GetKeyName(Settings::Config::GenerateKey);

	Log::Prompt("Use multi-capture? Press {} for yes (captures this game state now, then capture other states and generate one SDK), or {} for no (normal dump).", CaptureKeyName, GenerateKeyName);
	Log::Info("Set 'MultiCapture=0' (no) or 'MultiCapture=1' (yes) in DumperX.ini to skip this question.");

	FKeyPress Yes(Settings::Config::CaptureKey);
	FKeyPress No(Settings::Config::GenerateKey);

	while (true)
	{
		if (Yes.WasPressed())
			return true;

		if (No.WasPressed())
			return false;

		Sleep(50);
	}
}

static bool ShouldUseMultiCapture()
{
	switch (Settings::Config::MultiCaptureMode)
	{
	case Settings::Config::EMultiCaptureMode::Off:
		return false;
	case Settings::Config::EMultiCaptureMode::On:
		return true;
	default:
		return AskForMultiCapture();
	}
}

/* Captures the game's types on each CaptureKey press, returns when GenerateKey is pressed. 'bCaptureNow' captures the current game state first. */
static void WaitForCaptures(bool bCaptureNow)
{
	const std::string CaptureKeyName = GetKeyName(Settings::Config::CaptureKey);
	const std::string GenerateKeyName = GetKeyName(Settings::Config::GenerateKey);

	Log::Section("Multi-capture");

	if (Settings::Config::CaptureKey == Settings::Config::GenerateKey)
		Log::Warning("'CaptureKey' and 'GenerateKey' are the same key, set different keys in DumperX.ini.");

	/* The prompt after each capture tells what to press next. */
	if (!bCaptureNow)
		Log::Prompt("Press {} in each game state to capture (menu, maps, ...), then {} to generate the SDK.", CaptureKeyName, GenerateKeyName);

	FKeyPress Capture(Settings::Config::CaptureKey);
	FKeyPress Generate(Settings::Config::GenerateKey);

	bool bIsEngineCoreInitialized = false;

	auto CaptureGameState = [&]()
	{
		/* Initialized on the first capture, once the game is running. */
		if (!bIsEngineCoreInitialized)
		{
			Generator::InitEngineCore();
			bIsEngineCoreInitialized = true;

			/* The engine core printed its own sections. */
			Log::Section("Multi-capture");
		}

		const auto CaptureStartTime = std::chrono::high_resolution_clock::now();
		const Snapshot::FCaptureResult Result = Snapshot::Capture();
		const std::chrono::duration<double, std::milli> CaptureTime = std::chrono::high_resolution_clock::now() - CaptureStartTime;

		Log::Success("Captured {} new objects ({} in total, {} MB) in {:.0f}ms.", Result.NumNewObjects, Result.NumObjects, Result.MemoryUsage / (1024 * 1024), CaptureTime.count());

		if (Result.NumCompletedObjects > 0)
			Log::Info("Completed {} objects captured incomplete earlier.", Result.NumCompletedObjects);

		/* Info only: a later capture usually completes them, and generation warns about the ones left. */
		if (Result.NumLoadingObjects > 0 || Result.NumFreedObjects > 0)
		{
			Log::Info("{} captured objects are incomplete ({} still loading, {} freed during the capture). Capture again once the game is stable to complete them.",
				Result.NumLoadingObjects + Result.NumFreedObjects, Result.NumLoadingObjects, Result.NumFreedObjects);
		}

		Log::Prompt("Press {} to capture another game state, or {} to generate the SDK.", CaptureKeyName, GenerateKeyName);
	};

	if (bCaptureNow)
		CaptureGameState();

	while (true)
	{
		if (Capture.WasPressed())
			CaptureGameState();

		if (Generate.WasPressed())
		{
			if (!Snapshot::HasCaptures())
				CaptureGameState();

			if (const int32 NumIncompleteObjects = Snapshot::GetNumIncompleteObjects(); NumIncompleteObjects > 0)
			{
				Log::Warning("{} captured objects stayed incomplete: their types may be incomplete in the SDK. To complete them, capture again once the game is stable before generating.",
					NumIncompleteObjects);
			}

			return;
		}

		Sleep(50);
	}
}

/* A normal dump generates from one capture: the game can free objects while the generators run. */
static void CaptureForNormalDump()
{
	const auto CaptureStartTime = std::chrono::high_resolution_clock::now();
	const Snapshot::FCaptureResult Result = Snapshot::Capture();
	const std::chrono::duration<double, std::milli> CaptureTime = std::chrono::high_resolution_clock::now() - CaptureStartTime;

	Log::Success("Captured {} objects ({} MB) in {:.0f}ms.", Result.NumObjects, Result.MemoryUsage / (1024 * 1024), CaptureTime.count());

	if (Result.NumLoadingObjects > 0 || Result.NumFreedObjects > 0)
	{
		Log::Warning("{} captured objects are incomplete ({} still loading, {} freed during the capture): their types may be incomplete in the SDK. Dump again once the game is stable.",
			Result.NumLoadingObjects + Result.NumFreedObjects, Result.NumLoadingObjects, Result.NumFreedObjects);
	}
}

/* Every step of a dump. Runs inside the error boundary of MainThread. */
static void Dump()
{
	Settings::Config::Load();
	Log::OpenFile(Settings::Config::LogFilePath);

	Log::Section("Start");

	/* Answering the startup question with CaptureKey also captures the current game state. */
	const bool bIsAskingForMultiCapture = Settings::Config::MultiCaptureMode == Settings::Config::EMultiCaptureMode::Ask;
	const bool bUseMultiCapture = ShouldUseMultiCapture();

	if (bUseMultiCapture)
	{
		WaitForCaptures(bIsAskingForMultiCapture);
	}
	else
	{
		Settings::Config::DelayDumperStart();
	}

	Log::Milestone(Log::ELevel::Success, "Started Generation [DumperX]!");
	auto DumpStartTime = std::chrono::high_resolution_clock::now();

	if (bUseMultiCapture)
	{
		Log::Section("SDK");

		/* Calls game functions (ProcessEvent), so it runs on the game's objects before the switch to the captured copies. */
		FetchGameNameAndVersion();

		Snapshot::Activate();

		Log::FStep AnalysisStep("Analysis");
		Generator::InitInternal();
	}
	else
	{
		Generator::InitEngineCore();

		Log::Section("SDK");

		CaptureForNormalDump();

		/* Calls game functions (ProcessEvent), so it runs on the game's objects before the switch to the captured copies. */
		FetchGameNameAndVersion();
	}

	Log::Info("GameName: {}", Settings::Generator::GameName);
	Log::Info("GameVersion: {}", Settings::Generator::GameVersion);
	Log::Info("FolderName: {}", Settings::Generator::GameVersion + '-' + Settings::Generator::GameName);

	/* The object listings list the game's objects with their addresses, so a normal dump writes them before the switch to the copies. */
	if (!bUseMultiCapture)
	{
		Generator::SetupDumperFolderAndDumpObjects(); // On failure, no generator runs

		Snapshot::Activate();

		Log::FStep AnalysisStep("Analysis");
		Generator::InitInternal();
	}

	Generator::Generate<CppGenerator>();
	Generator::Generate<MappingGenerator>();
	Generator::Generate<IDAMappingGenerator>();
	Generator::Generate<DumpspaceGenerator>();

	/* Nothing was generated: the folder error is repeated by the issue summary below, and the SDK test script has nothing to test. */
	if (!Generator::HasDumperFolderSetupFailed())
	{
		auto DumpFinishTime = std::chrono::high_resolution_clock::now();

		std::chrono::duration<double, std::milli> DumpTime = DumpFinishTime - DumpStartTime;

		Log::Milestone(Log::ELevel::Success, std::format("Generating SDK took ({:.1f}ms)", DumpTime.count()));

		if (Settings::Debug::bExecuteSDKTestScript)
		{
			/* Executes a python script to test if the SDK compiles correctly. */
			CppGenerator::ExecuteSDKCompilationTestScript();
		}
	}
}

/* A hardware exception (access violation, ...) of the dumper thread, thrown as a C++ exception by TranslateHardwareException(). */
struct FHardwareException
{
	unsigned int Code;
	const void* InstructionAddress;
	bool bHasAccessInfo;
	ULONG_PTR AccessType; // 0 read, 1 write, 8 execute
	ULONG_PTR DataAddress;
};

static void TranslateHardwareException(unsigned int Code, EXCEPTION_POINTERS* Pointers)
{
	const EXCEPTION_RECORD* Record = Pointers->ExceptionRecord;
	const bool bHasAccessInfo = Code == EXCEPTION_ACCESS_VIOLATION && Record->NumberParameters >= 2;

	throw FHardwareException{ Code, Record->ExceptionAddress, bHasAccessInfo, bHasAccessInfo ? Record->ExceptionInformation[0] : 0, bHasAccessInfo ? Record->ExceptionInformation[1] : 0 };
}

/* "<module>+0x<offset>": tells whether the fault is in DumperX or in game code called through ProcessEvent. */
static std::string GetCodeLocation(const void* Address)
{
	HMODULE CodeModule = nullptr;
	char ModulePath[MAX_PATH] = {};

	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(Address), &CodeModule)
		&& GetModuleFileNameA(CodeModule, ModulePath, MAX_PATH) != 0)
	{
		const std::string_view Path = ModulePath;
		return std::format("{}+0x{:X}", Path.substr(Path.find_last_of('\\') + 1), reinterpret_cast<uintptr_t>(Address) - reinterpret_cast<uintptr_t>(CodeModule));
	}

	return std::format("0x{:X}", reinterpret_cast<uintptr_t>(Address));
}

/*
* Error boundary: an exception in any step of the dump, a memory fault included, stops the dump here instead of terminating the game.
* Unwinding closes the files and releases the locks of the steps in between (/EHa). The translator is set for this thread only, so the
* game's threads are not affected, and the __try helpers (TryCopy, TryRead) still handle their own faults first.
*/
static void DumpWithinErrorBoundary()
{
	const _se_translator_function PreviousTranslator = _set_se_translator(TranslateHardwareException);

	std::string Failure;

	try
	{
		Dump();
	}
	catch (const FHardwareException& Exception)
	{
		const std::string Location = GetCodeLocation(Exception.InstructionAddress);

		if (Exception.bHasAccessInfo)
		{
			const char* Access = Exception.AccessType == 0 ? "reading" : Exception.AccessType == 1 ? "writing" : "executing";
			Failure = std::format("an access violation {} 0x{:X} at {}", Access, Exception.DataAddress, Location);
		}
		else
		{
			Failure = std::format("exception 0x{:08X} at {}", Exception.Code, Location);
		}
	}
	catch (const std::exception& Exception)
	{
		Failure = std::format("the error \"{}\"", Exception.what());
	}
	catch (...)
	{
		Failure = "an unknown C++ exception";
	}

	_set_se_translator(PreviousTranslator);

	if (!Failure.empty())
		Log::Milestone(Log::ELevel::Error, std::format("The dump stopped on {}: the output of this run is incomplete. Dump again once the game is stable; if it happens again, report it with this log.", Failure));
}

DWORD MainThread(HMODULE Module)
{
	Log::Init();
	std::cerr << std::boolalpha << std::hex; // Format of the lines still written to std::cerr, which the logger captures

	DumpWithinErrorBoundary();

	Log::WriteIssueSummary();
	Log::Prompt("Press F6 to unload");

	/* The "pressed since the last call" bit of GetAsyncKeyState() can be taken by another caller, so F6 was sometimes missed. */
	FKeyPress Unload(VK_F6);

	while (true)
	{
		if (Unload.WasPressed() || Settings::Config::bShouldAutoUnload)
		{
			Log::Info("Unloaded [DumperX]");
			Log::Shutdown();

			FreeLibraryAndExitThread(Module, 0);
		}

		Sleep(100);
	}

	return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
	switch (reason)
	{
	case DLL_PROCESS_ATTACH:
		CreateThread(0, 0, (LPTHREAD_START_ROUTINE)MainThread, hModule, 0, 0);
		break;
	}
	
	return TRUE;
}
