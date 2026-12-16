#include "ActionTables.h"

#include <xxhash.h>

#include <charconv>
#include <set>

struct FMotionTrackFile
{
		FPath Path;
		uint64_t Digest = 0;
		size_t Size = 0;
};

using FMotionTracks = std::map<std::string, FMotionTrackFile, std::less<>>;
using FMotions = std::map<std::string, FMotionTracks, std::less<>>;
using FMotionCounts = std::map<std::string, size_t, std::less<>>;

static constexpr size_t XmlSizeLimit = 16u << 20;

static std::string ClosestMotion(std::string_view Motion, const FMotions& Files);
static bool HasFsmFlag(const FBytes& Bytes);
static bool SameTrack(const FMotionTrackFile& Left, const FMotionTrackFile& Right);

FValue FActionTables::ListHiddenMotions()
{
	const FActionTrackSource Source = OpenTrackSource();
	FValue Result = FValue::array();

	if (!std::filesystem::is_directory(Source.Extracted))
	{
		return Result;
	}

	FMotions Files;
	std::set<std::string, std::less<>> FsmMotions;

	for (const std::filesystem::directory_entry& File : std::filesystem::directory_iterator(Source.Extracted))
	{
		if (File.path().extension() != ".xml")
		{
			continue;
		}

		const std::optional<FActionTrackId> Track =
			FActionTrackId::FromFilename(Source.Character, FFiles::ToUtf8(File.path().filename()));

		if (!Track || (Track->Sub != "0" && Track->Kind != "flags"))
		{
			continue;
		}

		try
		{
			const FBytes Bytes = FFiles::ReadBytes(File.path(), XmlSizeLimit);

			if (Track->Kind == "flags" && HasFsmFlag(Bytes))
			{
				FsmMotions.insert(Track->Motion);
			}

			if (Track->Sub == "0")
			{
				Files[Track->Motion].emplace(
					Track->Kind, FMotionTrackFile{File.path(), XXH64(Bytes.data(), Bytes.size(), 0), Bytes.size()});
			}
		}
		catch (const std::exception&)
		{
			if (Track->Sub == "0")
			{
				Files[Track->Motion].try_emplace(Track->Kind);
			}
		}
	}

	if (Files.empty())
	{
		return Result;
	}

	const FValue Edits = State.ReadEdits(EStateFile::ActionEdits);
	const FMotionCounts Referenced = MotionReferences(Source.Character, Edits, true);
	std::map<std::string, FValue, std::less<>> OtherReferences;

	if (StockArchive())
	{
		std::set<std::string, std::less<>> Characters;

		for (const FValue& Code : ListCharacters())
		{
			Characters.insert(Code.get<std::string>());
		}

		for (const std::string& Character : Characters)
		{
			if (Character == Source.Character)
			{
				continue;
			}

			try
			{
				for (const std::pair<const std::string, size_t>& Ref : MotionReferences(Character, Edits, false))
				{
					if (Files.contains(Ref.first) && !Referenced.contains(Ref.first))
					{
						OtherReferences[Ref.first].push_back({{"char", Character}, {"count", Ref.second}});
					}
				}
			}
			catch (const std::exception&)
			{
				// A missing or unsupported action table contributes no references.
			}
		}
	}

	for (const std::pair<const std::string, FMotionTracks>& Motion : Files)
	{
		if (Referenced.contains(Motion.first))
		{
			continue;
		}

		const std::string Group =
			Motion.second.contains("attack") || FsmMotions.contains(Motion.first) ? "skill" : "other";
		const std::string Duplicate = ClosestMotion(Motion.first, Files);
		Result.push_back({{"motion", Motion.first},
			{"name", ""},
			{"group", Group},
			{"refByOtherChars", OtherReferences[Motion.first]},
			{"duplicateOf", Duplicate},
			{"duplicateReferenced", !Duplicate.empty() && Referenced.contains(Duplicate)}});
	}

	return Result;
}

static std::string ClosestMotion(std::string_view Motion, const FMotions& Files)
{
	const FMotionTracks& Current = Files.find(Motion)->second;
	size_t Best = 0;
	std::string Match;

	for (const std::pair<const std::string, FMotionTracks>& Other : Files)
	{
		if (Other.first == Motion)
		{
			continue;
		}

		size_t Shared = 0;

		for (const std::pair<const std::string, FMotionTrackFile>& Track : Current)
		{
			const FMotionTracks::const_iterator Candidate = Other.second.find(Track.first);

			if (Candidate != Other.second.end() && SameTrack(Track.second, Candidate->second))
			{
				++Shared;
			}
		}

		if (Shared > Best)
		{
			Best = Shared;
			Match = Other.first;
		}
	}

	return Match;
}

static bool HasFsmFlag(const FBytes& Bytes)
{
	const std::string_view Xml(reinterpret_cast<const char*>(Bytes.data()), Bytes.size());
	static constexpr std::string_view Field = "Flag1=\"";

	for (size_t Start = Xml.find(Field); Start != std::string_view::npos; Start = Xml.find(Field, Start + Field.size()))
	{
		const char* Begin = Xml.data() + Start + Field.size();
		uint64_t Bits = 0;
		const std::from_chars_result Result = std::from_chars(Begin, Xml.data() + Xml.size(), Bits);

		if (Result.ec == std::errc() && Result.ptr != Xml.data() + Xml.size() && *Result.ptr == '"' && (Bits & 16))
		{
			return true;
		}
	}

	return false;
}

static bool SameTrack(const FMotionTrackFile& Left, const FMotionTrackFile& Right)
{
	if (Left.Path.empty() || Right.Path.empty() || Left.Size != Right.Size || Left.Digest != Right.Digest)
	{
		return false;
	}

	try
	{
		return FFiles::ReadBytes(Left.Path, XmlSizeLimit) == FFiles::ReadBytes(Right.Path, XmlSizeLimit);
	}
	catch (const std::exception&)
	{
		return false;
	}
}
