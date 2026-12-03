#pragma once

#include "Files.h"

class FMasteryActivity final
{
public:
	static void Publish(const FPath& StateDirectory, const FValue& Characters);
	static FValue Read(const FPath& StateDirectory);
};
