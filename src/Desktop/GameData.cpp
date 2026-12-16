#include "GameData.h"

#include "Motion.h"

#include <Windows.h>
#include <algorithm>
#include <regex>

static FPath CanonicalDirectory(const FPath& Directory);
static std::vector<FPath> FindSteamLibraries();
static bool IsGameDirectory(const FPath& Directory);
static std::string MotionAsset(std::string_view Character, std::string_view Motion);
static std::string NormalizeMotionId(std::string_view Value);
static FPath ReadEnvironmentPath(const wchar_t* Name);

FGameData::FGameData(FPath ModDirectory, const FState& State) : ModDirectory(std::move(ModDirectory)), State(State)
{
}

FPath FGameData::DetectGameDirectory()
{
	for (const FPath& Library : FindSteamLibraries())
	{
		const FPath Directory = Library / "steamapps/common/Granblue Fantasy Relink";

		if (IsGameDirectory(Directory))
		{
			return CanonicalDirectory(Directory);
		}
	}

	for (const wchar_t* Variable : {L"ProgramFiles(x86)", L"ProgramFiles"})
	{
		const FPath ProgramFiles = ReadEnvironmentPath(Variable);
		const FPath Directory = ProgramFiles / "Steam/steamapps/common/Granblue Fantasy Relink";

		if (!ProgramFiles.empty() && IsGameDirectory(Directory))
		{
			return CanonicalDirectory(Directory);
		}
	}

	return {};
}

FPath FGameData::GameDirectory() const
{
	try
	{
		const FValue Settings = State.Read(EStateFile::GameSettings);
		const FPath Directory = FFiles::FromUtf8(Settings.value("gameDir", std::string()));

		if (IsGameDirectory(Directory))
		{
			return CanonicalDirectory(Directory);
		}
	}
	catch (const std::exception&)
	{
		// Auto-detection also handles a missing or unreadable user configuration.
	}

	return DetectGameDirectory();
}

void FGameData::SetGameDirectory(FPath Directory)
{
	if (_wcsicmp(Directory.extension().c_str(), L".exe") == 0)
	{
		Directory = Directory.parent_path();
	}

	if (!IsGameDirectory(Directory))
	{
		throw std::runtime_error("Select a directory containing data.i and granblue_fantasy_relink.exe.");
	}

	State.Write(EStateFile::GameSettings, {{"gameDir", FFiles::ToUtf8(CanonicalDirectory(Directory))}});
	Archive.reset();
}

std::optional<FBytes> FGameData::FindAsset(std::string_view Name)
{
	const FArchive* Source = OpenArchive();
	return Source ? Source->Find(Name) : std::nullopt;
}

const FArchive* FGameData::OpenArchive()
{
	const FPath Directory = GameDirectory();

	if (Directory.empty())
	{
		Archive.reset();
		return nullptr;
	}

	const FPath Index = Directory / "data.i";
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(Index);
	const uintmax_t Size = std::filesystem::file_size(Index);

	if (!Archive || ArchiveDirectory != Directory || ArchiveTime != Time || ArchiveSize != Size)
	{
		Archive.emplace(Directory);
		ArchiveDirectory = Directory;
		ArchiveTime = Time;
		ArchiveSize = Size;
	}

	return &*Archive;
}

FBytes FGameData::ReadAsset(std::string_view Name)
{
	std::optional<FBytes> Data = FindAsset(Name);

	if (!Data)
	{
		throw std::runtime_error(
			"The game archive does not contain " + std::string(Name) + ". Check the game directory in Settings.");
	}

	return std::move(*Data);
}

FValue FGameData::InspectMotion(std::string_view Character, std::string_view Motion)
{
	return FMotion::Inspect(ReadAsset(MotionAsset(Character, Motion))).ToValue();
}

double FGameData::MotionScale(std::string_view Character, std::string_view Motion)
{
	const std::string Name = MotionAsset(Character, Motion);
	const double Original = FMotion::Inspect(ReadAsset(Name)).Length();
	const FPath Path = OverridePath(Name);

	if (!std::filesystem::exists(Path))
	{
		return 1.0;
	}

	const double Edited = FMotion::Inspect(FFiles::ReadBytes(Path)).Length();
	return Original == 0 ? 1.0 : Edited / Original;
}

FValue FGameData::ScaleMotion(std::string_view Character, std::string_view Motion, double Factor)
{
	const std::string Name = MotionAsset(Character, Motion);
	FBytes Data = ReadAsset(Name);
	const FPath Path = OverridePath(Name);

	if (Factor == 1.0)
	{
		const FValue Original = FMotion::Inspect(Data).ToValue();
		std::filesystem::remove(Path);
		return Original;
	}

	const FValue Edited = FMotion::Scale(Data, Factor).ToValue();
	FFiles::WriteBytes(Path, Data);
	return Edited;
}

FPath FGameData::OverridePath(std::string_view Name) const
{
	return ModDirectory / "GBFR/data" / FFiles::FromUtf8(Name);
}

static FPath CanonicalDirectory(const FPath& Directory)
{
	std::error_code Error;
	const FPath Resolved = std::filesystem::canonical(Directory, Error);
	return Error ? Directory : Resolved;
}

static std::vector<FPath> FindSteamLibraries()
{
	std::wstring Root(32768, L'\0');
	DWORD Length = static_cast<DWORD>(Root.size() * sizeof(wchar_t));

	if (RegGetValueW(
			HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, Root.data(), &Length) !=
			ERROR_SUCCESS ||
		Length <= sizeof(wchar_t))
	{
		return {};
	}

	Root.resize(Length / sizeof(wchar_t) - 1);
	std::vector<FPath> Libraries{FPath(Root).make_preferred()};
	try
	{
		const FBytes Bytes = FFiles::ReadBytes(Libraries.front() / "steamapps/libraryfolders.vdf", 4 * 1024 * 1024);
		const std::string Vdf(Bytes.begin(), Bytes.end());
		static const std::regex Paths(R"VDF("path"\s+"([^"]+)")VDF");

		for (std::sregex_iterator Match(Vdf.begin(), Vdf.end(), Paths); Match != std::sregex_iterator(); ++Match)
		{
			std::string Path = (*Match)[1].str();

			for (size_t Position = Path.find("\\\\"); Position != std::string::npos;
				Position = Path.find("\\\\", Position + 1))
			{
				Path.erase(Position, 1);
			}

			const FPath Library = FFiles::FromUtf8(Path).make_preferred();

			if (std::ranges::find(Libraries, Library) == Libraries.end())
			{
				Libraries.push_back(Library);
			}
		}
	}
	catch (const std::exception&)
	{
		// The default Steam library can still be used without libraryfolders.vdf.
	}

	return Libraries;
}

static bool IsGameDirectory(const FPath& Directory)
{
	std::error_code Error;
	return !Directory.empty() && std::filesystem::is_regular_file(Directory / "data.i", Error) &&
		std::filesystem::is_regular_file(Directory / "granblue_fantasy_relink.exe", Error);
}

static std::string MotionAsset(std::string_view Character, std::string_view Motion)
{
	const std::string CharacterId = NormalizeMotionId(Character);
	const std::string MotionId = NormalizeMotionId(Motion);

	if (CharacterId.size() != 6 || !CharacterId.starts_with("pl") ||
		CharacterId.find_first_not_of("0123456789", 2) != std::string::npos || MotionId.size() != 4 ||
		MotionId.find_first_not_of("0123456789abcdef") != std::string::npos)
	{
		throw std::runtime_error("Invalid character or motion identifier.");
	}

	return "pl/" + CharacterId + "/" + CharacterId + "_" + MotionId + ".mot";
}

static std::string NormalizeMotionId(std::string_view Value)
{
	const size_t First = Value.find_first_not_of(" \t\r\n");

	if (First == std::string_view::npos)
	{
		return {};
	}

	std::string Result(Value.substr(First, Value.find_last_not_of(" \t\r\n") - First + 1));

	for (char& Character : Result)
	{
		if (Character >= 'A' && Character <= 'Z')
		{
			Character += 'a' - 'A';
		}
	}

	return Result;
}

static FPath ReadEnvironmentPath(const wchar_t* Name)
{
	const DWORD Length = GetEnvironmentVariableW(Name, nullptr, 0);

	if (!Length)
	{
		return {};
	}

	std::wstring Value(Length, L'\0');
	const DWORD Written = GetEnvironmentVariableW(Name, Value.data(), Length);

	if (!Written || Written >= Length)
	{
		return {};
	}

	Value.resize(Written);
	return FPath(Value);
}
