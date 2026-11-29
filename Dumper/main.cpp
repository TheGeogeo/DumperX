#include <Windows.h>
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

/* Messages that ask the user for a key press: with 'LogFilePath' the output goes to a file, so they are also written to the console. */
static void PrintUserMessage(const std::string& Message)
{
	std::cerr << Message;

	if (!Settings::Config::bIsLoggingToFile)
		return;

	static const HANDLE Console = CreateFileA("CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

	DWORD NumWritten = 0;
	WriteConsoleA(Console, Message.data(), static_cast<DWORD>(Message.size()), &NumWritten, nullptr);
}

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

	PrintUserMessage(std::format("\nUse multi-capture? Press {} for yes (capture several game states, then generate one SDK), or {} for no (normal dump).\n", CaptureKeyName, GenerateKeyName));
	PrintUserMessage("Set 'MultiCapture=0' (no) or 'MultiCapture=1' (yes) in Dumper-7.ini to skip this question.\n\n");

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

/* Captures the game's types on each CaptureKey press, returns when GenerateKey is pressed. */
static void WaitForCaptures()
{
	const std::string CaptureKeyName = GetKeyName(Settings::Config::CaptureKey);
	const std::string GenerateKeyName = GetKeyName(Settings::Config::GenerateKey);

	if (Settings::Config::CaptureKey == Settings::Config::GenerateKey)
		PrintUserMessage("Warning: 'CaptureKey' and 'GenerateKey' are the same key, set different keys in Dumper-7.ini.\n");

	PrintUserMessage(std::format("Multi-capture: press {} in each game state to capture (menu, maps, ...), then {} to generate the SDK.\n\n", CaptureKeyName, GenerateKeyName));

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
		}

		const auto CaptureStartTime = std::chrono::high_resolution_clock::now();
		const Snapshot::FCaptureResult Result = Snapshot::Capture();
		const std::chrono::duration<double, std::milli> CaptureTime = std::chrono::high_resolution_clock::now() - CaptureStartTime;

		PrintUserMessage(std::format("Captured {} new objects ({} in total, {} MB) in {:.0f}ms.\n", Result.NumNewObjects, Result.NumObjects, Result.MemoryUsage / (1024 * 1024), CaptureTime.count()));
		PrintUserMessage(std::format("Press {} to capture another game state, or {} to generate the SDK.\n\n", CaptureKeyName, GenerateKeyName));
	};

	while (true)
	{
		if (Capture.WasPressed())
			CaptureGameState();

		if (Generate.WasPressed())
		{
			if (!Snapshot::HasCaptures())
				CaptureGameState();

			return;
		}

		Sleep(50);
	}
}

DWORD MainThread(HMODULE Module)
{
	AllocConsole();
	FILE* Dummy;
	freopen_s(&Dummy, "CONIN$", "r", stdin);
	freopen_s(&Dummy, "CONOUT$", "w", stderr);
	std::cerr.clear(); // clear internal error flags on cerr after redirect
	std::cerr << std::boolalpha << std::hex;

	std::cerr << "Initializing [Dumper-7]\n";

	Settings::Config::Load();

	const bool bUseMultiCapture = ShouldUseMultiCapture();

	if (bUseMultiCapture)
	{
		WaitForCaptures();
	}
	else
	{
		Settings::Config::DelayDumperStart();
	}

	std::cerr << "Started Generation [Dumper-7]!\n";
	auto DumpStartTime = std::chrono::high_resolution_clock::now();

	if (bUseMultiCapture)
	{
		/* Calls game functions (ProcessEvent), so it runs on the game's objects before the switch to the captured copies. */
		FetchGameNameAndVersion();

		Snapshot::Activate();
		Generator::InitInternal();
	}
	else
	{
		Generator::InitEngineCore();
		Generator::InitInternal();

		FetchGameNameAndVersion();
	}

	std::cerr << "GameName: " << Settings::Generator::GameName << "\n";
	std::cerr << "GameVersion: " << Settings::Generator::GameVersion << "\n\n";

	std::cerr << "FolderName: " << (Settings::Generator::GameVersion + '-' + Settings::Generator::GameName) << "\n\n";

	Generator::Generate<CppGenerator>();
	Generator::Generate<MappingGenerator>();
	Generator::Generate<IDAMappingGenerator>();
	Generator::Generate<DumpspaceGenerator>();

	auto DumpFinishTime = std::chrono::high_resolution_clock::now();

	std::chrono::duration<double, std::milli> DumpTime = DumpFinishTime - DumpStartTime;

	std::cerr << "\n\nGenerating SDK took (" << DumpTime.count() << "ms)\n\n\n";

	if (Settings::Debug::bExecuteSDKTestScript)
	{
		/* Executes a python script to test if the SDK compiles correctly. */
		CppGenerator::ExecuteSDKCompilationTestScript();
	}

	std::cerr << "\n\nPress F6 to unload\n\n\n";

	while (true)
	{
		if (GetAsyncKeyState(VK_F6) & 1 || Settings::Config::bShouldAutoUnload)
		{
			std::cerr << "\nUnloaded [Dumper-7]\n";

			fclose(stderr);
			if (Dummy) 
			{
				fclose(Dummy);
			}
			FreeConsole();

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
