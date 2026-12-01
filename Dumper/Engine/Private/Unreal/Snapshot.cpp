#include <excpt.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Unreal/Snapshot.h"
#include "Unreal/ObjectArray.h"
#include "Unreal/UnrealObjects.h"
#include "OffsetFinder/Offsets.h"
#include "Settings.h"

#include "Platform.h"


namespace
{
	constexpr int32 MaxObjectSize = 0x10000;
	constexpr int32 MaxArrayNum = 0x100000;
	constexpr int32 MaxFieldOffset = 0x400;
	constexpr uintptr_t PointerTag = 0x1;

	/* The operator& of the flag enums checks that ALL flags on its right side are set, these check for ANY of them. */
	template<typename... FlagTypes>
	bool HasAnyCastFlag(EClassCastFlags CastFlags, FlagTypes... Flags)
	{
		return ((CastFlags & Flags) || ...);
	}

	template<typename... FlagTypes>
	bool HasAnyObjectFlag(const UEObject& Object, FlagTypes... Flags)
	{
		return (Object.HasAnyFlags(Flags) || ...);
	}

	/* Layout of a TArray, used to replace the data pointer of copied arrays. */
	struct FRawArray
	{
		uint8* Data;
		int32 Num;
		int32 Max;
	};

	/*
	* The game can free an object while it is copied, so the memory copies are protected. Reads through the wrappers (names,
	* classes, outers) are not, as in a normal dump.
	*/
	bool TryCopy(void* Destination, const void* Source, size_t Size)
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

	/* Bump allocator for the copies. The memory is released when the DLL is unloaded. */
	class FArena
	{
	private:
		static constexpr size_t BlockSize = 0x1000000;

	private:
		std::vector<std::unique_ptr<uint8[]>> Blocks;
		uint8* Current = nullptr;
		size_t Remaining = 0;
		size_t UsedBytes = 0;

	public:
		uint8* Allocate(size_t Size)
		{
			Size = (Size + 0xF) & ~static_cast<size_t>(0xF);

			if (Size > Remaining)
			{
				const size_t NewBlockSize = Size > BlockSize ? Size : BlockSize;

				Blocks.push_back(std::make_unique<uint8[]>(NewBlockSize));
				Current = Blocks.back().get();
				Remaining = NewBlockSize;
			}

			uint8* Result = Current;
			Current += Size;
			Remaining -= Size;
			UsedBytes += Size;

			return Result;
		}

		size_t GetUsedBytes() const
		{
			return UsedBytes;
		}
	};

	struct FSnapshotState
	{
		FArena Arena;

		/*
		* Copies of the captured UObjects, at the index written into each copy (UObject::Index). A copy keeps the index the object
		* had in the game, so generation gives the same output as from the game's GObjects; it is moved to the end only when an
		* earlier capture already uses that index. Empty slots are nullptr.
		*/
		std::vector<void*> Objects;
		int32 NumObjects = 0;

		/* Keyed by GetPathName(): GetFullName() drops the path of package names, so two packages could share a key. */
		std::unordered_map<std::string, uint8*> ObjectsByPathName;

		/*
		* Copies of objects that were still loading (NeedLoad, NeedPostLoad), or with a pointer that could not be copied, and the
		* size copied. Replaced in place once a capture finds their object loaded.
		*/
		std::unordered_map<uint8*, int32> IncompleteCopies;

		/* Incomplete copies left out of Objects because their class could not be copied. Added once a capture replaces them. */
		std::unordered_set<uint8*> DroppedCopies;

		bool bIsActive = false;
	};

	FSnapshotState State;

	void AddToObjects(uint8* Copy, int32 OriginalIndex, int32 MaxOriginalIndex)
	{
		int32 Index = OriginalIndex;

		if (Index < 0 || Index >= MaxOriginalIndex || (Index < static_cast<int32>(State.Objects.size()) && State.Objects[Index]))
			Index = static_cast<int32>(State.Objects.size());

		if (Index >= static_cast<int32>(State.Objects.size()))
			State.Objects.resize(Index + 1, nullptr);

		State.Objects[Index] = Copy;
		State.NumObjects++;

		*reinterpret_cast<int32*>(Copy + Off::UObject::Index) = Index;
	}

	uint8* CopyToArena(const void* Source, int32 Size, int32 MinSize)
	{
		uint8* Copy = State.Arena.Allocate(Size);

		if (TryCopy(Copy, Source, Size))
			return Copy;

		/* The memory block of the source may end before 'Size' bytes (end of a memory region). Copy up to the end of its page. */
		const int32 BytesToPageEnd = 0x1000 - static_cast<int32>(reinterpret_cast<uintptr_t>(Source) & 0xFFF);

		if (BytesToPageEnd >= MinSize && BytesToPageEnd < Size && TryCopy(Copy, Source, BytesToPageEnd))
		{
			std::memset(Copy + BytesToPageEnd, 0, Size - BytesToPageEnd);
			return Copy;
		}

		return nullptr;
	}

	/* Size of the UObject members read by the wrappers (UEObject), copied for objects that are not reflection types. */
	int32 GetObjectHeaderSize()
	{
		int32 Size = Off::UObject::Vft + static_cast<int32>(sizeof(void*));

		auto Consider = [&Size](int32 Offset, int32 MemberSize)
		{
			if (Offset + MemberSize > Size)
				Size = Offset + MemberSize;
		};

		Consider(Off::UObject::Flags, sizeof(int32));
		Consider(Off::UObject::Index, sizeof(int32));
		Consider(Off::UObject::Class, sizeof(void*));
		Consider(Off::UObject::Name, Off::InSDK::Name::FNameSize);
		Consider(Off::UObject::Outer, sizeof(void*));

		return Size;
	}

	/*
	* FFields have no size information, so every FField is copied with the size needed by the highest member the wrappers read.
	* Offsets that were not found (-1) are ignored.
	*/
	int32 GetFieldCopySize()
	{
		int32 Size = 0;

		auto Consider = [&Size](int32 Offset, int32 MemberSize)
		{
			if (Offset >= 0 && Offset < MaxFieldOffset && Offset + MemberSize > Size)
				Size = Offset + MemberSize;
		};

		Consider(Off::FField::Class, sizeof(void*));
		Consider(Off::FField::Owner, sizeof(void*) * 2); // FFieldVariant, with the 'bIsUObject' bool after the pointer
		Consider(Off::FField::Next, sizeof(void*));
		Consider(Off::FField::Name, Off::InSDK::Name::FNameSize);
		Consider(Off::FField::Flags, sizeof(int32));
		Consider(Off::FField::EditorOnlyMetadata, sizeof(void*));

		Consider(Off::InSDK::Properties::PropertySize, 0);
		Consider(Off::Property::ArrayDim, sizeof(int32));
		Consider(Off::Property::ElementSize, sizeof(int32));
		Consider(Off::Property::PropertyFlags, sizeof(uint64));
		Consider(Off::Property::Offset_Internal, sizeof(int32));

		Consider(Off::ByteProperty::Enum, sizeof(void*));
		Consider(Off::BoolProperty::Base, sizeof(Off::BoolProperty::UBoolPropertyBase));
		Consider(Off::ObjectProperty::PropertyClass, sizeof(void*));
		Consider(Off::ClassProperty::MetaClass, sizeof(void*));
		Consider(Off::StructProperty::Struct, sizeof(void*));
		Consider(Off::ArrayProperty::Inner, sizeof(void*));
		Consider(Off::DelegateProperty::SignatureFunction, sizeof(void*));
		Consider(Off::MapProperty::Base, sizeof(Off::MapProperty::UMapPropertyBase));
		Consider(Off::SetProperty::ElementProp, sizeof(void*));
		Consider(Off::EnumProperty::Base, sizeof(Off::EnumProperty::UEnumPropertyBase));
		Consider(Off::FieldPathProperty::FieldClass, sizeof(void*));
		Consider(Off::OptionalProperty::ValueProperty, sizeof(void*));

		return (Size + 0xF) & ~0xF;
	}

	/* Copies the objects of one capture and rewrites the pointers inside the copies. */
	class FCapture
	{
	private:
		struct FPendingObject
		{
			const void* Original;
			uint8* Copy;
			int32 Size;
			EClassCastFlags CastFlags;
			bool bHeaderOnly;
		};

	private:
		const int32 ObjectHeaderSize = GetObjectHeaderSize();
		const int32 FieldCopySize = GetFieldCopySize();
		const int32 MinFieldCopySize = Off::FField::Flags + static_cast<int32>(sizeof(int32));
		const int32 MaxObjectIndex = ObjectArray::Max();

		/* Original game address -> copy, or nullptr when the object could not be copied. Addresses are only valid during this capture. */
		std::unordered_map<const void*, uint8*> ObjectCopies;
		std::unordered_map<const void*, uint8*> FieldCopies;

		/* Copies whose pointers still point into game memory. Each field is kept with the index of the pending object owning its chain. */
		std::vector<FPendingObject> PendingObjects;
		std::vector<std::pair<uint8*, size_t>> PendingFields;

		/* Index in PendingObjects of the object being fixed up, or of the object owning the field being fixed up. */
		size_t CurrentObject = 0;

		/* Set when the fixup in progress meets a pointer it could not copy. */
		bool bHasUncopiedPointer = false;

		/* New copies and the index the object has in the game's GObjects. */
		std::vector<std::pair<int32, uint8*>> NewObjects;

		/* Incomplete copies of earlier captures that this capture replaced in place. */
		std::vector<uint8*> ReplacedCopies;

		int32 NumLoadingObjects = 0;
		int32 NumFreedObjects = 0;

	public:
		void Run(Snapshot::FCaptureResult& Result)
		{
			for (int32 i = 0; i < ObjectArray::Num(); i++)
			{
				const UEObject Object = ObjectArray::GetByIndex(i);

				if (!Object || !Object.IsA(EClassCastFlags::Field))
					continue;

				/* Not loaded yet, or being destroyed: the reflection data may be incomplete. */
				if (HasAnyObjectFlag(Object, EObjectFlags::NeedLoad, EObjectFlags::BeginDestroyed, EObjectFlags::FinishDestroyed))
					continue;

				AddObject(Object.GetAddress());
			}

			ProcessPending();

			/* In the game's order, so an index taken by an earlier capture moves the same objects to the end on every run. */
			std::sort(NewObjects.begin(), NewObjects.end(), [](const auto& Left, const auto& Right) { return Left.first < Right.first; });

			int32 NumAddedObjects = 0;

			for (const auto& [OriginalIndex, Copy] : NewObjects)
			{
				/* Its class could not be copied: every IsA() on it would read a null class. Kept until a capture replaces it. */
				if (!*reinterpret_cast<void**>(Copy + Off::UObject::Class))
				{
					State.DroppedCopies.insert(Copy);
					continue;
				}

				AddToObjects(Copy, OriginalIndex, MaxObjectIndex);
				NumAddedObjects++;
			}

			Result.NumNewObjects = NumAddedObjects;
			Result.NumLoadingObjects = NumLoadingObjects;
			Result.NumFreedObjects = NumFreedObjects;
			Result.NumCompletedObjects = static_cast<int32>(std::ranges::count_if(ReplacedCopies, [](uint8* Copy) { return !State.IncompleteCopies.contains(Copy); }));
		}

	private:
		uint8* AddObject(const void* Original)
		{
			if (const auto It = ObjectCopies.find(Original); It != ObjectCopies.end())
				return It->second;

			const UEObject Object(const_cast<void*>(Original));
			const UEClass Class = Object.GetClass();

			if (!Class)
			{
				ObjectCopies[Original] = nullptr;
				return nullptr;
			}

			/* Class default objects of gameplay classes are only needed for their vtable (IDA mappings), copy their UObject members only. */
			const EClassCastFlags CastFlags = Class.GetCastFlags();
			const bool bHeaderOnly = !(CastFlags & EClassCastFlags::Field) && Object.HasAnyFlags(EObjectFlags::ClassDefaultObject);
			const int32 Size = bHeaderOnly ? ObjectHeaderSize : Class.GetStructSize();

			/* The engine clears NeedLoad before it reads the object from its package, and NeedPostLoad once the object is read. */
			const bool bIsLoaded = !HasAnyObjectFlag(Object, EObjectFlags::NeedLoad, EObjectFlags::NeedPostLoad);

			std::string PathName = Object.GetPathName();

			if (const auto It = State.ObjectsByPathName.find(PathName); It != State.ObjectsByPathName.end())
			{
				uint8* Existing = It->second;
				ObjectCopies[Original] = Existing;

				if (bIsLoaded)
					ReplaceIncompleteCopy(Original, Existing, Size, CastFlags, bHeaderOnly);

				return Existing;
			}

			uint8* Copy = nullptr;

			if (Size >= ObjectHeaderSize && Size <= MaxObjectSize)
				Copy = CopyToArena(Original, Size, Size);

			ObjectCopies[Original] = Copy;

			if (!Copy)
				return nullptr;

			/* A header-only copy holds members set when the object is constructed: it is complete even while the object loads. */
			if (!bIsLoaded && !bHeaderOnly)
			{
				State.IncompleteCopies.emplace(Copy, Size);
				NumLoadingObjects++;
			}

			State.ObjectsByPathName.emplace(std::move(PathName), Copy);
			PendingObjects.push_back({ Original, Copy, Size, CastFlags, bHeaderOnly });
			NewObjects.push_back({ Object.GetIndex(), Copy });

			return Copy;
		}

		/*
		* An object copied while it was still loading, or with a pointer that could not be copied, has an incomplete copy (e.g.
		* without its properties). Once a capture finds it loaded, the copy is overwritten in place, so the pointers of other copies
		* to it stay valid, and fixed up again.
		*/
		void ReplaceIncompleteCopy(const void* Original, uint8* Existing, int32 Size, EClassCastFlags CastFlags, bool bHeaderOnly)
		{
			const auto It = State.IncompleteCopies.find(Existing);

			if (It == State.IncompleteCopies.end() || It->second != Size)
				return;

			/* Only copies of earlier captures, in Objects or dropped: a copy of this capture may still be waiting for its fixup. */
			const int32 Index = *reinterpret_cast<int32*>(Existing + Off::UObject::Index);
			const bool bIsInObjects = Index >= 0 && Index < static_cast<int32>(State.Objects.size()) && State.Objects[Index] == Existing;
			const auto Dropped = State.DroppedCopies.find(Existing);

			if (!bIsInObjects && Dropped == State.DroppedCopies.end())
				return;

			uint8* Copy = CopyToArena(Original, Size, Size);

			if (!Copy)
				return;

			std::memcpy(Existing, Copy, Size);

			if (bIsInObjects)
			{
				*reinterpret_cast<int32*>(Existing + Off::UObject::Index) = Index;
			}
			else
			{
				/* Added to Objects with the new copies of this capture, at the index the object has in the game. */
				State.DroppedCopies.erase(Dropped);
				NewObjects.push_back({ *reinterpret_cast<int32*>(Existing + Off::UObject::Index), Existing });
			}

			State.IncompleteCopies.erase(It);
			ReplacedCopies.push_back(Existing);
			PendingObjects.push_back({ Original, Existing, Size, CastFlags, bHeaderOnly });
		}

		/* Resolves a pointer read from a copy: an object of this capture, or a new copy of an object it references. */
		uint8* ResolveObject(const void* Original)
		{
			if (!Original)
				return nullptr;

			if (const auto It = ObjectCopies.find(Original); It != ObjectCopies.end())
				return It->second;

			/* Not part of the objects enumerated by this capture: check it before reading it through the wrappers. */
			const void* Class = nullptr;

			if (Platform::IsBadReadPtr(Original) || !TryCopy(&Class, static_cast<const uint8*>(Original) + Off::UObject::Class, sizeof(Class)) || Platform::IsBadReadPtr(Class))
			{
				ObjectCopies[Original] = nullptr;
				return nullptr;
			}

			return AddObject(Original);
		}

		uint8* AddField(const void* Original)
		{
			if (!Original)
				return nullptr;

			if (const auto It = FieldCopies.find(Original); It != FieldCopies.end())
				return It->second;

			uint8* Copy = CopyToArena(Original, FieldCopySize, MinFieldCopySize);

			FieldCopies[Original] = Copy;

			if (Copy)
				PendingFields.push_back({ Copy, CurrentObject });

			return Copy;
		}

		/* Flags the fixup in progress when a pointer to 'Original' could not be copied. */
		void NoteCopy(const void* Original, const void* Copy)
		{
			if (Original && !Copy)
				bHasUncopiedPointer = true;
		}

		void RemapObject(uint8* Location)
		{
			void*& Pointer = *reinterpret_cast<void**>(Location);
			const void* Original = Pointer;

			Pointer = ResolveObject(Original);
			NoteCopy(Original, Pointer);
		}

		void RemapField(uint8* Location)
		{
			void*& Pointer = *reinterpret_cast<void**>(Location);
			const void* Original = Pointer;

			Pointer = AddField(Original);
			NoteCopy(Original, Pointer);
		}

		void ProcessPending()
		{
			size_t NextObject = 0;
			size_t NextField = 0;

			/* Fixups can add new copies to both lists. */
			while (NextObject < PendingObjects.size() || NextField < PendingFields.size())
			{
				bHasUncopiedPointer = false;

				if (NextObject < PendingObjects.size())
				{
					CurrentObject = NextObject++;

					const FPendingObject Pending = PendingObjects[CurrentObject];
					FixupObject(Pending);
				}
				else
				{
					const auto [Field, OwnerObject] = PendingFields[NextField++];

					CurrentObject = OwnerObject;
					FixupField(Field);
				}

				/* A field is copied again with the object owning its chain, so that object is the one to replace. */
				if (bHasUncopiedPointer)
					MarkIncomplete(PendingObjects[CurrentObject]);
			}
		}

		void MarkIncomplete(const FPendingObject& Pending)
		{
			/* Not counted twice when the object was still loading. */
			if (State.IncompleteCopies.emplace(Pending.Copy, Pending.Size).second)
				NumFreedObjects++;
		}

		void FixupObject(const FPendingObject& Pending)
		{
			uint8* Copy = Pending.Copy;

			RemapObject(Copy + Off::UObject::Class);
			RemapObject(Copy + Off::UObject::Outer);

			if (Pending.bHeaderOnly)
				return;

			const EClassCastFlags CastFlags = Pending.CastFlags;

			if (CastFlags & EClassCastFlags::Field)
				RemapObject(Copy + Off::UField::Next);

			if (CastFlags & EClassCastFlags::Struct)
			{
				RemapObject(Copy + Off::UStruct::SuperStruct);
				RemapObject(Copy + Off::UStruct::Children);

				if (Settings::Internal::bUseFProperty)
					RemapField(Copy + Off::UStruct::ChildProperties);
			}

			if (CastFlags & EClassCastFlags::Class)
			{
				RemapObject(Copy + Off::UClass::ClassDefaultObject);
				CopyImplementedInterfaces(Copy);
			}

			if (CastFlags & EClassCastFlags::Enum)
				CopyEnumNames(Copy);

			if (!Settings::Internal::bUseFProperty && (CastFlags & EClassCastFlags::Property))
				RemapPropertyPointers(Copy, CastFlags, false);
		}

		void FixupField(uint8* Copy)
		{
			/* FField::Class points to an FFieldClass, which the engine never frees: kept as is. */
			const uint8* FieldClass = *reinterpret_cast<uint8**>(Copy + Off::FField::Class);

			EClassCastFlags CastFlags = EClassCastFlags::None;

			if (!FieldClass || !TryCopy(&CastFlags, FieldClass + Off::FFieldClass::CastFlags, sizeof(CastFlags)))
			{
				CastFlags = EClassCastFlags::None;
			}
			else
			{
				/* Same flags as UEFFieldClass::GetCastFlags(), which the generators read later. */
				CastFlags = UEFFieldClass::NormalizeCastFlags(FieldClass, CastFlags);
			}

			RemapFieldOwner(Copy);
			RemapField(Copy + Off::FField::Next);

			/* Only present in editor builds. The metadata map is not copied. */
			if (Off::FField::EditorOnlyMetadata != -1)
				*reinterpret_cast<void**>(Copy + Off::FField::EditorOnlyMetadata) = nullptr;

			if (CastFlags & EClassCastFlags::Property)
				RemapPropertyPointers(Copy, CastFlags, true);
		}

		/* FFieldVariant: a UObject* or an FField*, told apart by a tag in the pointer or by the bool that follows it. */
		void RemapFieldOwner(uint8* Copy)
		{
			uint8* OwnerLocation = Copy + Off::FField::Owner;
			uintptr_t& Owner = *reinterpret_cast<uintptr_t*>(OwnerLocation);

			if (Settings::Internal::bUseMaskForFieldOwner)
			{
				const uintptr_t Tag = Owner & PointerTag;
				const void* Pointer = reinterpret_cast<const void*>(Owner & ~PointerTag);
				const uint8* Resolved = Tag ? ResolveObject(Pointer) : AddField(Pointer);

				NoteCopy(Pointer, Resolved);

				Owner = Resolved ? (reinterpret_cast<uintptr_t>(Resolved) | Tag) : 0;
				return;
			}

			const bool bIsUObject = *reinterpret_cast<bool*>(OwnerLocation + sizeof(void*));
			const void* Pointer = reinterpret_cast<const void*>(Owner);
			const uint8* Resolved = bIsUObject ? ResolveObject(Pointer) : AddField(Pointer);

			NoteCopy(Pointer, Resolved);

			Owner = reinterpret_cast<uintptr_t>(Resolved);
		}

		/* Same members as the property wrappers (UEByteProperty, UEObjectProperty, ...). Every member is remapped at most once. */
		void RemapPropertyPointers(uint8* Copy, EClassCastFlags CastFlags, bool bIsFField)
		{
			auto RemapInnerProperty = [&](int32 Offset)
			{
				if (bIsFField)
				{
					RemapField(Copy + Offset);
				}
				else
				{
					RemapObject(Copy + Offset);
				}
			};

			if (CastFlags & EClassCastFlags::ByteProperty)
				RemapObject(Copy + Off::ByteProperty::Enum);

			if (HasAnyCastFlag(CastFlags, EClassCastFlags::ObjectPropertyBase, EClassCastFlags::InterfaceProperty))
				RemapObject(Copy + Off::ObjectProperty::PropertyClass);

			if (HasAnyCastFlag(CastFlags, EClassCastFlags::ClassProperty, EClassCastFlags::SoftClassProperty))
				RemapObject(Copy + Off::ClassProperty::MetaClass);

			if (CastFlags & EClassCastFlags::StructProperty)
				RemapObject(Copy + Off::StructProperty::Struct);

			if (CastFlags & EClassCastFlags::ArrayProperty)
				RemapInnerProperty(Off::ArrayProperty::Inner);

			if (HasAnyCastFlag(CastFlags, EClassCastFlags::DelegateProperty, EClassCastFlags::MulticastDelegateProperty, EClassCastFlags::MulticastInlineDelegateProperty, EClassCastFlags::MulticastSparseDelegateProperty))
				RemapObject(Copy + Off::DelegateProperty::SignatureFunction);

			if (CastFlags & EClassCastFlags::MapProperty)
			{
				RemapInnerProperty(Off::MapProperty::Base + static_cast<int32>(offsetof(Off::MapProperty::UMapPropertyBase, KeyProperty)));
				RemapInnerProperty(Off::MapProperty::Base + static_cast<int32>(offsetof(Off::MapProperty::UMapPropertyBase, ValueProperty)));
			}

			if (CastFlags & EClassCastFlags::SetProperty)
				RemapInnerProperty(Off::SetProperty::ElementProp);

			if (CastFlags & EClassCastFlags::EnumProperty)
			{
				RemapInnerProperty(Off::EnumProperty::Base + static_cast<int32>(offsetof(Off::EnumProperty::UEnumPropertyBase, UnderlayingProperty)));
				RemapObject(Copy + Off::EnumProperty::Base + offsetof(Off::EnumProperty::UEnumPropertyBase, Enum));
			}

			/* Otherwise FieldPathProperty::FieldClass points to an FFieldClass, which the engine never frees: kept as is. */
			if ((CastFlags & EClassCastFlags::FieldPathProperty) && Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty && !(CastFlags & EClassCastFlags::ObjectPropertyBase))
				RemapObject(Copy + Off::ObjectProperty::PropertyClass);

			/* Same exclusion as UEProperty::GetAlignment(): ValueProperty is at the same offset as ObjectProperty::PropertyClass. */
			if ((CastFlags & EClassCastFlags::OptionalProperty) && !(CastFlags & EClassCastFlags::ObjectPropertyBase))
				RemapInnerProperty(Off::OptionalProperty::ValueProperty);
		}

		/* Replaces the data of a copied TArray with a copy, so it stays valid after the game frees the original. */
		void CopyArrayData(FRawArray& Array, int32 ElementSize)
		{
			if (!Array.Data || Array.Num <= 0 || Array.Num > MaxArrayNum)
			{
				Array = { nullptr, 0, 0 };
				return;
			}

			const int32 Size = Array.Num * ElementSize;

			Array.Data = CopyToArena(Array.Data, Size, Size);

			if (!Array.Data)
			{
				Array.Num = 0;
				bHasUncopiedPointer = true;
			}

			Array.Max = Array.Num;
		}

		void CopyImplementedInterfaces(uint8* ClassCopy)
		{
			FRawArray& Interfaces = *reinterpret_cast<FRawArray*>(ClassCopy + Off::UClass::ImplementedInterfaces);

			CopyArrayData(Interfaces, static_cast<int32>(sizeof(FImplementedInterface)));

			/* FImplementedInterface::InterfaceClass is the first member. */
			for (int32 i = 0; i < Interfaces.Num; i++)
				RemapObject(Interfaces.Data + (i * sizeof(FImplementedInterface)));
		}

		/* Returns the tagged pointer of a copy of the buffer, or only the tag when it could not be copied. */
		uintptr_t CopyTaggedBuffer(uintptr_t TaggedPointer, int32 Size)
		{
			const uintptr_t Tag = TaggedPointer & PointerTag;
			const void* Data = reinterpret_cast<const void*>(TaggedPointer & ~PointerTag);

			if (!Data || Size <= 0)
				return Tag;

			const uint8* Copy = CopyToArena(Data, Size, Size);

			NoteCopy(Data, Copy);

			return Copy ? (reinterpret_cast<uintptr_t>(Copy) | Tag) : Tag;
		}

		/* Same layouts as UEEnum::GetNameValuePairs(). */
		void CopyEnumNames(uint8* EnumCopy)
		{
			if (Settings::Internal::bIsNewUE5EnumNamesContainer)
			{
				/* UE5.6+: tagged pointer to the names, pointer to the values, then the number of values. */
				uint8* Container = EnumCopy + Off::UEnum::Names - 0x8;

				uintptr_t& TaggedNames = *reinterpret_cast<uintptr_t*>(Container);
				uintptr_t& TaggedValues = *reinterpret_cast<uintptr_t*>(Container + 0x8);
				int32& NumValues = *reinterpret_cast<int32*>(Container + 0x10);

				if (NumValues < 0 || NumValues > MaxArrayNum)
					NumValues = 0;

				TaggedNames = CopyTaggedBuffer(TaggedNames, NumValues * Off::InSDK::Name::FNameSize);
				TaggedValues = CopyTaggedBuffer(TaggedValues, NumValues * static_cast<int32>(sizeof(int64)));

				if ((TaggedNames & ~PointerTag) == 0 || (TaggedValues & ~PointerTag) == 0)
					NumValues = 0;

				return;
			}

			const int32 NameSize = Settings::Internal::bUseCasePreservingName ? 0x10 : 0x8;
			const int32 ElementSize = Settings::Internal::bIsEnumNameOnly ? NameSize : NameSize + static_cast<int32>(sizeof(int64));

			CopyArrayData(*reinterpret_cast<FRawArray*>(EnumCopy + Off::UEnum::Names), ElementSize);
		}
	};
}

Snapshot::FCaptureResult Snapshot::Capture()
{
	FCaptureResult Result;

	if (!State.bIsActive)
	{
		FCapture Capture;
		Capture.Run(Result);
	}

	Result.NumObjects = State.NumObjects;
	Result.MemoryUsage = State.Arena.GetUsedBytes();

	return Result;
}

void Snapshot::Activate()
{
	State.bIsActive = true;
	ObjectArray::SetVirtualObjects(&State.Objects);
}

bool Snapshot::HasCaptures()
{
	return State.NumObjects > 0;
}

int32 Snapshot::GetNumIncompleteObjects()
{
	return static_cast<int32>(State.IncompleteCopies.size());
}
