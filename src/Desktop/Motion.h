#pragma once

#include "Files.h"

#include <array>

struct FMotionInfo
{
		std::array<double, 3> Delta{};

		double Length() const;
		FValue ToValue() const;
};

class FMotion final
{
	public:
		static FMotionInfo Inspect(std::span<const uint8_t> Data);
		static FMotionInfo Scale(FBytes& Data, double Factor);
};
