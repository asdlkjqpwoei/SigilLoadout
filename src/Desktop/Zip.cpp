#include "Zip.h"

#include <Windows.h>
#include <algorithm>
#include <miniz.h>

struct FZipState
{
		mz_zip_archive Reader{};
		HANDLE File = INVALID_HANDLE_VALUE;
		bool Open = false;

		~FZipState()
		{
			if (Open)
			{
				mz_zip_reader_end(&Reader);
			}

			if (File != INVALID_HANDLE_VALUE)
			{
				CloseHandle(File);
			}
		}
};

static bool CompareZipEntries(const FZipEntry& Left, const FZipEntry& Right);
static bool CompareZipEntryName(const FZipEntry& Entry, std::string_view Name);
static size_t ReadZipRange(void* Context, mz_uint64 Offset, void* Buffer, size_t Count);

FZip::FZip(const FPath& Path) : State(std::make_unique<FZipState>())
{
	State->File = CreateFileW(Path.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);
	LARGE_INTEGER Length{};

	if (State->File == INVALID_HANDLE_VALUE || !GetFileSizeEx(State->File, &Length) || Length.QuadPart < 0 ||
		Length.QuadPart > 64 * 1024 * 1024)
	{
		throw std::runtime_error("Cannot read ZIP archive: " + FFiles::ToUtf8(Path));
	}

	State->Reader.m_pIO_opaque = State.get();
	State->Reader.m_pRead = ReadZipRange;

	if (!mz_zip_reader_init(
			&State->Reader, static_cast<mz_uint64>(Length.QuadPart), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
	{
		throw std::runtime_error("Cannot open ZIP archive: " + FFiles::ToUtf8(Path));
	}

	State->Open = true;
	const unsigned Count = mz_zip_reader_get_num_files(&State->Reader);
	Index.reserve(Count);

	for (unsigned Entry = 0; Entry < Count; ++Entry)
	{
		if (mz_zip_reader_is_file_a_directory(&State->Reader, Entry))
		{
			continue;
		}

		const unsigned NameLength = mz_zip_reader_get_filename(&State->Reader, Entry, nullptr, 0);

		if (NameLength == 0)
		{
			throw std::runtime_error("A ZIP archive entry is missing its name.");
		}

		std::string Name(NameLength, '\0');
		mz_zip_reader_get_filename(&State->Reader, Entry, Name.data(), NameLength);
		Name.pop_back();
		Index.push_back({std::move(Name), Entry});
	}

	std::ranges::sort(Index, CompareZipEntries);
	Index.erase(std::ranges::unique(Index, {}, &FZipEntry::Name).begin(), Index.end());
}

FZip::~FZip() = default;

bool FZip::Contains(std::string_view Name) const
{
	const std::vector<FZipEntry>::const_iterator Entry = LowerBound(Name);
	return Entry != Index.end() && Entry->Name == Name;
}

std::vector<std::string> FZip::Entries(std::string_view Prefix) const
{
	std::vector<std::string> Result;

	for (std::vector<FZipEntry>::const_iterator Entry = LowerBound(Prefix);
		Entry != Index.end() && Entry->Name.starts_with(Prefix);
		++Entry)
	{
		Result.push_back(Entry->Name);
	}

	return Result;
}

std::optional<FBytes> FZip::Read(std::string_view Name)
{
	const std::vector<FZipEntry>::const_iterator Entry = LowerBound(Name);

	if (Entry == Index.end() || Entry->Name != Name)
	{
		return {};
	}

	mz_zip_archive_file_stat Stat{};

	if (!mz_zip_reader_file_stat(&State->Reader, Entry->Number, &Stat) || Stat.m_uncomp_size > 16u * 1024u * 1024u)
	{
		throw std::runtime_error("A ZIP archive entry has an invalid size: " + std::string(Name));
	}

	FBytes Result(static_cast<size_t>(Stat.m_uncomp_size));

	if (!mz_zip_reader_extract_to_mem(&State->Reader, Entry->Number, Result.data(), Result.size(), 0))
	{
		throw std::runtime_error("Cannot decompress ZIP archive entry: " + std::string(Name));
	}

	return Result;
}

std::vector<FZipEntry>::const_iterator FZip::LowerBound(std::string_view Name) const
{
	return std::lower_bound(Index.begin(), Index.end(), Name, CompareZipEntryName);
}

static bool CompareZipEntries(const FZipEntry& Left, const FZipEntry& Right)
{
	if (Left.Name != Right.Name)
	{
		return Left.Name < Right.Name;
	}

	return Left.Number < Right.Number;
}

static bool CompareZipEntryName(const FZipEntry& Entry, std::string_view Name)
{
	return Entry.Name < Name;
}

static size_t ReadZipRange(void* Context, mz_uint64 Offset, void* Buffer, size_t Count)
{
	if (Offset > INT64_MAX || Count > MAXDWORD)
	{
		return 0;
	}

	const FZipState& State = *static_cast<FZipState*>(Context);
	LARGE_INTEGER Position{};
	Position.QuadPart = static_cast<int64_t>(Offset);
	DWORD Read = 0;

	if (!SetFilePointerEx(State.File, Position, nullptr, FILE_BEGIN) ||
		(Count != 0 && !ReadFile(State.File, Buffer, static_cast<DWORD>(Count), &Read, nullptr)))
	{
		return 0;
	}

	return Read;
}
