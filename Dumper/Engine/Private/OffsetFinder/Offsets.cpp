#include <format>

#include "Utils.h"
#include "Logging/Log.h"

#include "OffsetFinder/Offsets.h"
#include "OffsetFinder/OffsetFinder.h"

#include "Unreal/ObjectArray.h"
#include "Unreal/NameArray.h"

#include "Platform.h"
#include "Architecture.h"


void Off::InSDK::ProcessEvent::InitPE_Windows()
{
#ifdef PLATFORM_WINDOWS

	void** Vft = *(void***)ObjectArray::GetByIndex(0).GetAddress();

#if defined(_WIN64)
	/* Primary, and more reliable, check for ProcessEvent */
	auto IsProcessEvent = [](const uint8_t* FuncAddress, [[maybe_unused]] int32_t Index) -> bool
	{
		return Platform::FindPatternInRange({ 0xF7, -0x1, Off::UFunction::FunctionFlags, 0x0, 0x0, 0x0, 0x0, 0x04, 0x0, 0x0 }, FuncAddress, 0x400)
			&& Platform::FindPatternInRange({ 0xF7, -0x1, Off::UFunction::FunctionFlags, 0x0, 0x0, 0x0, 0x0, 0x0, 0x40, 0x0 }, FuncAddress, 0xF00);
	};
#elif defined(_WIN32)
	/* Primary, and more reliable, check for ProcessEvent */
	auto IsProcessEvent = [](const uint8_t* FuncAddress, [[maybe_unused]] int32_t Index) -> bool
	{
		return Platform::FindPatternInRange({ 0xF7, -0x1, Off::UFunction::FunctionFlags, 0x0, 0x4, 0x0, 0x0 }, FuncAddress, 0x400)
			&& Platform::FindPatternInRange({ 0xF7, -0x1, Off::UFunction::FunctionFlags, 0x0, 0x0, 0x40, 0x0 }, FuncAddress, 0xF00);
	};
#endif

	const void* ProcessEventAddr = nullptr;
	int32_t ProcessEventIdx = 0;

	const auto [FuncPtr, FuncIdx] = Platform::IterateVTableFunctions(Vft, IsProcessEvent);

	ProcessEventAddr = FuncPtr;
	ProcessEventIdx = FuncIdx;

	if (!FuncPtr)
	{
		const void* StringRefAddr = Platform::FindByStringInAllSections(L"Accessed None", 0x0, 0x0, Settings::General::bSearchOnlyExecutableSectionsForStrings);
		/* ProcessEvent is sometimes located right after a func with the string L"Accessed None. Might as well check for it, because else we're going to crash anyways. */
		const void* PossiblePEAddr = reinterpret_cast<void*>(Architecture_x86_64::FindNextFunctionStart(StringRefAddr));

		auto IsSameAddr = [PossiblePEAddr](const uint8_t* FuncAddress, [[maybe_unused]] int32_t Index) -> bool
		{
			return FuncAddress == PossiblePEAddr;
		};

		const auto [FuncPtr2, FuncIdx2] = Platform::IterateVTableFunctions(Vft, IsSameAddr);
		ProcessEventAddr = FuncPtr2;
		ProcessEventIdx = FuncIdx2;
	}

	if (ProcessEventAddr)
	{
		Off::InSDK::ProcessEvent::PEIndex = ProcessEventIdx;
		Off::InSDK::ProcessEvent::PEOffset = Platform::GetOffset(ProcessEventAddr);

		Log::Info("PE-Offset: 0x{:X}", Off::InSDK::ProcessEvent::PEOffset);
		Log::Info("PE-Index: 0x{:X}", ProcessEventIdx);
		return;
	}

	Log::Error("Couldn't find ProcessEvent!");

#endif // PLATFORM_WINDOWS
}

void Off::InSDK::ProcessEvent::InitPE(const int32 Index, const char* const ModuleName)
{
	Off::InSDK::ProcessEvent::PEIndex = Index;

	void** VFT = *reinterpret_cast<void***>(ObjectArray::GetByIndex(0).GetAddress());

	Off::InSDK::ProcessEvent::PEOffset = Platform::GetOffset(VFT[Off::InSDK::ProcessEvent::PEIndex], ModuleName);

	Log::Info("PE-Offset: 0x{:X}", Off::InSDK::ProcessEvent::PEOffset);
}

void Off::InSDK::Find::InitFindFunctionChecked()
{
	const void* StringRefAddr = Platform::FindByStringInAllSections<false, wchar_t>(L"Failed to find function %s in %s", 0x0, 0x0, Settings::General::bSearchOnlyExecutableSectionsForStrings);

	if (!StringRefAddr)
		StringRefAddr = Platform::FindByStringInAllSections<true, wchar_t>(L"Failed to find function %s in %s", 0x0, 0x0, Settings::General::bSearchOnlyExecutableSectionsForStrings);

	if (!StringRefAddr)
	{
		Log::Warning("Couldn't find 'Failed to find function %s in %s' string-ref!");
		return;
	}

	DWORD64 ImageBase = 0;
	PRUNTIME_FUNCTION FunctionEntry = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(StringRefAddr), &ImageBase, nullptr);

	if (!FunctionEntry)
	{
		Log::Warning("Couldn't recover FindFunctionChecked entry from string-ref!");
		return;
	}

	struct UnwindInfoHeader
	{
		uint8_t VersionAndFlags;
		uint8_t SizeOfProlog;
		uint8_t CountOfCodes;
		uint8_t FrameRegisterAndOffset;
	};

	constexpr uint8_t UnwFlagChainInfoMask = 0x20;

	for (int ChainDepth = 0; ChainDepth < 16; ++ChainDepth)
	{
		const uintptr_t UnwindInfoAddr = static_cast<uintptr_t>(ImageBase) + FunctionEntry->UnwindData;
		if (Platform::IsBadReadPtr(reinterpret_cast<void*>(UnwindInfoAddr)))
			break;

		const UnwindInfoHeader* Header = reinterpret_cast<const UnwindInfoHeader*>(UnwindInfoAddr);
		if (!(Header->VersionAndFlags & UnwFlagChainInfoMask))
			break;

		const uint32_t AlignedCodeCount = (Header->CountOfCodes + 1u) & ~1u;
		const uintptr_t ChainedEntryAddr = UnwindInfoAddr + sizeof(UnwindInfoHeader) + AlignedCodeCount * sizeof(uint16_t);

		if (Platform::IsBadReadPtr(reinterpret_cast<void*>(ChainedEntryAddr)))
			break;

		FunctionEntry = reinterpret_cast<PRUNTIME_FUNCTION>(ChainedEntryAddr);
	}

	const uintptr_t FuncStart = static_cast<uintptr_t>(ImageBase) + FunctionEntry->BeginAddress;

	Off::InSDK::Find::FindFunctionCheckedOffset = Platform::GetOffset(reinterpret_cast<void*>(FuncStart));
	Log::Info("Off::InSDK::Find::FindFunctionChecked: 0x{:X}", Off::InSDK::Find::FindFunctionCheckedOffset);
}

/* UWorld */
void Off::InSDK::World::InitGWorld()
{
	UEClass UWorld = ObjectArray::FindClassFast("World");

	for (UEObject Obj : ObjectArray())
	{
		if (Obj.HasAnyFlags(EObjectFlags::ClassDefaultObject) || !Obj.IsA(UWorld))
			continue;

		/* Try to find a pointer to the word, aka UWorld** GWorld */
		auto Results = Platform::FindAllAlignedValuesInProcess(Obj.GetAddress());

		void* Result = nullptr;
		if (Results.size())
		{
			if (Results.size() == 1)
			{
				Result = Results[0];
			}
			else if (Results.size() == 2)
			{
				auto ObjAddress = reinterpret_cast<uintptr_t>(Obj.GetAddress());
				auto PossibleGWorld = reinterpret_cast<volatile uintptr_t*>(Results[0]);
				auto CurrentValue = *PossibleGWorld;

				for (int i = 0; CurrentValue == ObjAddress && i < 50; ++i)
				{
					::Sleep(1);
					CurrentValue = *PossibleGWorld;
				}
				if (CurrentValue == ObjAddress)
				{
					Result = Results[0];
				}
				else
				{
					Result = Results[1];
					Log::Info("Filter GActiveLogWorld at 0x{:X}", reinterpret_cast<uintptr_t>(PossibleGWorld));
				}
			}
			else
			{
				Log::Info("Detected {} GWorld", Results.size());
			}
		}

		/* Pointer to UWorld* couldn't be found */
		if (Result)
		{
			Off::InSDK::World::GWorld = Platform::GetOffset(Result);
			Log::Info("GWorld-Offset: 0x{:X}", Off::InSDK::World::GWorld);
			break;
		}
	}

	if (Off::InSDK::World::GWorld == 0x0)
		Log::Warning("GWorld was not found!");
}

/* FText */
void Off::InSDK::Text::InitTextOffsets()
{
	if (!Off::InSDK::ProcessEvent::PEIndex)
	{
		Log::Error("'InitInSDKTextOffsets' was called before ProcessEvent was initialized!");
		return;
	}

	auto IsValidPtr = [](void* a) -> bool
	{
		return !Platform::IsBadReadPtr(a) /* && (uintptr_t(a) & 0x1) == 0*/; // realistically, there wont be any pointers to unaligned memory
	};


	const UEFunction Conv_StringToText = ObjectArray::FindObjectFast<UEFunction>("Conv_StringToText", EClassCastFlags::Function);

	UEProperty InStringProp = nullptr;
	UEProperty ReturnProp = nullptr;

	if (!Conv_StringToText)
	{
		Log::Warning("Conv_StringToText is invalid!");
		return;
	}

	for (UEProperty Prop : Conv_StringToText.GetProperties())
	{
		/* Func has 2 params, if the param is the return value assign to ReturnProp, else InStringProp*/
		if (Prop.HasPropertyFlags(EPropertyFlags::ReturnParm))
		{
			ReturnProp = Prop;
		}
		else
		{
			InStringProp = Prop;
		}
	}

	const int32 ParamSize = Conv_StringToText.GetStructSize();
	const int32 FTextSize = ReturnProp.GetSize();

	const int32 StringOffset = InStringProp.GetOffset();
	const int32 ReturnValueOffset = ReturnProp.GetOffset();

	Off::InSDK::Text::TextSize = FTextSize;


	/* Allocate and zero-initialize ParamStruct */
#pragma warning(disable: 6255)
	uint8_t* ParamPtr = static_cast<uint8_t*>(alloca(ParamSize));
	memset(ParamPtr, 0, ParamSize);

	/* Choose a, fairly random, string to later search for in FTextData */
	constexpr const wchar_t* StringText = L"ThisIsAGoodString!";
	constexpr int32 StringLength = (sizeof(L"ThisIsAGoodString!") / sizeof(wchar_t));
	constexpr int32 StringLengthBytes = (sizeof(L"ThisIsAGoodString!"));

	/* Initialize 'InString' in the ParamStruct */
	*reinterpret_cast<FString*>(ParamPtr + StringOffset) = StringText;

	/* This function is 'static' so the object on which we call it doesn't matter */
	ObjectArray::GetByIndex(0).ProcessEvent(Conv_StringToText, ParamPtr);

	uint8_t* FTextDataPtr = nullptr;

	/* Search for the first valid pointer inside of the FText and make the offset our 'TextDatOffset' */
	for (int32 i = 0; i < (FTextSize - sizeof(void*)); i += sizeof(void*))
	{
		void* PossibleTextDataPtr = *reinterpret_cast<void**>(ParamPtr + ReturnValueOffset + i);

		if (IsValidPtr(PossibleTextDataPtr))
		{
			FTextDataPtr = static_cast<uint8_t*>(PossibleTextDataPtr);
			Off::InSDK::Text::TextDatOffset = i;
			break;
		}
	}

	if (!FTextDataPtr)
	{
		Log::Error("'FTextDataPtr' could not be found!");
		return;
	}

	constexpr int32 MaxOffset = 0x50;
	constexpr int32 StartOffset = sizeof(void*); // FString::NumElements offset

	/* Search for a pointer pointing to a int32 Value (FString::NumElements) equal to StringLength */
	for (int32 i = StartOffset; i < MaxOffset; i += sizeof(int32))
	{
		wchar_t* PosibleStringPtr = *reinterpret_cast<wchar_t**>((FTextDataPtr + i) - sizeof(void*));
		const int32 PossibleLength = *reinterpret_cast<int32*>(FTextDataPtr + i);

		if (PossibleLength == StringLength && PosibleStringPtr && IsValidPtr(PosibleStringPtr) && memcmp(StringText, PosibleStringPtr, StringLengthBytes) == 0)
		{
			Off::InSDK::Text::InTextDataStringOffset = (i - sizeof(void*));
			break;
		}
	}

	Log::Info("Off::InSDK::Text::TextSize: 0x{:X}", Off::InSDK::Text::TextSize);
	Log::Info("Off::InSDK::Text::TextDatOffset: 0x{:X}", Off::InSDK::Text::TextDatOffset);
	Log::Info("Off::InSDK::Text::InTextDataStringOffset: 0x{:X}", Off::InSDK::Text::InTextDataStringOffset);
}

void Off::Init()
{
	auto OverwriteIfInvalidOffset = [](int32& Offset, int32 DefaultValue)
	{
		if (Offset == OffsetFinder::OffsetNotFound)
		{
			Log::Warning("Defaulting to offset: 0x{:X}", DefaultValue);
			Offset = DefaultValue;
		}
	};

	Off::UObject::Flags = OffsetFinder::FindUObjectFlagsOffset();
	OverwriteIfInvalidOffset(Off::UObject::Flags, sizeof(void*)); // Default to right after VTable
	Log::Info("Off::UObject::Flags: 0x{:X}", Off::UObject::Flags);

	Off::UObject::Index = OffsetFinder::FindUObjectIndexOffset();
	OverwriteIfInvalidOffset(Off::UObject::Index, (Off::UObject::Flags + sizeof(int32))); // Default to right after Flags
	Log::Info("Off::UObject::Index: 0x{:X}", Off::UObject::Index);

	Off::UObject::Class = OffsetFinder::FindUObjectClassOffset();
	OverwriteIfInvalidOffset(Off::UObject::Class, (Off::UObject::Index + sizeof(int32))); // Default to right after Index
	Log::Info("Off::UObject::Class: 0x{:X}", Off::UObject::Class);

	Off::UObject::Outer = OffsetFinder::FindUObjectOuterOffset();
	Log::Info("Off::UObject::Outer: 0x{:X}", Off::UObject::Outer);

	Off::UObject::Name = OffsetFinder::FindUObjectNameOffset();
	OverwriteIfInvalidOffset(Off::UObject::Name, (Off::UObject::Class + sizeof(void*))); // Default to right after Class
	Log::Info("Off::UObject::Name: 0x{:X}", Off::UObject::Name);

	OverwriteIfInvalidOffset(Off::UObject::Outer, (Off::UObject::Name + sizeof(int32) + sizeof(int32)));  // Default to right after Name

	OffsetFinder::InitFNameSettings();

	::NameArray::PostInit();

	// Castflags needs to stay here since the FindChildOffset() uses CastFlags
	Off::UClass::CastFlags = OffsetFinder::FindCastFlagsOffset();
	Log::Info("Off::UClass::CastFlags: 0x{:X}", Off::UClass::CastFlags);

	Off::UStruct::Children = OffsetFinder::FindChildOffset();
	Log::Info("Off::UStruct::Children: 0x{:X}", Off::UStruct::Children);

	Off::UField::Next = OffsetFinder::FindUFieldNextOffset();
	Log::Info("Off::UField::Next: 0x{:X}", Off::UField::Next);

	Off::UStruct::SuperStruct = OffsetFinder::FindSuperOffset();
	Log::Info("Off::UStruct::SuperStruct: 0x{:X}", Off::UStruct::SuperStruct);

	Off::UStruct::Size = OffsetFinder::FindStructSizeOffset();
	Log::Info("Off::UStruct::Size: 0x{:X}", Off::UStruct::Size);

	Off::UStruct::MinAlignment = OffsetFinder::FindMinAlignmentOffset();
	Log::Info("Off::UStruct::MinAlignment: 0x{:X}", Off::UStruct::MinAlignment);

	Off::UClass::CastFlags = OffsetFinder::FindCastFlagsOffset();
	Log::Info("Off::UClass::CastFlags: 0x{:X}", Off::UClass::CastFlags);

	// Castflags become available for use

	if (Settings::Internal::bUseFProperty)
	{
		Log::Info("Game uses FProperty system");

		Off::UStruct::ChildProperties = OffsetFinder::FindChildPropertiesOffset();
		Log::Info("Off::UStruct::ChildProperties: 0x{:X}", Off::UStruct::ChildProperties);

		OffsetFinder::FixupHardcodedOffsets(); // must be called after FindChildPropertiesOffset 

		Off::FField::Next = OffsetFinder::FindFFieldNextOffset();
		Log::Info("Off::FField::Next: 0x{:X}", Off::FField::Next);

		Off::FField::Class = OffsetFinder::FindFFieldClassOffset();
		Log::Info("Off::FField::Class: 0x{:X}", Off::FField::Class);

		// Comment out this line if you're crashing here and see if the NewFindFFieldNameOffset might work!
		Off::FField::Name = OffsetFinder::FindFFieldNameOffset();
		//Off::FField::Name = OffsetFinder::NewFindFFieldNameOffset();

		if (Off::FField::Name == OffsetFinder::OffsetNotFound)
			Off::FField::Name = OffsetFinder::NewFindFFieldNameOffset();

		Log::Info("Off::FField::Name: 0x{:X}", Off::FField::Name);

		/*
		* FNameSize might be wrong at this point of execution.
		* FField::Flags is not critical so a fix is only applied later in OffsetFinder::PostInitFNameSettings().
		*/
		Off::FField::Flags = Off::FField::Name + Off::InSDK::Name::FNameSize;
		Log::Info("Off::FField::Flags: 0x{:X}", Off::FField::Flags);

		Off::FField::EditorOnlyMetadata = OffsetFinder::FindFFieldEditorOnlyMetaDataOffset();
		if (Off::FField::EditorOnlyMetadata != OffsetFinder::OffsetNotFound)
			Log::Info("Off::FField::EditorOnlyMetadata: 0x{:X}", Off::FField::EditorOnlyMetadata);

		Off::FFieldClass::CastFlags = OffsetFinder::FindFieldClassCastFlagsOffset();
		OffsetFinder::FixupFieldClassOffsets();

		Log::Info("Off::FFieldClass::CastFlags: 0x{:X}", Off::FFieldClass::CastFlags);
	}

	Off::UStruct::StructBaseChain = OffsetFinder::FindStructBaseChainOffset();
	if (Off::UStruct::StructBaseChain != OffsetFinder::OffsetNotFound)
		Log::Info("Off::UStruct::StructBaseChain: 0x{:X}", Off::UStruct::StructBaseChain);

	Off::UClass::ClassDefaultObject = OffsetFinder::FindDefaultObjectOffset();
	Log::Info("Off::UClass::ClassDefaultObject: 0x{:X}", Off::UClass::ClassDefaultObject);

	Off::UClass::ImplementedInterfaces = OffsetFinder::FindImplementedInterfacesOffset();
	Log::Info("Off::UClass::ImplementedInterfaces: 0x{:X}", Off::UClass::ImplementedInterfaces);

	Off::UEnum::Names = OffsetFinder::FindEnumNamesOffset();
	Log::Info("Off::UEnum::Names: 0x{:X}", Off::UEnum::Names);

	Off::UEnum::UnderlyingType = OffsetFinder::FindEnumUnderlayingTypeOffset();

	if (Settings::Internal::bHasUnderlayingTypeInUEnum)
		Log::Info("Off::UEnum::UnderlyingType: 0x{:X}", Off::UEnum::UnderlyingType);

	Off::UFunction::FunctionFlags = OffsetFinder::FindFunctionFlagsOffset();
	Log::Info("Off::UFunction::FunctionFlags: 0x{:X}", Off::UFunction::FunctionFlags);

	Off::UFunction::ExecFunction = OffsetFinder::FindFunctionNativeFuncOffset();
	Log::Info("Off::UFunction::ExecFunction: 0x{:X}", Off::UFunction::ExecFunction);

	Off::Property::ElementSize = OffsetFinder::FindElementSizeOffset();
	Log::Info("Off::Property::ElementSize: 0x{:X}", Off::Property::ElementSize);

	Off::Property::ArrayDim = OffsetFinder::FindArrayDimOffset();
	Log::Info("Off::Property::ArrayDim: 0x{:X}", Off::Property::ArrayDim);

	Off::Property::Offset_Internal = OffsetFinder::FindOffsetInternalOffset();
	Log::Info("Off::Property::Offset_Internal: 0x{:X}", Off::Property::Offset_Internal);

	Off::Property::PropertyFlags = OffsetFinder::FindPropertyFlagsOffset();
	Log::Info("Off::Property::PropertyFlags: 0x{:X}", Off::Property::PropertyFlags);

	Off::BoolProperty::Base = OffsetFinder::FindBoolPropertyBaseOffset();
	Log::Info("UBoolProperty::Base: 0x{:X}", Off::BoolProperty::Base);

	Off::EnumProperty::Base = OffsetFinder::FindEnumPropertyBaseOffset();
	Log::Info("Off::EnumProperty::Base: 0x{:X}", Off::EnumProperty::Base);


	if (Off::EnumProperty::Base == OffsetFinder::OffsetNotFound)
	{
		Off::InSDK::Properties::PropertySize = Off::BoolProperty::Base;
		Off::EnumProperty::Base = Off::BoolProperty::Base;
	}
	else
	{
		Off::InSDK::Properties::PropertySize = Off::EnumProperty::Base;
	}

	Log::Info("UPropertySize: 0x{:X}", Off::InSDK::Properties::PropertySize);

	Off::ObjectProperty::PropertyClass = OffsetFinder::FindObjectPropertyClassOffset();
	Log::Info("Off::ObjectProperty::PropertyClass: 0x{:X}", Off::ObjectProperty::PropertyClass);
	OverwriteIfInvalidOffset(Off::ObjectProperty::PropertyClass, Off::InSDK::Properties::PropertySize);

	Off::ByteProperty::Enum = OffsetFinder::FindBytePropertyEnumOffset();
	OverwriteIfInvalidOffset(Off::ByteProperty::Enum, Off::InSDK::Properties::PropertySize);
	Log::Info("Off::ByteProperty::Enum: 0x{:X}", Off::ByteProperty::Enum);

	Off::StructProperty::Struct = OffsetFinder::FindStructPropertyStructOffset();
	OverwriteIfInvalidOffset(Off::StructProperty::Struct, Off::InSDK::Properties::PropertySize);
	Log::Info("Off::StructProperty::Struct: 0x{:X}", Off::StructProperty::Struct);

	Off::DelegateProperty::SignatureFunction = OffsetFinder::FindDelegatePropertySignatureFunctionOffset();
	OverwriteIfInvalidOffset(Off::DelegateProperty::SignatureFunction, Off::InSDK::Properties::PropertySize);
	Log::Info("Off::DelegateProperty::SignatureFunction: 0x{:X}", Off::DelegateProperty::SignatureFunction);

	Off::ArrayProperty::Inner = OffsetFinder::FindInnerTypeOffset(Off::InSDK::Properties::PropertySize);
	Log::Info("Off::ArrayProperty::Inner: 0x{:X}", Off::ArrayProperty::Inner);

	Off::SetProperty::ElementProp = OffsetFinder::FindSetPropertyBaseOffset(Off::InSDK::Properties::PropertySize);
	Log::Info("Off::SetProperty::ElementProp: 0x{:X}", Off::SetProperty::ElementProp);

	Off::MapProperty::Base = OffsetFinder::FindMapPropertyBaseOffset(Off::InSDK::Properties::PropertySize);
	Log::Info("Off::MapProperty::Base: 0x{:X}", Off::MapProperty::Base);

	Off::InSDK::ULevel::Actors = OffsetFinder::FindLevelActorsOffset();
	Log::Info("Off::InSDK::ULevel::Actors: 0x{:X}", Off::InSDK::ULevel::Actors);

	Off::InSDK::UDataTable::RowMap = OffsetFinder::FindDatatableRowMapOffset();
	Log::Info("Off::InSDK::UDataTable::RowMap: 0x{:X}", Off::InSDK::UDataTable::RowMap);

	OffsetFinder::PostInitFNameSettings();

	Off::FieldPathProperty::FieldClass = Off::InSDK::Properties::PropertySize;
	Off::OptionalProperty::ValueProperty = Off::InSDK::Properties::PropertySize;

	Off::ClassProperty::MetaClass = Off::ObjectProperty::PropertyClass + sizeof(void*); //0x8 inheritance from ObjectProperty

	Off::FInstancedStruct::ScriptStruct = 0x00;
	Off::FInstancedStruct::StructMemory = Off::FInstancedStruct::ScriptStruct + sizeof(void*);
}

void PropertySizes::Init()
{
	InitTDelegateSize();
	InitFFieldPathSize();
	InitTMulticastInlineDelegateSize();
}

void PropertySizes::InitTDelegateSize()
{
	/* If the AudioComponent class or the OnQueueSubtitles member weren't found, fallback to looping GObjects and looking for a Delegate. */
	auto OnPropertyNotFound = [&]() -> void
	{
		for (UEObject Obj : ObjectArray())
		{
			if (!Obj.IsA(EClassCastFlags::Struct))
				continue;

			for (UEProperty Prop : Obj.Cast<UEClass>().GetProperties())
			{
				if (Prop.IsA(EClassCastFlags::DelegateProperty))
				{
					PropertySizes::DelegateProperty = Prop.GetSize();
					return;
				}
			}
		}
	};

	const UEClass AudioComponentClass = ObjectArray::FindClassFast("AudioComponent");

	if (!AudioComponentClass)
		return OnPropertyNotFound();

	const UEProperty OnQueueSubtitlesProp = AudioComponentClass.FindMember("OnQueueSubtitles", EClassCastFlags::DelegateProperty);

	if (!OnQueueSubtitlesProp)
		return OnPropertyNotFound();

	PropertySizes::DelegateProperty = OnQueueSubtitlesProp.GetSize();
}

void PropertySizes::InitFFieldPathSize()
{
	if (!Settings::Internal::bUseFProperty)
		return;

	/* If the SetFieldPathPropertyByName function or the Value parameter weren't found, fallback to looping GObjects and looking for a Delegate. */
	auto OnPropertyNotFound = [&]() -> void
	{
		for (UEObject Obj : ObjectArray())
		{
			if (!Obj.IsA(EClassCastFlags::Struct))
				continue;

			for (UEProperty Prop : Obj.Cast<UEClass>().GetProperties())
			{
				if (Prop.IsA(EClassCastFlags::FieldPathProperty))
				{
					PropertySizes::FieldPathProperty = Prop.GetSize();
					return;
				}
			}
		}
	};

	const UEFunction SetFieldPathPropertyByNameFunc = ObjectArray::FindObjectFast<UEFunction>("SetFieldPathPropertyByName", EClassCastFlags::Function);

	if (!SetFieldPathPropertyByNameFunc)
		return OnPropertyNotFound();

	const UEProperty ValueParamProp = SetFieldPathPropertyByNameFunc.FindMember("Value", EClassCastFlags::FieldPathProperty);

	if (!ValueParamProp)
		return OnPropertyNotFound();

	PropertySizes::FieldPathProperty = ValueParamProp.GetSize();
}

void PropertySizes::InitTMulticastInlineDelegateSize()
{
	/* If the AudioComponent class or the OnQueueSubtitles member weren't found, fallback to looping GObjects and looking for a Delegate. */
	auto OnPropertyNotFound = [&]() -> void
		{
			for (UEObject Obj : ObjectArray())
			{
				if (!Obj.IsA(EClassCastFlags::Struct))
					continue;

				for (UEProperty Prop : Obj.Cast<UEClass>().GetProperties())
				{
					if (Prop.IsA(EClassCastFlags::MulticastInlineDelegateProperty))
					{
						PropertySizes::DelegateProperty = Prop.GetSize();
						return;
					}
				}
			}
		};

	const UEClass EmitterClass = ObjectArray::FindClassFast("Emitter");

	if (!EmitterClass)
		return OnPropertyNotFound();

	const UEProperty OnParticleSpawn = EmitterClass.FindMember("OnParticleSpawn", EClassCastFlags::MulticastDelegateProperty);

	if (!OnParticleSpawn)
		return OnPropertyNotFound();

	PropertySizes::MulticastInlineDelegateProperty = OnParticleSpawn.GetSize();
}