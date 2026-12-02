
#include "Generators/Generator.h"
#include "Managers/StructManager.h"
#include "Managers/EnumManager.h"
#include "Managers/MemberManager.h"
#include "Managers/PackageManager.h"

#include "HashStringTable.h"
#include "Utils.h"

#include "Platform.h"
#include "Json/json.hpp"

#include <fstream>

inline void InitSettings()
{
	Settings::InitWeakObjectPtrSettings();
	Settings::InitLargeWorldCoordinateSettings();

	Settings::InitObjectPtrPropertySettings();
	Settings::InitArrayDimSizeSettings();

	Settings::InitUE5PropertyCastFlagSettings();
}


void Generator::InitEngineCore()
{
	/*
	* Manual overrides, only for values the dumper doesn't find or finds wrong (see docs/troubleshooting.md).
	* An override REPLACES the automatic call it is written above: comment out that call. Keep the position, later steps rely on earlier ones.
	* Offsets are relative to the base address of the game's module.
	*/

	Log::Section("GObjects");

	/* Encrypted GObjects: register the decryption before ObjectArray::Init(). Only use types which exist in the SDK (eg. uint8, uint64). */
	/* Back4Blood (requires manual GNames override) */
	//InitObjectArrayDecryption([](void* ObjPtr) -> uint8* { return reinterpret_cast<uint8*>(uint64(ObjPtr) ^ 0x8375); });

	/* Multiversus [Unsupported, weird GObjects-struct] */
	//InitObjectArrayDecryption([](void* ObjPtr) -> uint8* { return reinterpret_cast<uint8*>(uint64(ObjPtr) ^ 0x1B5DEAFD6B4068C); });

	//ObjectArray::Init(/*GObjectsOffset*/, /*Layout = Default*/); // FFixedUObjectArray (UEVersion < UE4.20)
	//ObjectArray::Init(/*GObjectsOffset*/, /*ElementsPerChunk*/, /*Layout = Default*/); // FChunkedFixedUObjectArray (UEVersion >= UE4.20)
	ObjectArray::Init();

	Log::Section("Names");
	//FName::Init_Windows(/*bForceGNames*/ true); // Skips AppendString and uses GNames, useful if the AppendString offset is wrong
	//FName::Init(/*AppendStringOffset*/, FName::EOffsetOverrideType::AppendString);
	//FName::Init(/*ToStringOffset*/, FName::EOffsetOverrideType::ToString);
	//FName::Init(/*GNamesOffset*/, FName::EOffsetOverrideType::GNames, /*bIsNamePool = true/false*/);
	CALL_PLATFORM_SPECIFIC_FUNCTION(FName::Init);

	Log::Section("Offsets");
	Off::Init();
	PropertySizes::Init();
	ObjectArray::InitializeFUObjectItemSerialNumber(); // Must be at this position, relies on offsets initialized in Off::Init()

	Log::Section("ProcessEvent");
	//Off::InSDK::ProcessEvent::InitPE(/*PEIndex*/);
	CALL_PLATFORM_SPECIFIC_FUNCTION(Off::InSDK::ProcessEvent::InitPE); // Must be at this position, relies on offsets initialized in Off::Init()

	Log::Section("FindFunctionChecked");
	Off::InSDK::Find::InitFindFunctionChecked();

	Log::Section("GWorld");
	Off::InSDK::World::InitGWorld(); // Must be at this position, relies on offsets initialized in Off::Init()

	Log::Section("Text");
	Off::InSDK::Text::InitTextOffsets(); // Must be at this position, relies on offsets initialized in Off::InSDK::ProcessEvent::InitPE()

	Log::Section("Engine settings");
	InitSettings();
}

void Generator::InitInternal()
{
	// Initialize PackageManager with all packages, their names, structs, classes enums, functions and dependencies
	PackageManager::Init();

	// Initialize StructManager with all structs and their names
	StructManager::Init();
	
	// Initialize EnumManager with all enums and their names
	EnumManager::Init();
	
	// Initialized all Member-Name collisions
	MemberManager::Init();

	// Post-Initialize PackageManager after StructManager has been initialized. 'PostInit()' handles Cyclic-Dependencies detection
	PackageManager::PostInit();
}

void FetchGameNameAndVersion()
{
	/* Kismet only; a one-sided Settings.h override no longer blocks the other field. */
	if (!Settings::Generator::GameName.empty() && !Settings::Generator::GameVersion.empty())
		return;

	if (Off::InSDK::ProcessEvent::PEIndex < 0)
	{
		Log::Warning("ProcessEvent was not found, GameName and GameVersion are not read from KismetSystemLibrary!");
		return;
	}

	UEClass Kismet = ObjectArray::FindClassFast("KismetSystemLibrary");

	if (Settings::Generator::GameVersion.empty() && Kismet)
	{
		if (UEFunction GetEngineVersion = Kismet.GetFunction("KismetSystemLibrary", "GetEngineVersion"))
		{
			FString Version;
			Kismet.ProcessEvent(GetEngineVersion, &Version);
			Settings::Generator::GameVersion = Version.ToString();
		}
	}

	if (Settings::Generator::GameName.empty() && Kismet)
	{
		if (UEFunction GetGameName = Kismet.GetFunction("KismetSystemLibrary", "GetGameName"))
		{
			FString Name;
			Kismet.ProcessEvent(GetGameName, &Name);
			Settings::Generator::GameName = Name.ToString();
		}
	}
}

bool Generator::SetupDumperFolder()
{
	try
	{
		std::string FolderName = (Settings::Generator::GameVersion + '-' + Settings::Generator::GameName);
		FileNameHelper::MakeValidFileName(FolderName);

		const fs::path Folder = fs::path(Settings::Generator::SDKGenerationPath) / PathText::ToWide(FolderName);
		if (fs::exists(Folder))
		{
			fs::path OldFolder = Folder;

			if (Settings::Generator::bCreateUniqueBackups)
			{
				std::time_t Now = std::time(nullptr);
				OldFolder += ("_" + std::to_string(Now));
			}
			else
			{
				OldFolder += "_OLD";
			}

			Log::Info("Folder already exists. Backing up to: {}", PathText::ToUtf8(OldFolder.generic_wstring()));

			/* The folder is renamed before the previous backup is deleted, and renamed back if the backup cannot be completed. */
			fs::path NewBackup = OldFolder;
			NewBackup += ".tmp";

			fs::remove_all(NewBackup); // Left by an interrupted run
			fs::rename(Folder, NewBackup); // Fails, changing nothing, while a file in the folder is open

			try
			{
				fs::remove_all(OldFolder);
				fs::rename(NewBackup, OldFolder);
			}
			catch (const std::filesystem::filesystem_error&)
			{
				fs::rename(NewBackup, Folder); // If this fails too, its error is the one logged, and it names the folder that holds the previous output

				throw;
			}
		}

		fs::create_directories(Folder);
		DumperFolder = Folder;
	}
	catch (const std::filesystem::filesystem_error& fe)
	{
		Log::Error("Could not create required folders! Info:\n{}", fe.what());
		return false;
	}

	return true;
}

bool Generator::SetupDumperFolderAndDumpObjects()
{
	if (bDumperFolderSetupFailed)
		return false;

	if (!DumperFolder.empty())
		return true;

	if (!SetupDumperFolder())
	{
		bDumperFolderSetupFailed = true;
		return false;
	}

	Log::FStep DumpStep("GObjects-Dump");

	if (!bDumpedGObjects)
	{
		bDumpedGObjects = true;
		ObjectArray::DumpObjects(DumperFolder);

		if (Settings::Internal::bUseFProperty)
			ObjectArray::DumpObjectsWithProperties(DumperFolder);
	}

	if (!bDumepdEditorOnlyMetadata)
	{
		bDumepdEditorOnlyMetadata = true;
		DumpEditorOnlyMetadata(DumperFolder);
	}

	return true;
}

bool Generator::SetupFolders(std::string& FolderName, fs::path& OutFolder)
{
	fs::path Dummy;
	std::string EmptyName = "";
	return SetupFolders(FolderName, OutFolder, EmptyName, Dummy);
}

bool Generator::SetupFolders(std::string& FolderName, fs::path& OutFolder, std::string& SubfolderName, fs::path& OutSubFolder)
{
	FileNameHelper::MakeValidFileName(FolderName);
	FileNameHelper::MakeValidFileName(SubfolderName);

	try
	{
		OutFolder = DumperFolder / FolderName;
		OutSubFolder = OutFolder / SubfolderName;
				
		if (fs::exists(OutFolder))
		{
			fs::path Old = OutFolder.generic_wstring() + L"_OLD";

			fs::remove_all(Old);

			fs::rename(OutFolder, Old);
		}

		fs::create_directories(OutFolder);

		if (!SubfolderName.empty())
			fs::create_directories(OutSubFolder);
	}
	catch (const std::filesystem::filesystem_error& fe)
	{
		Log::Error("Could not create required folders! Info:\n{}", fe.what());
		return false;
	}

	return true;
}


void DumpEditorOnlyMetadata(const fs::path& DumperFolder)
{
	if (Off::FField::EditorOnlyMetadata == -1)
		return;

	nlohmann::json MetadataJson;
	MetadataJson["GameName"] = Settings::Generator::GameName;
	MetadataJson["GameVersion"] = Settings::Generator::GameVersion;

	for (UEObject Obj : ObjectArray())
	{
		if (!Obj.IsA(EClassCastFlags::Struct))
			continue;

		UEStruct Struct = Obj.Cast<UEStruct>();

		std::vector<UEProperty> ChildProperties = Struct.GetProperties();
		if (ChildProperties.empty()) // Avoids allocating string for GetCppName() and prevents json from auto-creating empty objects for property-less structs
			continue;

		auto& StructMembers = MetadataJson[Struct.GetCppName()];
		for (UEProperty Prop : ChildProperties)
		{
			auto& Entries = StructMembers[Prop.GetValidName()];

			for (const auto& [Key, Value] : Prop.Cast<UEFField>().GetMetaData())
			{
				if (Key.empty() && Value.empty())
					continue;

				Entries[Key] = Value;
			}
		}
	}

	std::ofstream MetadataFile(DumperFolder / "Metadata.json");
	MetadataFile << MetadataJson.dump(4);
}