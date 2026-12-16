#pragma once

#include "Files.h"

class FMasteryActivity final
{
	public:
		static void Publish(const FPath& CacheDirectory, const FValue& Characters);
		static FValue Read(const FPath& CacheDirectory);
};
