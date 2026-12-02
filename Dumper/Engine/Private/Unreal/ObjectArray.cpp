
#include <fstream>
#include <format>
#include <filesystem>
#include <array>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <excpt.h>

#include "Unreal/ObjectArray.h"
#include "OffsetFinder/Offsets.h"
#include "Utils.h"
#include "Logging/Log.h"

#include "Platform.h"


namespace fs = std::filesystem;

constexpr inline std::array FFixedUObjectArrayLayouts =
{
	FFixedUObjectArrayLayout // Default UE4.11 - UE4.19
	{
		.ObjectsOffset = 0x0,								// 0x00
		.MaxObjectsOffset = sizeof(void*),					// 0x08
		.NumObjectsOffset = sizeof(void*) + sizeof(int)		// 0x0C
	}
};

constexpr inline std::array FChunkedFixedUObjectArrayLayouts =
{
	FChunkedFixedUObjectArrayLayout // Default UE4.20 - UE5.7
	{
		.ObjectsOffset = 0x00,
		.MaxElementsOffset = 0x10,
		.NumElementsOffset = 0x14,
		.MaxChunksOffset = 0x18,
		.NumChunksOffset = 0x1C,
	},
	FChunkedFixedUObjectArrayLayout // UE5.8 Developement Build
	{
		.ObjectsOffset = 0x00, 
		.MaxElementsOffset = 0x0C,
		.NumElementsOffset = 0x08,
		.MaxChunksOffset = 0x14,
		.NumChunksOffset = 0x10,
	},
	FChunkedFixedUObjectArrayLayout // Back4Blood
	{
		.ObjectsOffset = 0x10, // last
		.MaxElementsOffset = 0x00,
		.NumElementsOffset = 0x04,
		.MaxChunksOffset = 0x08,
		.NumChunksOffset = 0x0C,
	},
	FChunkedFixedUObjectArrayLayout // Mutliversus
	{
		.ObjectsOffset = 0x18,
		.MaxElementsOffset = 0x10,
		.NumElementsOffset = 0x00, // first
		.MaxChunksOffset = 0x14,
		.NumChunksOffset = 0x20,
	},
	FChunkedFixedUObjectArrayLayout // MindsEye
	{
		.ObjectsOffset = 0x18,
		.MaxElementsOffset = 0x00, // first
		.NumElementsOffset = 0x14,
		.MaxChunksOffset = 0x10,
		.NumChunksOffset = 0x04,
	},
	FChunkedFixedUObjectArrayLayout // UE5.7 variant observed in Mistfall Hunter
	{
		.ObjectsOffset = 0x10,
		.MaxElementsOffset = 0x20,
		.NumElementsOffset = 0x24,
		.MaxChunksOffset = 0x04,
		.NumChunksOffset = 0x08,
	}
};

bool IsAddressValidGObjects(const uintptr_t Address, const FFixedUObjectArrayLayout& Layout)
{
	/* It is assumed that the FUObjectItem layout is constant amongst all games using FFixedUObjectArray for ObjObjects. */
	struct FUObjectItem
	{
		void* Object;
		uint8_t Pad[sizeof(void*) * 2];
	};

	void* Objects = *reinterpret_cast<void**>(Address + Layout.ObjectsOffset);
	const int32 MaxElements = *reinterpret_cast<const int32*>(Address + Layout.MaxObjectsOffset);
	const int32 NumElements = *reinterpret_cast<const int32*>(Address + Layout.NumObjectsOffset);

	FUObjectItem* ObjectsButDecrypted = reinterpret_cast<FUObjectItem*>(ObjectArray::DecryptPtr(Objects));

	if (NumElements > MaxElements)
		return false;

	if (MaxElements > 0x400000)
		return false;

	if (NumElements < 0x1000)
		return false;

	if (Platform::IsBadReadPtr(ObjectsButDecrypted))
		return false;

	if (Platform::IsBadReadPtr(ObjectsButDecrypted[5].Object))
		return false;

	const uintptr_t FifthObject = reinterpret_cast<uintptr_t>(ObjectsButDecrypted[0x5].Object);
	const int32 IndexOfFithobject = *reinterpret_cast<int32_t*>(FifthObject + sizeof(void*) + sizeof(int32)); // FifthObject -> InternalIndex

	if (IndexOfFithobject != 0x5)
		return false;

	return true;
}

bool IsAddressValidGObjects(const uintptr_t Address, const FChunkedFixedUObjectArrayLayout& Layout)
{
	void* Objects = *reinterpret_cast<void**>(Address + Layout.ObjectsOffset);
	const int32 MaxElements = *reinterpret_cast<const int32*>(Address + Layout.MaxElementsOffset);
	const int32 NumElements = *reinterpret_cast<const int32*>(Address + Layout.NumElementsOffset);
	const int32 MaxChunks   = *reinterpret_cast<const int32*>(Address + Layout.MaxChunksOffset);
	const int32 NumChunks   = *reinterpret_cast<const int32*>(Address + Layout.NumChunksOffset);

	void** ObjectsPtrButDecrypted = reinterpret_cast<void**>(ObjectArray::DecryptPtr(Objects));

	if (NumChunks > 0x14 || NumChunks < 0x1)
		return false;

	if (MaxChunks > 0x5FF || MaxChunks < 0x6)
		return false;

	if (NumElements <= 0x800 || MaxElements <= 0x10000)
		return false;

	if (NumElements > MaxElements || NumChunks > MaxChunks)
		return false;

	if ((MaxElements % 0x10) != 0)
		return false;

	const int32_t ElementsPerChunk = MaxElements / MaxChunks;

	if ((ElementsPerChunk % 0x10) != 0)
		return false;

	if (ElementsPerChunk < 0x8000 || ElementsPerChunk > 0x80000)
		return false;

	const bool bNumChunksFitsNumElements = ((NumElements / ElementsPerChunk) + 1) == NumChunks;

	if (!bNumChunksFitsNumElements)
		return false;

	const bool bMaxChunksFitsMaxElements = (MaxElements / ElementsPerChunk) == MaxChunks;

	if (!bMaxChunksFitsMaxElements)
		return false;

	if (!ObjectsPtrButDecrypted || Platform::IsBadReadPtr(ObjectsPtrButDecrypted))
		return false;

	for (int i = 0; i < NumChunks; i++)
	{
		if (!ObjectsPtrButDecrypted[i] || Platform::IsBadReadPtr(ObjectsPtrButDecrypted[i]))
			return false;
	}

	return true;
}


void ObjectArray::InitializeFUObjectItem(uint8_t* FirstItemPtr)
{
	for (int i = 0x0; i < 0x20; i += 4)
	{
		if (!Platform::IsBadReadPtr(*reinterpret_cast<uint8_t**>(FirstItemPtr + i)))
		{
			FUObjectItemInitialOffset = i;
			break;
		}
	}

	for (int i = FUObjectItemInitialOffset + sizeof(void*); i <= 0x38; i += 4)
	{
		void* SecondObject = *reinterpret_cast<uint8**>(FirstItemPtr + i);
		void* ThirdObject  = *reinterpret_cast<uint8**>(FirstItemPtr + (i * 2) - FUObjectItemInitialOffset);

		if (!Platform::IsBadReadPtr(SecondObject) && !Platform::IsBadReadPtr(*reinterpret_cast<void**>(SecondObject)) &&
			!Platform::IsBadReadPtr(ThirdObject) && !Platform::IsBadReadPtr(*reinterpret_cast<void**>(ThirdObject)))
		{
			SizeOfFUObjectItem = i - FUObjectItemInitialOffset;
			break;
		}
	}

	Off::InSDK::ObjArray::FUObjectItemInitialOffset = FUObjectItemInitialOffset;
	Off::InSDK::ObjArray::FUObjectItemSize = SizeOfFUObjectItem;

	Log::Info("Off::InSDK::ObjArray::FUObjectItemSize: 0x{:X}", Off::InSDK::ObjArray::FUObjectItemSize);
}

namespace
{
	/* The game can free an object while it is read, so these reads are protected (same as the copies in Snapshot.cpp). */
	bool TryRead(void* Destination, const void* Source, size_t Size)
	{
		__try
		{
			std::memcpy(Destination, Source, Size);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	/*
	* Offsets of the FWeakObjectPtr values in a struct, its supers and its struct members: weak object properties, and soft and lazy
	* object properties, which start with the FWeakObjectPtr of the object they resolved to (TPersistentObjectPtr::WeakPtr).
	* Worked out once per struct.
	*/
	class FWeakObjectPtrOffsets
	{
	private:
		/* Deeper than any real chain of supers and struct members, stops a corrupted one. */
		static constexpr int32 MaxDepth = 0x20;
		static constexpr size_t MaxOffsets = 0x40;

	private:
		std::unordered_map<const void*, std::vector<int32>> OffsetsByStruct;

	public:
		const std::vector<int32>& Get(const UEStruct Struct, int32 Depth = 0)
		{
			if (const auto It = OffsetsByStruct.find(Struct.GetAddress()); It != OffsetsByStruct.end())
				return It->second;

			std::vector<int32> Offsets;

			/* The class pointer of an object (depth 0) is checked once, the structs it leads to are reflection data. */
			if (Depth < MaxDepth && (Depth > 0 || !Platform::IsBadReadPtr(Struct.GetAddress())))
			{
				if (const UEStruct Super = Struct.GetSuper())
					Offsets = Get(Super, Depth + 1);

				for (const UEProperty Property : Struct.GetProperties())
				{
					const EClassCastFlags CastFlags = Property.GetCastFlags();
					const int32 Offset = Property.GetOffset();

					if ((CastFlags & EClassCastFlags::WeakObjectProperty) || (CastFlags & EClassCastFlags::SoftObjectProperty) || (CastFlags & EClassCastFlags::LazyObjectProperty))
					{
						Offsets.push_back(Offset);
					}
					else if (CastFlags & EClassCastFlags::StructProperty)
					{
						if (const UEStruct Inner = Property.Cast<UEStructProperty>().GetUnderlayingStruct())
						{
							for (const int32 InnerOffset : Get(Inner, Depth + 1))
								Offsets.push_back(Offset + InnerOffset);
						}
					}
				}
			}

			if (Offsets.size() > MaxOffsets)
				Offsets.resize(MaxOffsets);

			return OffsetsByStruct.emplace(Struct.GetAddress(), std::move(Offsets)).first->second;
		}
	};
}

void ObjectArray::InitializeFUObjectItemSerialNumber()
{
	/* FUObjectArray::START_SERIAL_NUMBER (UObjectArray.h, UE4.13 to UE5.9): serial numbers the engine gives are above it, 0 means none was given. */
	constexpr int32 StartSerialNumber = 1000;

	constexpr int32 MaxItemSize = 0x40;
	constexpr int32 Int32Size = sizeof(int32);
	constexpr int32 PointerSize = sizeof(void*);

	/* Distinct weak pointers that must agree on the offset, and the number after which the search stops. */
	constexpr int32 MinAgreeingSamples = 0x8;
	constexpr int32 MaxMatchingSamples = 0x40;

	struct FWeakObjectPtr
	{
		int32 ObjectIndex;
		int32 ObjectSerialNumber;
	};

	const int32 ItemSize = static_cast<int32>(SizeOfFUObjectItem);
	const int32 ObjectOffset = static_cast<int32>(FUObjectItemInitialOffset);
	const int32 NumObjects = Num();

	/* Address of the item at 'Index' (0 <= Index < Num()), as in the SDK: decrypted array, then the chunk for a chunked one. */
	auto GetItem = [](int32 Index) -> const uint8*
	{
		uint8* Objects = DecryptPtr(*reinterpret_cast<uint8**>(GObjects + Off::FUObjectArray::GetObjectsOffset()));

		if (!Off::FUObjectArray::bIsChunked)
			return Objects + (Index * SizeOfFUObjectItem);

		const uint8* Chunk = reinterpret_cast<uint8**>(Objects)[Index / NumElementsPerChunk];

		return Chunk ? Chunk + ((Index % NumElementsPerChunk) * SizeOfFUObjectItem) : nullptr;
	};

	/* Number of samples whose serial number is the int32 at each offset of the item. */
	std::array<int32, MaxItemSize / Int32Size> NumMatchesPerOffset = {};
	int32 NumMatchingSamples = 0;

	FWeakObjectPtrOffsets WeakObjectPtrOffsets;
	std::unordered_set<uint64> TestedSamples;

	const bool bCanReadItems = (ObjectOffset + PointerSize) <= ItemSize && ItemSize <= MaxItemSize && (!Off::FUObjectArray::bIsChunked || NumElementsPerChunk > 0);

	for (int32 i = 0; bCanReadItems && i < NumObjects && NumMatchingSamples < MaxMatchingSamples; i++)
	{
		const uint8* Object = static_cast<const uint8*>(GetByIndex(i).GetAddress());
		void* Class = nullptr;

		if (!Object || !TryRead(&Class, Object + Off::UObject::Class, sizeof(Class)) || !Class)
			continue;

		const std::vector<int32>& Offsets = WeakObjectPtrOffsets.Get(UEStruct(Class));

		if (Offsets.empty())
			continue;

		const int32 ObjectSize = UEStruct(Class).GetStructSize();

		for (const int32 Offset : Offsets)
		{
			FWeakObjectPtr WeakPtr;

			if (Offset < 0 || Offset > (ObjectSize - static_cast<int32>(sizeof(WeakPtr))) || !TryRead(&WeakPtr, Object + Offset, sizeof(WeakPtr)))
				continue;

			/* Null or unresolved pointers have no serial number. */
			if (WeakPtr.ObjectSerialNumber <= StartSerialNumber || WeakPtr.ObjectIndex < 0 || WeakPtr.ObjectIndex >= NumObjects)
				continue;

			/* Many pointers point to the same object: each pair is one sample. */
			if (!TestedSamples.insert((static_cast<uint64>(WeakPtr.ObjectIndex) << 32) | static_cast<uint32>(WeakPtr.ObjectSerialNumber)).second)
				continue;

			const uint8* Item = GetItem(WeakPtr.ObjectIndex);
			alignas(void*) uint8 ItemCopy[MaxItemSize];

			/* A free slot has no serial number. */
			if (!Item || !TryRead(ItemCopy, Item, ItemSize) || !*reinterpret_cast<void**>(ItemCopy + ObjectOffset))
				continue;

			bool bMatches = false;

			/* Every int32 of the item but the object pointer. A pointer to a freed object whose slot was reused matches nothing. */
			for (int32 ItemOffset = 0; (ItemOffset + Int32Size) <= ItemSize; ItemOffset += Int32Size)
			{
				if (ItemOffset >= ObjectOffset && ItemOffset < (ObjectOffset + PointerSize))
					continue;

				if (*reinterpret_cast<const int32*>(ItemCopy + ItemOffset) == WeakPtr.ObjectSerialNumber)
				{
					NumMatchesPerOffset[ItemOffset / Int32Size]++;
					bMatches = true;
				}
			}

			if (bMatches)
				NumMatchingSamples++;
		}
	}

	int32 BestOffset = -1;
	int32 NumBestMatches = 0;
	int32 NumSecondMatches = 0;

	for (int32 i = 0; i < static_cast<int32>(NumMatchesPerOffset.size()); i++)
	{
		if (NumMatchesPerOffset[i] > NumBestMatches)
		{
			NumSecondMatches = NumBestMatches;
			NumBestMatches = NumMatchesPerOffset[i];
			BestOffset = i * Int32Size;
		}
		else if (NumMatchesPerOffset[i] > NumSecondMatches)
		{
			NumSecondMatches = NumMatchesPerOffset[i];
		}
	}

	/* Several distinct pointers agree and no other offset comes close: a wrong offset would be worse than none. */
	if (NumBestMatches >= MinAgreeingSamples && (NumSecondMatches * 8) <= NumBestMatches)
	{
		Off::InSDK::ObjArray::FUObjectItemSerialNumberOffset = BestOffset;
		Log::Info("Off::InSDK::ObjArray::FUObjectItemSerialNumberOffset: 0x{:X}", Off::InSDK::ObjArray::FUObjectItemSerialNumberOffset);
		return;
	}

	Log::Warning("FUObjectItem::SerialNumber wasn't found, FWeakObjectPtr::Get() in the SDK doesn't compare serial numbers!");
}

void ObjectArray::InitDecryption(uint8_t* (*DecryptionFunction)(void* ObjPtr), const char* DecryptionLambdaAsStr)
{
	DecryptPtr = DecryptionFunction;
	DecryptionLambdaStr = DecryptionLambdaAsStr;
}


/* We don't speak about this function... */
void ObjectArray::Init(bool bScanAllMemory, const char* const ModuleName)
{
	if (!bScanAllMemory)
	{
		Log::Info("Searching for GObjects...");
	}

	auto MatchesAnyLayout = []<typename ArrayLayoutType, size_t Size>(const std::array<ArrayLayoutType, Size>& ObjectArrayLayouts, uintptr_t Address)
	{
		for (const ArrayLayoutType& Layout : ObjectArrayLayouts)
		{
			if (!IsAddressValidGObjects(Address, Layout))
				continue;

			if constexpr (std::is_same_v<ArrayLayoutType, FFixedUObjectArrayLayout>)
			{
				Off::FUObjectArray::bIsChunked = false;
				Off::FUObjectArray::FixedLayout = Layout;
			}
			else
			{
				Off::FUObjectArray::bIsChunked = true;
				Off::FUObjectArray::ChunkedFixedLayout = Layout;
			}

			return true;
		}
		
		return false;
	};

	bool bIsGObjectsChunked = false;
	auto IsAddressValidGObjects = [MatchesAnyLayout, &bIsGObjectsChunked](const void* CurrentAddress) -> bool
	{
		//std::cerr << "checking addr: " << CurrentAddress << "\n";
		if (MatchesAnyLayout(FFixedUObjectArrayLayouts, reinterpret_cast<uintptr_t>(CurrentAddress)))
		{
			bIsGObjectsChunked = false;
			return true;
		}
		else if (MatchesAnyLayout(FChunkedFixedUObjectArrayLayouts, reinterpret_cast<uintptr_t>(CurrentAddress)))
		{
			bIsGObjectsChunked = true;
			return true;
		}

		return false;
	};

	void* GObjectsAddress = nullptr;

	if (bScanAllMemory)
	{
		GObjectsAddress = Platform::IterateAllSectionsWithCallback(IsAddressValidGObjects, 0x4, 0x50, ModuleName);
	}
	else
	{
		GObjectsAddress = Platform::IterateSectionWithCallback(Platform::GetSectionInfo(".data"), IsAddressValidGObjects, 0x4, 0x50);
	}


	if (GObjectsAddress)
	{
		if (!bIsGObjectsChunked)
		{
			GObjects = static_cast<uint8*>(GObjectsAddress);
			NumElementsPerChunk = -1;

			Off::InSDK::ObjArray::GObjects = Platform::GetOffset(GObjectsAddress);

			Log::Success("Found FFixedUObjectArray GObjects at offset 0x{:X}", Off::InSDK::ObjArray::GObjects);

			ByIndex = [](void* ObjectsArray, int32 Index, uint32 FUObjectItemSize, uint32 FUObjectItemOffset, uint32 PerChunk) -> void*
			{
				if (Index < 0 || Index >= Num())
					return nullptr;

				uint8_t* ChunkPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(ObjectsArray));

				return *reinterpret_cast<void**>(ChunkPtr + FUObjectItemOffset + (Index * FUObjectItemSize));
			};

			uint8_t* FirstItem = DecryptPtr(*reinterpret_cast<uint8_t**>(GObjects + Off::FUObjectArray::GetObjectsOffset()));

			ObjectArray::InitializeFUObjectItem(FirstItem);
		}
		else
		{
			GObjects = static_cast<uint8*>(GObjectsAddress);
			
			NumElementsPerChunk = Max() / MaxChunks();
			Off::InSDK::ObjArray::ChunkSize = NumElementsPerChunk;

			SizeOfFUObjectItem = sizeof(void*) + sizeof(int32) + sizeof(int32);
			FUObjectItemInitialOffset = 0x0;

			Off::InSDK::ObjArray::GObjects = Platform::GetOffset(GObjectsAddress);

			Log::Success("Found FChunkedFixedUObjectArray GObjects at offset 0x{:X}", Off::InSDK::ObjArray::GObjects);

			ByIndex = [](void* ObjectsArray, int32 Index, uint32 FUObjectItemSize, uint32 FUObjectItemOffset, uint32 PerChunk) -> void*
			{
				if (Index < 0 || Index >= Num())
					return nullptr;

				const int32 ChunkIndex = Index / PerChunk;
				const int32 InChunkIdx = Index % PerChunk;

				uint8_t* ChunkPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(ObjectsArray));

				uint8_t* Chunk = reinterpret_cast<uint8_t**>(ChunkPtr)[ChunkIndex];
				uint8_t* ItemPtr = Chunk + (InChunkIdx * FUObjectItemSize);

				return *reinterpret_cast<void**>(ItemPtr + FUObjectItemOffset);
			};
			
			uint8_t* ChunksPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(GObjects + Off::FUObjectArray::GetObjectsOffset()));

			ObjectArray::InitializeFUObjectItem(*reinterpret_cast<uint8_t**>(ChunksPtr));
		}

		return;
	}

	if (!bScanAllMemory)
	{
		ObjectArray::Init(true);
		return;
	}

	if (GObjects == nullptr)
	{
		Log::Error("GObjects couldn't be found, please overwrite the offset in Generator.cpp.");
		Sleep(10000);
		exit(1);
	}
}

void ObjectArray::Init(int32 GObjectsOffset, const FFixedUObjectArrayLayout& ObjectArrayLayout, const char* const ModuleName)
{
	GObjects = reinterpret_cast<uint8_t*>(Platform::GetModuleBase(ModuleName) + GObjectsOffset);
	Off::InSDK::ObjArray::GObjects = GObjectsOffset;

	Log::Info("GObjects: 0x{:X}", reinterpret_cast<uintptr_t>(GObjects));

	Off::FUObjectArray::bIsChunked = false;
	Off::FUObjectArray::FixedLayout = ObjectArrayLayout.IsValid() ? ObjectArrayLayout : FFixedUObjectArrayLayouts[0];

	ByIndex = [](void* ObjectsArray, int32 Index, uint32 FUObjectItemSize, uint32 FUObjectItemOffset, uint32 PerChunk) -> void*
	{
		if (Index < 0 || Index >= Num())
			return nullptr;

		uint8_t* ChunkPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(ObjectsArray));

		return *reinterpret_cast<void**>(ChunkPtr + FUObjectItemOffset + (Index * FUObjectItemSize));
	};

	/* The first item, not the first object: the item layout is detected from it. */
	uint8_t* FirstItem = DecryptPtr(*reinterpret_cast<uint8_t**>(GObjects + Off::FUObjectArray::GetObjectsOffset()));

	Log::Success("Overwrote FFixedUObjectArray GObjects to offset 0x{:X}", Off::InSDK::ObjArray::GObjects);

	ObjectArray::InitializeFUObjectItem(FirstItem);
}

void ObjectArray::Init(int32 GObjectsOffset, int32 ElementsPerChunk, const FChunkedFixedUObjectArrayLayout& ObjectArrayLayout, const char* const ModuleName)
{
	GObjects = reinterpret_cast<uint8_t*>(Platform::GetModuleBase(ModuleName) + GObjectsOffset);
	Off::InSDK::ObjArray::GObjects = GObjectsOffset;

	Off::FUObjectArray::bIsChunked = true;
	Off::FUObjectArray::ChunkedFixedLayout = ObjectArrayLayout.IsValid() ? ObjectArrayLayout : FChunkedFixedUObjectArrayLayouts[0];

	NumElementsPerChunk = ElementsPerChunk;
	Off::InSDK::ObjArray::ChunkSize = ElementsPerChunk;

	ByIndex = [](void* ObjectsArray, int32 Index, uint32 FUObjectItemSize, uint32 FUObjectItemOffset, uint32 PerChunk) -> void*
	{
		if (Index < 0 || Index >= Num())
			return nullptr;

		const int32 ChunkIndex = Index / PerChunk;
		const int32 InChunkIdx = Index % PerChunk;

		uint8_t* ChunkPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(ObjectsArray));

		uint8_t* Chunk = reinterpret_cast<uint8_t**>(ChunkPtr)[ChunkIndex];
		uint8_t* ItemPtr = Chunk + (InChunkIdx * FUObjectItemSize);

		return *reinterpret_cast<void**>(ItemPtr + FUObjectItemOffset);
	};

	uint8_t* ChunksPtr = DecryptPtr(*reinterpret_cast<uint8_t**>(GObjects + Off::FUObjectArray::GetObjectsOffset()));

	Log::Success("Overwrote FChunkedFixedUObjectArray GObjects to offset 0x{:X}", Off::InSDK::ObjArray::GObjects);

	ObjectArray::InitializeFUObjectItem(*reinterpret_cast<uint8_t**>(ChunksPtr));
}

namespace
{
	/* Appends the listing lines of one object, and of its properties if asked, to Out. */
	void FormatObjectLines(std::string& Out, UEObject Object, bool bWithPathname, bool bWithProperties)
	{
		std::format_to(std::back_inserter(Out), "[{:08X}] {{{}}} {}\n", Object.GetIndex(), Object.GetAddress(), bWithPathname ? Object.GetPathName() : Object.GetFullName());

		if (bWithProperties && Object.IsA(EClassCastFlags::Struct))
		{
			for (UEProperty Prop : Object.Cast<UEStruct>().GetProperties())
			{
				std::format_to(std::back_inserter(Out), "[{:08X}] {{{}}}     {} {}\n", Prop.GetOffset(), Prop.GetAddress(), Prop.GetPropClassName(), Prop.GetName());
			}
		}
	}

	/*
	* The game can free an object while the listing reads it: the access violation is handled here, before the translator of the
	* error boundary, and the temporaries of FormatObjectLines() are destroyed by the unwinding (/EHa). The game's memory is read
	* while the arguments of a line are evaluated, so Out is never left in the middle of an append.
	*/
	bool TryFormatObjectLines(std::string& Out, UEObject Object, bool bWithPathname, bool bWithProperties)
	{
		__try
		{
			FormatObjectLines(Out, Object, bWithPathname, bWithProperties);
			return true;
		}
		__except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
		{
			return false;
		}
	}

	/* Writes the lines of every object an object at a time, skips the objects that fault. Returns the number skipped. */
	int32 WriteObjectListing(std::ofstream& DumpStream, bool bWithPathname, bool bWithProperties)
	{
		std::string Lines;
		int32 NumSkipped = 0;

		for (UEObject Object : ObjectArray())
		{
			Lines.clear();

			if (!TryFormatObjectLines(Lines, Object, bWithPathname, bWithProperties))
			{
				NumSkipped++;
				continue;
			}

			DumpStream << Lines;
		}

		return NumSkipped;
	}
}

void ObjectArray::DumpObjects(const fs::path& Path, bool bWithPathname)
{
	std::ofstream DumpStream(Path / "GObjects-Dump.txt");

	DumpStream << "Object dump by DumperX\n\n";
	DumpStream << (!Settings::Generator::GameVersion.empty() && !Settings::Generator::GameName.empty() ? (Settings::Generator::GameVersion + '-' + Settings::Generator::GameName) + "\n\n" : "");
	DumpStream << "Count: " << Num() << "\n\n\n";

	const int32 NumSkipped = WriteObjectListing(DumpStream, bWithPathname, false);

	DumpStream.close();

	if (NumSkipped > 0)
		Log::Warning("{} object(s) could not be read and are missing from GObjects-Dump.txt: the game freed them during the dump.", NumSkipped);
}

void ObjectArray::DumpObjectsWithProperties(const fs::path& Path, bool bWithPathname)
{
	std::ofstream DumpStream(Path / "GObjects-Dump-WithProperties.txt");

	DumpStream << "Object dump by DumperX\n\n";
	DumpStream << (!Settings::Generator::GameVersion.empty() && !Settings::Generator::GameName.empty() ? (Settings::Generator::GameVersion + '-' + Settings::Generator::GameName) + "\n\n" : "");
	DumpStream << "Count: " << Num() << "\n\n\n";

	const int32 NumSkipped = WriteObjectListing(DumpStream, bWithPathname, true);

	DumpStream.close();

	if (NumSkipped > 0)
		Log::Warning("{} object(s) could not be read and are missing from GObjects-Dump-WithProperties.txt: the game freed them during the dump.", NumSkipped);
}


void ObjectArray::SetVirtualObjects(const std::vector<void*>* Objects)
{
	VirtualObjects = Objects;
}

int32 ObjectArray::Num()
{
	if (VirtualObjects)
		return static_cast<int32>(VirtualObjects->size());

	return *reinterpret_cast<int32*>(GObjects + Off::FUObjectArray::GetNumElementsOffset());
}

int32 ObjectArray::Max()
{
	return *reinterpret_cast<int32*>(GObjects + Off::FUObjectArray::GetMaxElementsOffset());
}

int32 ObjectArray::NumChunks()
{
	return *reinterpret_cast<int32*>(GObjects + Off::FUObjectArray::GetNumChunksOffset());
}

int32 ObjectArray::MaxChunks()
{
	return *reinterpret_cast<int32*>(GObjects + Off::FUObjectArray::GetMaxChunksOffset());
}

template<typename UEType>
static UEType ObjectArray::GetByIndex(int32 Index)
{
	if (VirtualObjects)
		return UEType(Index >= 0 && Index < static_cast<int32>(VirtualObjects->size()) ? (*VirtualObjects)[Index] : nullptr);

	return UEType(ByIndex(GObjects + Off::FUObjectArray::GetObjectsOffset(), Index, SizeOfFUObjectItem, FUObjectItemInitialOffset, NumElementsPerChunk));
}

template<typename UEType>
UEType ObjectArray::FindObject(const std::string& FullName, EClassCastFlags RequiredType)
{
	for (UEObject Object : ObjectArray())
	{
		if (Object.IsA(RequiredType) && Object.GetFullName() == FullName)
		{
			return Object.Cast<UEType>();
		}
	}

	return UEType();
}

template<typename UEType>
UEType ObjectArray::FindObjectFast(const std::string& Name, EClassCastFlags RequiredType)
{
	auto ObjArray = ObjectArray();

	for (UEObject Object : ObjArray)
	{
		if (Object.IsA(RequiredType) && Object.GetName() == Name)
		{
			return Object.Cast<UEType>();
		}
	}

	return UEType();
}

template<typename UEType>
static UEType ObjectArray::FindObjectFastInOuter(const std::string& Name, std::string Outer)
{
	auto ObjArray = ObjectArray();

	for (UEObject Object : ObjArray)
	{
		if (Object.GetName() == Name && Object.GetOuter().GetName() == Outer)
		{
			return Object.Cast<UEType>();
		}
	}

	return UEType();
}

UEStruct ObjectArray::FindStruct(const std::string& Name)
{
	return FindObjectFast<UEClass>(Name, EClassCastFlags::Struct);
}

UEStruct ObjectArray::FindStructFast(const std::string& Name)
{
	return FindObjectFast<UEClass>(Name, EClassCastFlags::Struct);
}

UEClass ObjectArray::FindClass(const std::string& FullName)
{
	return FindObject<UEClass>(FullName, EClassCastFlags::Class);
}

UEClass ObjectArray::FindClassFast(const std::string& Name)
{
	return FindObjectFast<UEClass>(Name, EClassCastFlags::Class);
}

ObjectArray::ObjectsIterator ObjectArray::begin()
{
	return ObjectsIterator();
}
ObjectArray::ObjectsIterator ObjectArray::end()
{
	return ObjectsIterator(Num());
}


ObjectArray::ObjectsIterator::ObjectsIterator(int32 StartIndex)
	: CurrentIndex(StartIndex), CurrentObject(ObjectArray::GetByIndex(StartIndex))
{
	/* The snapshot's virtual array can start with an empty slot, the game's array never does. */
	if (!CurrentObject && CurrentIndex < ObjectArray::Num())
		++(*this);
}

UEObject ObjectArray::ObjectsIterator::operator*() const
{
	return CurrentObject;
}

ObjectArray::ObjectsIterator& ObjectArray::ObjectsIterator::operator++()
{
	CurrentObject = ObjectArray::GetByIndex(++CurrentIndex);

	while (!CurrentObject && CurrentIndex < (ObjectArray::Num() - 1))
	{
		CurrentObject = ObjectArray::GetByIndex(++CurrentIndex);
	}

	if (!CurrentObject && CurrentIndex == (ObjectArray::Num() - 1)) [[unlikely]]
		CurrentIndex++;

	return *this;
}

bool ObjectArray::ObjectsIterator::operator==(const ObjectsIterator& Other) const
{
	return CurrentIndex == Other.CurrentIndex;
}

bool ObjectArray::ObjectsIterator::operator!=(const ObjectsIterator& Other) const
{
	return CurrentIndex != Other.CurrentIndex;
}

int32 ObjectArray::ObjectsIterator::GetIndex() const
{
	return CurrentIndex;
}

bool AllFieldIterator::operator!=(const AllFieldIterator& Other) const
{
	return CurrentObject != Other.CurrentObject || PropertyIndex != Other.PropertyIndex;
}

AllFieldIterator& AllFieldIterator::operator++()
{
	if (CurrenStructHasMoreMembers())
	{
		PropertyIndex++;

		return *this;
	}

	IterateToNextStructWithMembers();

	return *this;
}

UEProperty AllFieldIterator::operator*() const
{
	return Fields[PropertyIndex];
}


void AllFieldIterator::IterateToNextStruct()
{
	if (IsEndIterator())
		return;

	++CurrentObject;

	while (CurrentObject != ObjectEndIterator && !IsCurrentObjectStruct())
		++CurrentObject;
}
void AllFieldIterator::IterateToNextStructWithMembers()
{
	// Loop, in case we meet a struct wihtout any properties
	while (!CurrenStructHasMoreMembers())
	{
		IterateToNextStruct();
		PropertyIndex = 0;

		if (IsEndIterator())
			return;

		Fields = GetCurrentStruct().GetProperties();
	}
}


/*
* The compiler won't generate functions for a specific template type unless it's used in the .cpp file corresponding to the
* header it was declatred in.
*
* See https://stackoverflow.com/questions/456713/why-do-i-get-unresolved-external-symbol-errors-when-using-templates
*/
template UEObject ObjectArray::FindObject<UEObject>(const std::string& FullName, EClassCastFlags RequiredType);
template UEField ObjectArray::FindObject<UEField>(const std::string& FullName, EClassCastFlags RequiredType);
template UEEnum ObjectArray::FindObject<UEEnum>(const std::string& FullName, EClassCastFlags RequiredType);
template UEStruct ObjectArray::FindObject<UEStruct>(const std::string& FullName, EClassCastFlags RequiredType);
template UEClass ObjectArray::FindObject<UEClass>(const std::string& FullName, EClassCastFlags RequiredType);
template UEFunction ObjectArray::FindObject<UEFunction>(const std::string& FullName, EClassCastFlags RequiredType);
template UEProperty ObjectArray::FindObject<UEProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEByteProperty ObjectArray::FindObject<UEByteProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEBoolProperty ObjectArray::FindObject<UEBoolProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEObjectProperty ObjectArray::FindObject<UEObjectProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEClassProperty ObjectArray::FindObject<UEClassProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEStructProperty ObjectArray::FindObject<UEStructProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEArrayProperty ObjectArray::FindObject<UEArrayProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEMapProperty ObjectArray::FindObject<UEMapProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UESetProperty ObjectArray::FindObject<UESetProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEEnumProperty ObjectArray::FindObject<UEEnumProperty>(const std::string& FullName, EClassCastFlags RequiredType);

template UEObject ObjectArray::FindObjectFast<UEObject>(const std::string& FullName, EClassCastFlags RequiredType);
template UEField ObjectArray::FindObjectFast<UEField>(const std::string& FullName, EClassCastFlags RequiredType);
template UEEnum ObjectArray::FindObjectFast<UEEnum>(const std::string& FullName, EClassCastFlags RequiredType);
template UEStruct ObjectArray::FindObjectFast<UEStruct>(const std::string& FullName, EClassCastFlags RequiredType);
template UEClass ObjectArray::FindObjectFast<UEClass>(const std::string& FullName, EClassCastFlags RequiredType);
template UEFunction ObjectArray::FindObjectFast<UEFunction>(const std::string& FullName, EClassCastFlags RequiredType);
template UEProperty ObjectArray::FindObjectFast<UEProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEByteProperty ObjectArray::FindObjectFast<UEByteProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEBoolProperty ObjectArray::FindObjectFast<UEBoolProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEObjectProperty ObjectArray::FindObjectFast<UEObjectProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEClassProperty ObjectArray::FindObjectFast<UEClassProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEStructProperty ObjectArray::FindObjectFast<UEStructProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEArrayProperty ObjectArray::FindObjectFast<UEArrayProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEMapProperty ObjectArray::FindObjectFast<UEMapProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UESetProperty ObjectArray::FindObjectFast<UESetProperty>(const std::string& FullName, EClassCastFlags RequiredType);
template UEEnumProperty ObjectArray::FindObjectFast<UEEnumProperty>(const std::string& FullName, EClassCastFlags RequiredType);

template UEObject ObjectArray::FindObjectFastInOuter<UEObject>(const std::string& FullName, std::string Outer);
template UEField ObjectArray::FindObjectFastInOuter<UEField>(const std::string& FullName, std::string Outer);
template UEEnum ObjectArray::FindObjectFastInOuter<UEEnum>(const std::string& FullName, std::string Outer);
template UEStruct ObjectArray::FindObjectFastInOuter<UEStruct>(const std::string& FullName, std::string Outer);
template UEClass ObjectArray::FindObjectFastInOuter<UEClass>(const std::string& FullName, std::string Outer);
template UEFunction ObjectArray::FindObjectFastInOuter<UEFunction>(const std::string& FullName, std::string Outer);
template UEProperty ObjectArray::FindObjectFastInOuter<UEProperty>(const std::string& FullName, std::string Outer);
template UEByteProperty ObjectArray::FindObjectFastInOuter<UEByteProperty>(const std::string& FullName, std::string Outer);
template UEBoolProperty ObjectArray::FindObjectFastInOuter<UEBoolProperty>(const std::string& FullName, std::string Outer);
template UEObjectProperty ObjectArray::FindObjectFastInOuter<UEObjectProperty>(const std::string& FullName, std::string Outer);
template UEClassProperty ObjectArray::FindObjectFastInOuter<UEClassProperty>(const std::string& FullName, std::string Outer);
template UEStructProperty ObjectArray::FindObjectFastInOuter<UEStructProperty>(const std::string& FullName, std::string Outer);
template UEArrayProperty ObjectArray::FindObjectFastInOuter<UEArrayProperty>(const std::string& FullName, std::string Outer);
template UEMapProperty ObjectArray::FindObjectFastInOuter<UEMapProperty>(const std::string& FullName, std::string Outer);
template UESetProperty ObjectArray::FindObjectFastInOuter<UESetProperty>(const std::string& FullName, std::string Outer);
template UEEnumProperty ObjectArray::FindObjectFastInOuter<UEEnumProperty>(const std::string& FullName, std::string Outer);

template UEObject ObjectArray::GetByIndex<UEObject>(int32 Index);
template UEField ObjectArray::GetByIndex<UEField>(int32 Index);
template UEEnum ObjectArray::GetByIndex<UEEnum>(int32 Index);
template UEStruct ObjectArray::GetByIndex<UEStruct>(int32 Index);
template UEClass ObjectArray::GetByIndex<UEClass>(int32 Index);
template UEFunction ObjectArray::GetByIndex<UEFunction>(int32 Index);
template UEProperty ObjectArray::GetByIndex<UEProperty>(int32 Index);
template UEByteProperty ObjectArray::GetByIndex<UEByteProperty>(int32 Index);
template UEBoolProperty ObjectArray::GetByIndex<UEBoolProperty>(int32 Index);
template UEObjectProperty ObjectArray::GetByIndex<UEObjectProperty>(int32 Index);
template UEClassProperty ObjectArray::GetByIndex<UEClassProperty>(int32 Index);
template UEStructProperty ObjectArray::GetByIndex<UEStructProperty>(int32 Index);
template UEArrayProperty ObjectArray::GetByIndex<UEArrayProperty>(int32 Index);
template UEMapProperty ObjectArray::GetByIndex<UEMapProperty>(int32 Index);
template UESetProperty ObjectArray::GetByIndex<UESetProperty>(int32 Index);
template UEEnumProperty ObjectArray::GetByIndex<UEEnumProperty>(int32 Index);