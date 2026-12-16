#include "Archive.h"

#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <lz4.h>
#include <mutex>
#include <xxhash.h>

struct FArchiveVector
{
		size_t Offset;
		size_t Count;
};

struct FArchiveVolumeVersion
{
		DWORD Serial;
		DWORD IndexHigh;
		DWORD IndexLow;
		DWORD TimeHigh;
		DWORD TimeLow;
		uint64_t Length;

		bool operator==(const FArchiveVolumeVersion&) const = default;
};

struct FArchiveChunkCache
{
		std::mutex Lock;
		FArchiveVolumeVersion Version{};
		uint32_t Chunk = UINT32_MAX;
		FBytes Bytes;
};

static constexpr size_t MaxCachedChunkSize = 24 * 1024 * 1024;

template <typename T> static T ReadScalar(std::span<const uint8_t> Data, size_t Position);

static FArchiveVector FindVector(
	std::span<const uint8_t> Data, size_t Root, unsigned Field, size_t Alignment, size_t Width);
static std::string NormalizeArchivePath(std::string_view GamePath);
static FBytes ReadVolumeRange(HANDLE Volume, uint64_t Offset, uint32_t Size, std::string_view Name);
static std::optional<FArchiveVolumeVersion> ReadVolumeVersion(HANDLE Volume, uint64_t Length);

FArchive::FArchive(FPath GameDirectory)
	: Directory(std::move(GameDirectory)), Index(FFiles::ReadBytes(Directory / "data.i")),
	  Cache(std::make_shared<FArchiveChunkCache>())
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

bool FArchive::Contains(std::string_view GamePath) const
{
	return FindFileOffset(NormalizeArchivePath(GamePath)).has_value();
}

std::optional<FBytes> FArchive::Find(std::string_view GamePath) const
{
	const std::string Name = NormalizeArchivePath(GamePath);
	const std::optional<size_t> FileOffset = FindFileOffset(Name);

	if (!FileOffset)
	{
		return {};
	}

	const uint32_t ChunkNumber = ReadScalar<uint32_t>(Index, *FileOffset);
	const uint32_t Size = ReadScalar<uint32_t>(Index, *FileOffset + 4);
	const uint32_t Start = ReadScalar<uint32_t>(Index, *FileOffset + 8);

	if (ChunkNumber >= ChunkCount)
	{
		throw std::runtime_error("Archive file has no chunk: " + Name);
	}

	const size_t Chunk = Chunks + ChunkNumber * 24;
	const uint64_t DiskOffset = ReadScalar<uint64_t>(Index, Chunk);
	const uint32_t Packed = ReadScalar<uint32_t>(Index, Chunk + 8);
	const uint32_t Unpacked = ReadScalar<uint32_t>(Index, Chunk + 12);
	const uint8_t Volume = ReadScalar<uint8_t>(Index, Chunk + 22);

	if (Packed > 256u * 1024u * 1024u || Unpacked > 256u * 1024u * 1024u || Start > Unpacked ||
		Size > Unpacked - Start || DiskOffset > INT64_MAX)
	{
		throw std::runtime_error("Archive chunk dimensions are invalid: " + Name);
	}

	const FPath VolumePath = Directory / ("data." + std::to_string(Volume));
	const HANDLE RawVolume = CreateFileW(VolumePath.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (RawVolume == INVALID_HANDLE_VALUE)
	{
		throw std::runtime_error("Cannot read archive volume: " + Name);
	}

	const std::unique_ptr<void, decltype(&CloseHandle)> File(RawVolume, CloseHandle);
	LARGE_INTEGER Length{};

	if (!GetFileSizeEx(File.get(), &Length) || Length.QuadPart < 0 ||
		DiskOffset > static_cast<uint64_t>(Length.QuadPart) ||
		Packed > static_cast<uint64_t>(Length.QuadPart) - DiskOffset)
	{
		throw std::runtime_error("Cannot read archive volume: " + Name);
	}

	if (Packed == Unpacked)
	{
		return ReadVolumeRange(File.get(), DiskOffset + Start, Size, Name);
	}

	const std::optional<FArchiveVolumeVersion> Version = Unpacked <= MaxCachedChunkSize
		? ReadVolumeVersion(File.get(), static_cast<uint64_t>(Length.QuadPart))
		: std::nullopt;

	if (Version)
	{
		const std::lock_guard Guard(Cache->Lock);

		if (Cache->Chunk == ChunkNumber && Cache->Version == *Version)
		{
			return FBytes(Cache->Bytes.begin() + Start, Cache->Bytes.begin() + Start + Size);
		}
	}

	const FBytes Bytes = ReadVolumeRange(File.get(), DiskOffset, Packed, Name);
	FBytes Decoded(Unpacked);
	const int DecodedSize = LZ4_decompress_safe(reinterpret_cast<const char*>(Bytes.data()),
		reinterpret_cast<char*>(Decoded.data()),
		static_cast<int>(Packed),
		static_cast<int>(Unpacked));

	if (DecodedSize != static_cast<int>(Unpacked))
	{
		throw std::runtime_error("Cannot decompress archive entry: " + Name);
	}

	FBytes Result(Decoded.begin() + Start, Decoded.begin() + Start + Size);

	if (Version)
	{
		const std::lock_guard Guard(Cache->Lock);
		Cache->Chunk = ChunkNumber;
		Cache->Version = *Version;
		Cache->Bytes = std::move(Decoded);
	}

	return Result;
}

FBytes FArchive::Read(std::string_view GamePath) const
{
	std::optional<FBytes> Data = Find(GamePath);

	if (!Data)
	{
		throw std::runtime_error("Archive entry not found: " + std::string(GamePath));
	}

	return std::move(*Data);
}

std::optional<size_t> FArchive::FindFileOffset(std::string_view NormalizedPath) const
{
	const uint64_t Wanted = XXH64(NormalizedPath.data(), NormalizedPath.size(), 0);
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
		return {};
	}

	return Files + First * 12;
}

template <typename T> static T ReadScalar(std::span<const uint8_t> Data, size_t Position)
{
	if (Position > Data.size() || sizeof(T) > Data.size() - Position)
	{
		throw std::runtime_error("Archive index entry is out of range.");
	}

	T Value{};
	std::memcpy(&Value, Data.data() + Position, sizeof(Value));
	return Value;
}

static FArchiveVector FindVector(
	std::span<const uint8_t> Data, size_t Root, unsigned Field, size_t Alignment, size_t Width)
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

static FBytes ReadVolumeRange(HANDLE Volume, uint64_t Offset, uint32_t Size, std::string_view Name)
{
	LARGE_INTEGER Position{};
	Position.QuadPart = static_cast<int64_t>(Offset);

	if (!SetFilePointerEx(Volume, Position, nullptr, FILE_BEGIN))
	{
		throw std::runtime_error("Cannot seek archive volume: " + std::string(Name));
	}

	FBytes Bytes(Size);
	size_t Completed = 0;
	while (Completed < Bytes.size())
	{
		DWORD Read = 0;
		const DWORD Requested = static_cast<DWORD>(std::min<size_t>(Bytes.size() - Completed, 16 * 1024 * 1024));

		if (!ReadFile(Volume, Bytes.data() + Completed, Requested, &Read, nullptr) || !Read)
		{
			throw std::runtime_error("Cannot read archive volume: " + std::string(Name));
		}

		Completed += Read;
	}

	return Bytes;
}

static std::optional<FArchiveVolumeVersion> ReadVolumeVersion(HANDLE Volume, uint64_t Length)
{
	BY_HANDLE_FILE_INFORMATION Info{};

	if (!GetFileInformationByHandle(Volume, &Info) || (Info.nFileIndexHigh == 0 && Info.nFileIndexLow == 0))
	{
		return {};
	}

	return FArchiveVolumeVersion{Info.dwVolumeSerialNumber,
		Info.nFileIndexHigh,
		Info.nFileIndexLow,
		Info.ftLastWriteTime.dwHighDateTime,
		Info.ftLastWriteTime.dwLowDateTime,
		Length};
}
