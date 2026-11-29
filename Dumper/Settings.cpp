#include "Settings.h"

#include <Windows.h>
#include <ShlObj.h>
#include <filesystem>
#include <string>

#include "Unreal/UnrealObjects.h"
#include "Unreal/ObjectArray.h"

#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")

void Settings::InitWeakObjectPtrSettings()
{
	const UEStruct LoadAsset = ObjectArray::FindObjectFast<UEFunction>("LoadAsset", EClassCastFlags::Function);

	if (!LoadAsset)
	{
		std::cerr << "\nDumper-7: 'LoadAsset' wasn't found, could not determine value for 'bIsWeakObjectPtrWithoutTag'!\n" << std::endl;
		return;
	}

	const UEProperty Asset = LoadAsset.FindMember("Asset", EClassCastFlags::SoftObjectProperty);
	if (!Asset)
	{
		std::cerr << "\nDumper-7: 'Asset' wasn't found, could not determine value for 'bIsWeakObjectPtrWithoutTag'!\n" << std::endl;
		return;
	}

	const UEStruct SoftObjectPath = ObjectArray::FindStructFast("SoftObjectPath");

	constexpr int32 SizeOfFFWeakObjectPtr = 0x08;
	constexpr int32 OldUnrealAssetPtrSize = 0x10;
	const int32 SizeOfSoftObjectPath = SoftObjectPath ? SoftObjectPath.GetStructSize() : OldUnrealAssetPtrSize;

	Settings::Internal::bIsWeakObjectPtrWithoutTag = Asset.GetSize() <= (SizeOfSoftObjectPath + SizeOfFFWeakObjectPtr);

	//std::cerr << std::format("\nDumper-7: bIsWeakObjectPtrWithoutTag = {}\n", Settings::Internal::bIsWeakObjectPtrWithoutTag) << std::endl;
}

void Settings::InitLargeWorldCoordinateSettings()
{
	const UEStruct FVectorStruct = ObjectArray::FindStructFast("Vector");

	if (!FVectorStruct) [[unlikely]]
	{
		std::cerr << "\nSomething went horribly wrong, FVector wasn't even found!\n\n" << std::endl;
		return;
	}

	const UEProperty XProperty = FVectorStruct.FindMember("X");

	if (!XProperty) [[unlikely]]
	{
		std::cerr << "\nSomething went horribly wrong, FVector::X wasn't even found!\n\n" << std::endl;
		return;
	}

		/* Check the underlaying type of FVector::X. If it's double we're on UE5.0, or higher, and using large world coordinates. */
	Settings::Internal::bUseLargeWorldCoordinates = XProperty.IsA(EClassCastFlags::DoubleProperty);

	//std::cerr << std::format("\nDumper-7: bUseLargeWorldCoordinates = {}\n", Settings::Internal::bUseLargeWorldCoordinates) << std::endl;
}

void Settings::InitObjectPtrPropertySettings()
{
	const UEClass ObjectPtrPropertyClass = ObjectArray::FindClassFast("ObjectPtrProperty");

	if (!ObjectPtrPropertyClass)
	{
		// The class doesn't exist, this so FieldPathProperty couldn't have been replaced with ObjectPtrProperty
		std::cerr << std::format("\nDumper-7: bIsObjPtrInsteadOfFieldPathProperty = {}\n", Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty) << std::endl;
		Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty = false;
		return;
	}

	Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty = ObjectPtrPropertyClass.GetDefaultObject().IsA(EClassCastFlags::FieldPathProperty);

	std::cerr << std::format("\nDumper-7: bIsObjPtrInsteadOfFieldPathProperty = {}\n", Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty) << std::endl;
}

void Settings::InitArrayDimSizeSettings()
{
	/*
	 * UEProperty::GetArrayDim() is already fully functional at this point.
	 *
	 * This setting is just there to stop it from returning (int32)0xFFFFFF01 when it should be just (uint8)0x01.
	*/
	for (const UEObject Obj : ObjectArray())
	{
		if (!Obj.IsA(EClassCastFlags::Struct))
			continue;

		const UEStruct AsStruct = Obj.Cast<UEStruct>();

		for (const UEProperty Property : AsStruct.GetProperties())
		{
			// This number should just be 0x1 to indicate it's a single element, but the upper bytes aren't cleared to zero
			if (Property.GetArrayDim() >= 0x000F0001)
			{
				Settings::Internal::bUseUint8ArrayDim = true;
				std::cerr << std::format("\nDumper-7: bUseUint8ArrayDim = {}\n", Settings::Internal::bUseUint8ArrayDim) << std::endl;
				return;
			}
		}
	}

	Settings::Internal::bUseUint8ArrayDim = false;
	std::cerr << std::format("\nDumper-7: bUseUint8ArrayDim = {}\n", Settings::Internal::bUseUint8ArrayDim) << std::endl;
}

static void InitDefaultSDKGenerationPath()
{
	// A path set in Settings.h takes precedence over the default
	if (!Settings::Generator::SDKGenerationPath.empty())
		return;

	Settings::Generator::SDKGenerationPath = "C:/Dumper-7";

	PWSTR DownloadsPath = nullptr;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &DownloadsPath)))
	{
		try
		{
			Settings::Generator::SDKGenerationPath = (std::filesystem::path(DownloadsPath) / "Dumper-7").string();
		}
		catch (const std::system_error&)
		{
			// The path can't be represented in the active code page, keep "C:/Dumper-7"
		}
	}

	// Must be freed even if SHGetKnownFolderPath failed
	CoTaskMemFree(DownloadsPath);
}

void Settings::Config::Load()
{
	namespace fs = std::filesystem;

	InitDefaultSDKGenerationPath();

	// Try local Dumper-7.ini
	const std::string LocalPath = (fs::current_path() / "Dumper-7.ini").string();
	const char* ConfigPath = nullptr;

	if (fs::exists(LocalPath)) 
	{
		ConfigPath = LocalPath.c_str();
	}
	else if (fs::exists(GlobalConfigPath)) // Try global path
	{
		ConfigPath = GlobalConfigPath;
	}

	// If no config found, use defaults
	if (!ConfigPath) 
	{
		return;
	}

	char SDKNamespace[256] = {};
	GetPrivateProfileStringA("Settings", "SDKNamespaceName", "SDK", SDKNamespace, sizeof(SDKNamespace), ConfigPath);

	SDKNamespaceName = SDKNamespace;

	if (strcmp(SDKNamespace, "SDK") != 0)
	{
		std::cerr << "Using custom namespace: " << SDKNamespaceName << "\n";
	}

	// Check for output path override
	char SDKPath[256] = {};
	GetPrivateProfileStringA("Settings", "SDKGenerationPath", "", SDKPath, sizeof(SDKPath), ConfigPath);

	// Path issues are generally resolved during generation but its better to catch during config load
	if (SDKPath[0] != '\0')
	{
		try
		{
			auto UserSDKPath = fs::path(SDKPath);

			// This can fail in some cases, e.g. a symbolic link to a non-existent directory can still exist
			if (!fs::exists(UserSDKPath))
			{
				// Try to create the outer path for the dump if it doesn't exist
				fs::create_directories(UserSDKPath);
			}

			std::error_code ec;
			// Try to canonicalize the input which actually opens the path to resolve any link or permission issues
			auto SDKCanonicalPath = fs::canonical(UserSDKPath, ec);
			if (!ec) 
			{
				// Report the absolute path to the user
				std::cerr << "SDK Generation Path: " << SDKCanonicalPath.string().c_str() << "\n";
				// Only actually set the SDKGenerationPath if it is valid
				Settings::Generator::SDKGenerationPath = SDKCanonicalPath.string();
			}
		}
		catch (const std::filesystem::filesystem_error& fe)
		{
			std::cerr << "Invalid SDK Generation Path: \n";
			std::cerr << fe.what() << std::endl;
			std::cerr << "Falling back to default path: " << Settings::Generator::SDKGenerationPath << " \n";
		}
	}
	
	SleepTimeout = max(GetPrivateProfileIntA("Settings", "SleepTimeout", 0, ConfigPath), 0);

	if (SleepTimeout > 0) 
	{
		// Convert seconds to ms automatically if a value under 1 second is set
		if (SleepTimeout < 1000) 
		{
			SleepTimeout *= 1000;
		}

		std::cerr << "Sleep Timeout: " << std::dec << SleepTimeout << "ms" << "\n";
	}

	// DumpKey takes VK Scancodes as integers
	DumpKey = GetPrivateProfileIntA ( "Settings", "DumpKey", 0, ConfigPath);

	if (DumpKey != 0) 
	{
		// Map the virtual key and print the actual name
		char KeyName[256] = {};
		LONG lParamValue = MapVirtualKeyA(DumpKey, MAPVK_VK_TO_VSC) << 16;
		if (GetKeyNameTextA(lParamValue, KeyName, sizeof(KeyName)) != 0) 
		{
			std::cerr << "Press " << KeyName << " to begin dump." << "\n";
		}
	}

	const int MultiCaptureValue = GetPrivateProfileIntA("Settings", "MultiCapture", static_cast<int>(MultiCaptureMode), ConfigPath);

	if (MultiCaptureValue >= static_cast<int>(EMultiCaptureMode::Off) && MultiCaptureValue <= static_cast<int>(EMultiCaptureMode::Ask))
		MultiCaptureMode = static_cast<EMultiCaptureMode>(MultiCaptureValue);

	/* Virtual key codes are 1 to 0xFE, keep the default for any other value. */
	auto ReadKey = [ConfigPath](const char* KeyName, int DefaultKey) -> int
	{
		const int Key = GetPrivateProfileIntA("Settings", KeyName, DefaultKey, ConfigPath);
		return (Key >= 0x01 && Key <= 0xFE) ? Key : DefaultKey;
	};

	CaptureKey = ReadKey("CaptureKey", CaptureKey);
	GenerateKey = ReadKey("GenerateKey", GenerateKey);

	bShouldAutoUnload = GetPrivateProfileIntA("Settings", "ShouldAutoUnload", bShouldAutoUnload, ConfigPath) != 0;
	Settings::Debug::bExecuteSDKTestScript = GetPrivateProfileIntA("Settings", "ExecuteSDKTestScript", Settings::Debug::bExecuteSDKTestScript, ConfigPath) != 0;

	char LogFilePath[256] = {};
	GetPrivateProfileStringA("Settings", "LogFilePath", "", LogFilePath, sizeof(LogFilePath), ConfigPath);

	if (LogFilePath[0] != '\0')
	{
		std::cerr << "Log File Path: " << LogFilePath << "\n";

		FILE* LogFile = nullptr;
		if (freopen_s(&LogFile, LogFilePath, "w", stderr) != 0)
		{
			freopen_s(&LogFile, "CONOUT$", "w", stderr);
			std::cerr.clear();
			std::cerr << "Failed to open log file, logging to console instead.\n";
		}
		else
		{
			bIsLoggingToFile = true;
		}
	}
}

void Settings::Config::DelayDumperStart()
{	
	if (DumpKey == 0)
	{
		// Sleeping for the default of 0 ms has no effect here 
		Sleep(SleepTimeout);
		return;
	}

	const auto DelayStartTime = std::chrono::high_resolution_clock::now();

	while (true)
	{
		if (GetAsyncKeyState(DumpKey) & 0x8000)
		{
			return;
		}

		if (SleepTimeout > 0) 
		{
			const auto Now = std::chrono::high_resolution_clock::now(); 
			const auto ElapsedTime = std::chrono::duration<double, std::milli>(Now - DelayStartTime); 
			if (ElapsedTime.count() > SleepTimeout) 
			{
				std::cerr << "Sleep Timeout exceeded, proceeding with dump...\n"; 
				return;
			}
		}
			
		Sleep(50);
	}
}


