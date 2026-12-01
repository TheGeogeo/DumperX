#include "Settings.h"

#include <Windows.h>
#include <filesystem>
#include <string>

#include "Unreal/UnrealObjects.h"
#include "Unreal/ObjectArray.h"
#include "Logging/Log.h"
#include "Platform.h"

namespace
{
	/* Folder of the executable the dumper is injected into. DumperX.ini is looked up there, and relative paths start from it. */
	std::filesystem::path GetGameDirectory()
	{
		/* Longest path Windows supports. */
		std::wstring ExePath(0x8000, L'\0');

		const DWORD Length = GetModuleFileNameW(nullptr, ExePath.data(), static_cast<DWORD>(ExePath.size()));

		if (Length == 0 || Length >= ExePath.size())
		{
			std::error_code Error;
			return std::filesystem::current_path(Error);
		}

		ExePath.resize(Length);

		return std::filesystem::path(ExePath).parent_path();
	}

	/*
	* Narrow copy of a wide string. Unlike std::filesystem::path::string(), it doesn't throw for characters outside the code page:
	* CP_ACP replaces them, so paths are logged in CP_UTF8, which can hold any of them.
	*/
	std::string ToNarrow(std::wstring_view Text, UINT CodePage)
	{
		if (Text.empty())
			return {};

		const int Size = WideCharToMultiByte(CodePage, 0, Text.data(), static_cast<int>(Text.size()), nullptr, 0, nullptr, nullptr);

		std::string Result(Size, '\0');
		WideCharToMultiByte(CodePage, 0, Text.data(), static_cast<int>(Text.size()), Result.data(), Size, nullptr, nullptr);

		return Result;
	}
}

void Settings::InitWeakObjectPtrSettings()
{
	const UEStruct LoadAsset = ObjectArray::FindObjectFast<UEFunction>("LoadAsset", EClassCastFlags::Function);

	if (!LoadAsset)
	{
		Log::Warning("'LoadAsset' wasn't found, could not determine value for 'bIsWeakObjectPtrWithoutTag'!");
		return;
	}

	const UEProperty Asset = LoadAsset.FindMember("Asset", EClassCastFlags::SoftObjectProperty);
	if (!Asset)
	{
		Log::Warning("'Asset' wasn't found, could not determine value for 'bIsWeakObjectPtrWithoutTag'!");
		return;
	}

	const UEStruct SoftObjectPath = ObjectArray::FindStructFast("SoftObjectPath");

	constexpr int32 SizeOfFFWeakObjectPtr = 0x08;
	constexpr int32 OldUnrealAssetPtrSize = 0x10;
	const int32 SizeOfSoftObjectPath = SoftObjectPath ? SoftObjectPath.GetStructSize() : OldUnrealAssetPtrSize;

	Settings::Internal::bIsWeakObjectPtrWithoutTag = Asset.GetSize() <= (SizeOfSoftObjectPath + SizeOfFFWeakObjectPtr);

	//std::cerr << std::format("\nDumperX: bIsWeakObjectPtrWithoutTag = {}\n", Settings::Internal::bIsWeakObjectPtrWithoutTag) << std::endl;
}

void Settings::InitLargeWorldCoordinateSettings()
{
	const UEStruct FVectorStruct = ObjectArray::FindStructFast("Vector");

	if (!FVectorStruct) [[unlikely]]
	{
		Log::Error("Something went horribly wrong, FVector wasn't even found!");
		return;
	}

	const UEProperty XProperty = FVectorStruct.FindMember("X");

	if (!XProperty) [[unlikely]]
	{
		Log::Error("Something went horribly wrong, FVector::X wasn't even found!");
		return;
	}

		/* Check the underlaying type of FVector::X. If it's double we're on UE5.0, or higher, and using large world coordinates. */
	Settings::Internal::bUseLargeWorldCoordinates = XProperty.IsA(EClassCastFlags::DoubleProperty);

	//std::cerr << std::format("\nDumperX: bUseLargeWorldCoordinates = {}\n", Settings::Internal::bUseLargeWorldCoordinates) << std::endl;
}

void Settings::InitObjectPtrPropertySettings()
{
	const UEClass ObjectPtrPropertyClass = ObjectArray::FindClassFast("ObjectPtrProperty");

	if (!ObjectPtrPropertyClass)
	{
		// The class doesn't exist, this so FieldPathProperty couldn't have been replaced with ObjectPtrProperty
		Log::Info("bIsObjPtrInsteadOfFieldPathProperty = {}", Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty);
		Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty = false;
		return;
	}

	Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty = ObjectPtrPropertyClass.GetDefaultObject().IsA(EClassCastFlags::FieldPathProperty);

	Log::Info("bIsObjPtrInsteadOfFieldPathProperty = {}", Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty);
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
				Log::Info("bUseUint8ArrayDim = {}", Settings::Internal::bUseUint8ArrayDim);
				return;
			}
		}
	}

	Settings::Internal::bUseUint8ArrayDim = false;
	Log::Info("bUseUint8ArrayDim = {}", Settings::Internal::bUseUint8ArrayDim);
}

void Settings::InitUE5PropertyCastFlagSettings()
{
	/* Before UE4.25 properties are UObjects: their cast flags come from their UClass. */
	if (!Settings::Internal::bUseFProperty)
		return;

	/*
	* FFieldClass::SuperClass is only used to find the UE5 kind a property class derives from. Verify it with the class of FVector::X
	* (FloatProperty in UE4, DoubleProperty or LargeWorldCoordinatesRealProperty in UE5), whose parents lead to NumericProperty.
	* Only cast flags are read, at their verified offset, so a wrong SuperClass offset can't make the name lookup read garbage.
	*/
	constexpr EClassCastFlags NumericPropertyFlags = EClassCastFlags::Field | EClassCastFlags::Property | EClassCastFlags::NumericProperty;

	bool bIsSuperClassValid = false;

	if (const UEStruct Vector = ObjectArray::FindStructFast("Vector"))
	{
		if (const UEProperty X = Vector.FindMember("X"))
		{
			const uint8* FieldClass = static_cast<const uint8*>(X.GetClass().second.GetAddress());

			for (int32 Depth = 0; FieldClass && Depth < 3 && !bIsSuperClassValid; Depth++)
			{
				FieldClass = *reinterpret_cast<const uint8* const*>(FieldClass + Off::FFieldClass::SuperClass);

				if (!FieldClass || Platform::IsBadReadPtr(FieldClass) || Platform::IsBadReadPtr(FieldClass + Off::FFieldClass::CastFlags))
					break;

				bIsSuperClassValid = *reinterpret_cast<const EClassCastFlags*>(FieldClass + Off::FFieldClass::CastFlags) == NumericPropertyFlags;
			}
		}
	}

	if (!bIsSuperClassValid)
	{
		Off::FFieldClass::SuperClass = -1;
		Log::Warning("FFieldClass::SuperClass could not be verified, the UE5 property kinds are identified without their parent classes.");
	}

	Settings::Internal::bIdentifyUE5PropertiesByName = true;
}

void Settings::Config::Load()
{
	namespace fs = std::filesystem;

	Log::Section("Config");

	/* Not the folder the game was started from, which depends on the launcher or shortcut that started it. */
	const fs::path GameDirectory = GetGameDirectory();

	// Try local DumperX.ini
	/* Wide paths and the W profile functions: the game folder may have characters outside the ANSI code page. */
	const fs::path LocalPath = GameDirectory / "DumperX.ini";
	const fs::path GlobalPath = GlobalConfigPath;
	const wchar_t* ConfigPath = nullptr;

	/* The error_code overloads: a folder that can't be read is treated as having no DumperX.ini. */
	std::error_code ExistsError;

	if (fs::exists(LocalPath, ExistsError)) 
	{
		ConfigPath = LocalPath.c_str();
	}
	else if (fs::exists(GlobalPath, ExistsError)) // Try global path
	{
		ConfigPath = GlobalPath.c_str();
	}

	// If no config found, use defaults
	if (!ConfigPath) 
	{
		Log::Info("No DumperX.ini found at '{}' or '{}', using the default settings.", ToNarrow(LocalPath.native(), CP_UTF8), GlobalConfigPath);
		return;
	}

	Log::Info("Config file: {}", ToNarrow(ConfigPath, CP_UTF8));

	wchar_t SDKNamespace[256] = {};
	GetPrivateProfileStringW(L"Settings", L"SDKNamespaceName", L"SDK", SDKNamespace, static_cast<DWORD>(std::size(SDKNamespace)), ConfigPath);

	SDKNamespaceName = ToNarrow(SDKNamespace, CP_ACP);

	if (wcscmp(SDKNamespace, L"SDK") != 0)
	{
		Log::Info("Using custom namespace: {}", SDKNamespaceName);
	}

	// Check for output path override
	wchar_t SDKPath[256] = {};
	GetPrivateProfileStringW(L"Settings", L"SDKGenerationPath", L"C:/DumperX", SDKPath, static_cast<DWORD>(std::size(SDKPath)), ConfigPath);

	// Path issues are generally resolved during generation but its better to catch during config load
	if (wcscmp(SDKPath, L"C:/DumperX") != 0)
	{
		try
		{
			auto UserSDKPath = fs::path(SDKPath);

			if (UserSDKPath.is_relative())
				UserSDKPath = GameDirectory / UserSDKPath;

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
				Log::Info("SDK Generation Path: {}", ToNarrow(SDKCanonicalPath.native(), CP_UTF8));
				// Only actually set the SDKGenerationPath if it is valid
				Settings::Generator::SDKGenerationPath = SDKCanonicalPath.native();
			}
		}
		catch (const std::filesystem::filesystem_error& fe)
		{
			Log::Error("Invalid SDK Generation Path:\n{}", fe.what());
			Log::Warning("Falling back to default path: {}", ToNarrow(Settings::Generator::SDKGenerationPath, CP_UTF8));
		}
	}
	
	SleepTimeout = max(GetPrivateProfileIntW(L"Settings", L"SleepTimeout", 0, ConfigPath), 0);

	if (SleepTimeout > 0) 
	{
		// Convert seconds to ms automatically if a value under 1 second is set
		if (SleepTimeout < 1000) 
		{
			SleepTimeout *= 1000;
		}

		Log::Info("Sleep Timeout: {}ms", SleepTimeout);
	}

	// DumpKey takes VK Scancodes as integers
	DumpKey = GetPrivateProfileIntW ( L"Settings", L"DumpKey", 0, ConfigPath);

	if (DumpKey != 0) 
	{
		// Map the virtual key and print the actual name
		char KeyName[256] = {};
		LONG lParamValue = MapVirtualKeyA(DumpKey, MAPVK_VK_TO_VSC) << 16;
		if (GetKeyNameTextA(lParamValue, KeyName, sizeof(KeyName)) != 0) 
		{
			Log::Prompt("Press {} to begin dump.", KeyName);
		}
	}

	const int MultiCaptureValue = GetPrivateProfileIntW(L"Settings", L"MultiCapture", static_cast<int>(MultiCaptureMode), ConfigPath);

	if (MultiCaptureValue >= static_cast<int>(EMultiCaptureMode::Off) && MultiCaptureValue <= static_cast<int>(EMultiCaptureMode::Ask))
		MultiCaptureMode = static_cast<EMultiCaptureMode>(MultiCaptureValue);

	/* Virtual key codes are 1 to 0xFE, keep the default for any other value. */
	auto ReadKey = [ConfigPath](const wchar_t* KeyName, int DefaultKey) -> int
	{
		const int Key = GetPrivateProfileIntW(L"Settings", KeyName, DefaultKey, ConfigPath);
		return (Key >= 0x01 && Key <= 0xFE) ? Key : DefaultKey;
	};

	CaptureKey = ReadKey(L"CaptureKey", CaptureKey);
	GenerateKey = ReadKey(L"GenerateKey", GenerateKey);

	bShouldAutoUnload = GetPrivateProfileIntW(L"Settings", L"ShouldAutoUnload", bShouldAutoUnload, ConfigPath) != 0;
	Settings::Debug::bExecuteSDKTestScript = GetPrivateProfileIntW(L"Settings", L"ExecuteSDKTestScript", Settings::Debug::bExecuteSDKTestScript, ConfigPath) != 0;

	wchar_t LogPath[256] = {};
	GetPrivateProfileStringW(L"Settings", L"LogFilePath", L"", LogPath, static_cast<DWORD>(std::size(LogPath)), ConfigPath);

	/* Opened by Log::OpenFile(), which also reports a failure. */
	if (LogPath[0] != L'\0')
	{
		fs::path UserLogPath = LogPath;

		if (UserLogPath.is_relative())
			UserLogPath = GameDirectory / UserLogPath;

		LogFilePath = UserLogPath.native();
		Log::Info("Log File Path: {}", ToNarrow(LogFilePath, CP_UTF8));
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
				Log::Info("Sleep Timeout exceeded, proceeding with dump...");
				return;
			}
		}
			
		Sleep(50);
	}
}


