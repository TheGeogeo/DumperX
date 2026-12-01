#pragma once

#include <cstddef>

#include "Unreal/Enums.h"

/*
* Multi-capture support.
*
* A capture copies the reflection data of the objects currently in GObjects (packages, classes, structs, functions, enums,
* properties and the objects they reference) into Dumper-owned memory, and rewrites the pointers inside the copies so they
* point to other copies. Types the game unloads later, such as level-specific Blueprint classes, can then still be generated.
* Nothing is written to game memory.
*/
namespace Snapshot
{
	struct FCaptureResult
	{
		int32 NumNewObjects = 0;
		int32 NumObjects = 0;
		size_t MemoryUsage = 0;

		/* Copies this capture made incomplete: the object was still loading, or a pointer in it could not be copied (object freed during the capture). */
		int32 NumLoadingObjects = 0;
		int32 NumFreedObjects = 0;

		/* Incomplete copies of earlier captures that this capture replaced with complete ones. */
		int32 NumCompletedObjects = 0;
	};

	/*
	* Copies every object not captured yet (identified by its full name), and replaces the incomplete copies of earlier captures
	* whose object is now complete. Requires Generator::InitEngineCore().
	*/
	FCaptureResult Capture();

	/* Makes ObjectArray iterate the captured copies. Call once, after the last capture and before Generator::InitInternal(). */
	void Activate();

	bool HasCaptures();

	/* Captured objects still incomplete: still loading, or freed while copied, in every capture that met them. */
	int32 GetNumIncompleteObjects();
}
