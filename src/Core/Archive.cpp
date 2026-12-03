#include "Archive.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <lz4.h>
#include <xxhash.h>

struct FArchiveVector
{
	size_t Offset;
	size_t Count;
};

template<typename T>
static T ReadScalar(std::span<const uint8_t> Data, size_t Position);

static FArchiveVector FindVector(std::span<const uint8_t> Data, size_t Root, unsigned Field, size_t Alignment, size_t Width);
static std::string NormalizeArchivePath(std::string_view GamePath);

FArchive::FArchive(FPath GameDirectory)
	: Directory(std::move(GameDirectory)), Index(FFiles::ReadBytes(Directory / "data.i"))
{
	const size_t Root = ReadScalar<uint32_t>(Index, 0);
	const FArchiveVector HashEntries = FindVector(Index, Root, 3, 8, 8);
	const FArchiveVector FileEntries = FindVector(Index, Root, 4, 4, 12);
	const FArchiveVector ChunkEntries = FindVector(Index, Root, 5, 8, 24);
	if (!HashEntries.Count || HashEntries.Count != FileEntries.Count || !ChunkEntries.Count)
	{
		throw std::runtime_error("Archive index has inconsistent vectors.");
	}

	Hashes = HashEntries.Offset;
	Files = FileEntries.Offset;
	Chunks = ChunkEntries.Offset;
	FileCount = FileEntries.Count;
	ChunkCount = ChunkEntries.Count;
}

FBytes FArchive::Read(std::string_view GamePath) const
{
	const std::string Name = NormalizeArchivePath(GamePath);
	const uint64_t Wanted = XXH64(Name.data(), Name.size(), 0);
	size_t First = 0;
	size_t Last = FileCount;
	while (First < Last)
	{
		const size_t Middle = First + (Last - First) / 2;
		if (ReadScalar<uint64_t>(Index, Hashes + Middle * 8) < Wanted)
		{
			First = Middle + 1;
		}
		else
		{
			Last = Middle;
		}
	}

	if (First == FileCount || ReadScalar<uint64_t>(Index, Hashes + First * 8) != Wanted)
	{
		throw std::runtime_error("Archive entry not found: " + Name);
	}

	const size_t FileOffset = Files + First * 12;
	const uint32_t ChunkNumber = ReadScalar<uint32_t>(Index, FileOffset);
	const uint32_t Size = ReadScalar<uint32_t>(Index, FileOffset + 4);
	const uint32_t Start = ReadScalar<uint32_t>(Index, FileOffset + 8);
	if (ChunkNumber >= ChunkCount)
	{
		throw std::runtime_error("Archive file has no chunk: " + Name);
	}

	const size_t Chunk = Chunks + ChunkNumber * 24;
	const uint64_t DiskOffset = ReadScalar<uint64_t>(Index, Chunk);
	const uint32_t Packed = ReadScalar<uint32_t>(Index, Chunk + 8);
	const uint32_t Unpacked = ReadScalar<uint32_t>(Index, Chunk + 12);
	const uint8_t Volume = ReadScalar<uint8_t>(Index, Chunk + 22);
	if (Packed > 256u * 1024u * 1024u || Unpacked > 256u * 1024u * 1024u || Start > Unpacked || Size > Unpacked - Start ||
		DiskOffset > INT64_MAX)
	{
		throw std::runtime_error("Archive chunk dimensions are invalid: " + Name);
	}

	std::ifstream Input(Directory / ("data." + std::to_string(Volume)), std::ios::binary);
	FBytes Bytes(Packed);
	if (!Input.seekg(static_cast<int64_t>(DiskOffset)) || !Input.read(reinterpret_cast<char*>(Bytes.data()), Packed))
	{
		throw std::runtime_error("Cannot read archive volume: " + Name);
	}

	if (Packed != Unpacked)
	{
		FBytes Decoded(Unpacked);
		const int DecodedSize = LZ4_decompress_safe(reinterpret_cast<const char*>(Bytes.data()),
			reinterpret_cast<char*>(Decoded.data()), static_cast<int>(Packed), static_cast<int>(Unpacked));
		if (DecodedSize != static_cast<int>(Unpacked))
		{
			throw std::runtime_error("Cannot decompress archive entry: " + Name);
		}

		Bytes.swap(Decoded);
	}

	return FBytes(Bytes.begin() + Start, Bytes.begin() + Start + Size);
}

template<typename T>
static T ReadScalar(std::span<const uint8_t> Data, size_t Position)
{
	if (Position > Data.size() || sizeof(T) > Data.size() - Position)
	{
		throw std::runtime_error("Archive index entry is out of range.");
	}

	T Value{};
	std::memcpy(&Value, Data.data() + Position, sizeof(Value));
	return Value;
}

static FArchiveVector FindVector(std::span<const uint8_t> Data, size_t Root, unsigned Field, size_t Alignment, size_t Width)
{
	const int64_t Layout = static_cast<int64_t>(Root) - ReadScalar<int32_t>(Data, Root);
	const size_t Entry = sizeof(uint16_t) * (2 + Field);
	if (Layout < 0 || Entry + sizeof(uint16_t) > ReadScalar<uint16_t>(Data, static_cast<size_t>(Layout)))
	{
		throw std::runtime_error("Archive index vector is missing.");
	}

	const uint16_t Offset = ReadScalar<uint16_t>(Data, static_cast<size_t>(Layout) + Entry);
	const size_t Pointer = Root + Offset;
	const size_t Vector = Pointer + ReadScalar<uint32_t>(Data, Pointer);
	const size_t Count = ReadScalar<uint32_t>(Data, Vector);
	const size_t Start = (Vector + sizeof(uint32_t) + Alignment - 1) & ~(Alignment - 1);
	if (!Offset || Start > Data.size() || Count > (Data.size() - Start) / Width)
	{
		throw std::runtime_error("Archive index vector is outside the file.");
	}

	return {Start, Count};
}

static std::string NormalizeArchivePath(std::string_view GamePath)
{
	std::string Name(GamePath);
	for (char& Character : Name)
	{
		if (Character >= 'A' && Character <= 'Z')
		{
			Character = static_cast<char>(Character + ('a' - 'A'));
		}
		else if (Character == '\\')
		{
			Character = '/';
		}
	}

	return Name;
}
