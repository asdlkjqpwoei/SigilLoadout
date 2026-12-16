#include "Motion.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

struct FMotionLayout
{
		size_t Header;
		size_t Stride;
		size_t ValueOffset;
		bool Interpolated;
		bool Half;
};

struct FRootChannel
{
		size_t Axis;
		size_t Base;
		size_t Count;
		uint8_t Type;
};

// Both sampling and scaling use the same channel layout table.
static constexpr std::array<FMotionLayout, 9> MotionLayouts = {{
	{0, 0, 0, false, false},
	{0, 4, 0, false, false},
	{8, 2, 0, true, false},
	{4, 1, 0, true, true},
	{0, 16, 4, false, false},
	{24, 8, 2, true, false},
	{12, 4, 1, true, true},
	{12, 4, 1, true, true},
	{12, 5, 2, true, true},
}};

template <typename T> static T ReadMotion(std::span<const uint8_t> Data, size_t Position);

template <typename T> static void WriteMotion(FBytes& Data, size_t Position, T Value);

static FMotionInfo MeasureMotion(std::span<const uint8_t> Data, const std::vector<FRootChannel>& Channels);
static double ReadMotionHalf(uint16_t Bits);
static std::vector<FRootChannel> ReadRootChannels(std::span<const uint8_t> Data);
static double SampleMotion(std::span<const uint8_t> Data, const FRootChannel& Channel, size_t Index);
static void ScaleChannel(FBytes& Data, const FRootChannel& Channel, double Factor);
static uint16_t WriteMotionHalf(double Value);

double FMotionInfo::Length() const
{
	return std::hypot(Delta[0], Delta[1], Delta[2]);
}

FValue FMotionInfo::ToValue() const
{
	return {{"rootX", Delta[0]}, {"rootY", Delta[1]}, {"rootZ", Delta[2]}};
}

FMotionInfo FMotion::Inspect(std::span<const uint8_t> Data)
{
	return MeasureMotion(Data, ReadRootChannels(Data));
}

FMotionInfo FMotion::Scale(FBytes& Data, double Factor)
{
	if (!std::isfinite(Factor) || Factor <= 0)
	{
		throw std::runtime_error("Motion scale must be finite and positive.");
	}

	const std::vector<FRootChannel> Channels = ReadRootChannels(Data);
	bool Scaled = false;

	for (const FRootChannel& Channel : Channels)
	{
		if (Channel.Type != 0 && Channel.Count != 0)
		{
			ScaleChannel(Data, Channel, Factor);
			Scaled = true;
		}
	}

	if (!Scaled)
	{
		throw std::runtime_error("No scalable root motion channels were found.");
	}

	return MeasureMotion(Data, Channels);
}

template <typename T> static T ReadMotion(std::span<const uint8_t> Data, size_t Position)
{
	if (Position > Data.size() || sizeof(T) > Data.size() - Position)
	{
		throw std::runtime_error("A motion record exceeds the file length.");
	}

	T Value{};
	std::memcpy(&Value, Data.data() + Position, sizeof(Value));
	return Value;
}

template <typename T> static void WriteMotion(FBytes& Data, size_t Position, T Value)
{
	std::memcpy(Data.data() + Position, &Value, sizeof(Value));
}

static FMotionInfo MeasureMotion(std::span<const uint8_t> Data, const std::vector<FRootChannel>& Channels)
{
	FMotionInfo Info;
	std::array<bool, 3> Present{};

	for (const FRootChannel& Channel : Channels)
	{
		Present[Channel.Axis] = Channel.Count != 0;
		Info.Delta[Channel.Axis] = 0;

		if (Channel.Count != 0)
		{
			const double First = SampleMotion(Data, Channel, 0);
			const double Last = SampleMotion(Data, Channel, Channel.Count - 1);
			Info.Delta[Channel.Axis] = Last - First;

			if (!std::isfinite(Info.Delta[Channel.Axis]))
			{
				throw std::runtime_error("The root motion displacement is not finite.");
			}
		}
	}

	if (!Present[0] && !Present[1] && !Present[2])
	{
		throw std::runtime_error("No root motion channels were found.");
	}

	return Info;
}

static double ReadMotionHalf(uint16_t Bits)
{
	const uint32_t Exponent = (Bits >> 9) & 63u;
	const uint32_t Mantissa = Bits & 511u;

	if (Exponent == 0 && Mantissa == 0)
	{
		return 0;
	}

	if (Exponent == 63)
	{
		return Mantissa == 0 ? std::copysign(std::numeric_limits<double>::infinity(), Bits & 0x8000 ? -1.0 : 1.0)
							 : std::numeric_limits<double>::quiet_NaN();
	}

	return std::bit_cast<float>((uint32_t(Bits & 0x8000u) << 16) | ((Exponent + 80) << 23) | (Mantissa << 14));
}

static std::vector<FRootChannel> ReadRootChannels(std::span<const uint8_t> Data)
{
	if (Data.size() < 44 || std::memcmp(Data.data(), "mot\0", 4) != 0)
	{
		throw std::runtime_error("The file is not a motion file.");
	}

	const uint32_t Records = ReadMotion<uint32_t>(Data, 16);

	if (Records > (Data.size() - 44) / 12)
	{
		throw std::runtime_error("The motion record table exceeds the file length.");
	}

	std::vector<FRootChannel> Channels;

	for (size_t Index = 0; Index < Records; ++Index)
	{
		const size_t Position = 44 + Index * 12;
		const int16_t Bone = ReadMotion<int16_t>(Data, Position);
		const uint8_t Axis = ReadMotion<uint8_t>(Data, Position + 2);
		const uint8_t Type = ReadMotion<uint8_t>(Data, Position + 3);
		const int16_t Count = Type == 0 ? 1 : ReadMotion<int16_t>(Data, Position + 4);
		const size_t Base = Position + (Type == 0 ? 8 : ReadMotion<uint32_t>(Data, Position + 8));

		if (Type >= MotionLayouts.size() || Count < 0 || Base > Data.size())
		{
			throw std::runtime_error("A motion channel has an invalid layout.");
		}

		const FMotionLayout& Layout = MotionLayouts[Type];
		const size_t Width = Type == 0 ? 4 : Layout.Header + Layout.Stride * static_cast<size_t>(Count);

		if (Width > Data.size() - Base)
		{
			throw std::runtime_error("A motion channel exceeds the file length.");
		}

		if (Bone == -1 && Axis < 3)
		{
			Channels.push_back({Axis, Base, static_cast<size_t>(Count), Type});
		}
	}

	return Channels;
}

static double SampleMotion(std::span<const uint8_t> Data, const FRootChannel& Channel, size_t Index)
{
	const FMotionLayout& Layout = MotionLayouts[Channel.Type];
	const size_t Position = Channel.Base + Layout.Header + Index * Layout.Stride + Layout.ValueOffset;

	if (!Layout.Interpolated)
	{
		return ReadMotion<float>(Data, Position);
	}

	const double Origin =
		Layout.Half ? ReadMotionHalf(ReadMotion<uint16_t>(Data, Channel.Base)) : ReadMotion<float>(Data, Channel.Base);
	const double Delta = Layout.Half ? ReadMotionHalf(ReadMotion<uint16_t>(Data, Channel.Base + 2))
									 : ReadMotion<float>(Data, Channel.Base + 4);
	const double Key = Layout.Half ? ReadMotion<uint8_t>(Data, Position) : ReadMotion<uint16_t>(Data, Position);
	return Origin + Delta * Key;
}

static void ScaleChannel(FBytes& Data, const FRootChannel& Channel, double Factor)
{
	const FMotionLayout& Layout = MotionLayouts[Channel.Type];

	if (Layout.Interpolated)
	{
		const size_t Position = Channel.Base + (Layout.Half ? 2 : 4);

		if (Layout.Half)
		{
			WriteMotion(Data, Position, WriteMotionHalf(ReadMotionHalf(ReadMotion<uint16_t>(Data, Position)) * Factor));
		}
		else
		{
			WriteMotion(Data, Position, ReadMotion<float>(Data, Position) * static_cast<float>(Factor));
		}

		return;
	}

	const float First = ReadMotion<float>(Data, Channel.Base + Layout.ValueOffset);

	for (size_t Index = 0; Index < Channel.Count; ++Index)
	{
		const size_t Position = Channel.Base + Index * Layout.Stride + Layout.ValueOffset;

		if (Index != 0)
		{
			const float Current = ReadMotion<float>(Data, Position);
			const float Scaled = Channel.Type == 1
				? First + (Current - First) * static_cast<float>(Factor)
				: static_cast<float>(First + (static_cast<double>(Current) - First) * Factor);
			WriteMotion(Data, Position, Scaled);
		}

		if (Channel.Type == 4)
		{
			WriteMotion(Data, Position + 4, static_cast<float>(ReadMotion<float>(Data, Position + 4) * Factor));
			WriteMotion(Data, Position + 8, static_cast<float>(ReadMotion<float>(Data, Position + 8) * Factor));
		}
	}
}

static uint16_t WriteMotionHalf(double Value)
{
	const float Converted = static_cast<float>(Value);
	const uint32_t Bits = std::bit_cast<uint32_t>(Converted);
	const uint16_t Sign = static_cast<uint16_t>((Bits >> 16) & 0x8000u);

	if (Converted == 0)
	{
		return Sign;
	}

	const int Exponent = static_cast<int>((Bits >> 23) & 255u) - 80;

	if (Exponent >= 63)
	{
		throw std::runtime_error("The motion scale exceeds the supported range.");
	}

	if (Exponent < 0)
	{
		return Sign;
	}

	return static_cast<uint16_t>(Sign | (Exponent << 9) | ((Bits & 0x7fffffu) >> 14));
}
