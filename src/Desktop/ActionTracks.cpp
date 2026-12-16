#include "ActionTables.h"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

static constexpr size_t TrackSizeLimit = 16u << 20;

static const FActionTrackEdit* FindEdit(
	const std::vector<FActionTrackEdit>& Edits, std::string_view Character, const FActionTrackId& Track);
static void ReplaceEdit(std::vector<FActionTrackEdit>& Edits, FActionTrackEdit Edit);
static bool TrackOrder(const FActionTrackId& Left, const FActionTrackId& Right);

void FActionTables::Deploy()
{
	DeployCharacter();
	const FActionTrackSource Source = OpenTrackSource();
	CommitTracks(Source, ReadTrackEdits(), {}, false);
	DeployGlobals();
}

void FActionTables::DeployMissingTracks(std::string_view Motion)
{
	if (!FActionTrackId::IsMotion(Motion))
	{
		throw std::runtime_error("Invalid animation number.");
	}

	const FActionTrackSource Source = OpenTrackSource();
	CommitTracks(Source, ReadTrackEdits(), Motion, true);
}

FValue FActionTables::ListTracks(std::string_view Motion)
{
	if (!FActionTrackId::IsMotion(Motion))
	{
		throw std::runtime_error("Invalid animation number.");
	}

	const FActionTrackSource Source = OpenTrackSource();
	const std::vector<FActionTrackEdit> Edits = ReadTrackEdits();
	std::set<FActionTrackId, decltype(&TrackOrder)> Tracks(&TrackOrder);

	if (const FZip* Archive = StockArchive())
	{
		const std::string Directory = "pl/" + Source.Character + '/';

		for (const std::string& Name : Archive->Entries(Directory + Source.Character + '_' + std::string(Motion) + '_'))
		{
			if (const std::optional<FActionTrackId> Match =
					FActionTrackId::FromFilename(Source.Character, std::string_view(Name).substr(Directory.size())))
			{
				Tracks.insert(*Match);
			}
		}
	}

	if (std::filesystem::is_directory(Source.Extracted))
	{
		for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Source.Extracted))
		{
			if (Entry.path().extension() != ".xml")
			{
				continue;
			}

			const std::optional<FActionTrackId> Match =
				FActionTrackId::FromFilename(Source.Character, FFiles::ToUtf8(Entry.path().filename()));

			if (Match && Match->Motion == Motion)
			{
				Tracks.insert(*Match);
			}
		}
	}

	for (const FActionTrackEdit& Edit : Edits)
	{
		if (Edit.Character == Source.Character && Edit.Track.Motion == Motion)
		{
			Tracks.insert(Edit.Track);
		}
	}

	FValue Result = FValue::array();

	for (const FActionTrackId& Track : Tracks)
	{
		const FActionTrackEdit* Edit = FindEdit(Edits, Source.Character, Track);
		const std::optional<FBxmNode> Node = Edit ? FBxm::ParseXml(Edit->Xml) : OriginalTrack(Source, Track);

		if (!Node)
		{
			throw std::runtime_error("Cannot find original track " + Track.BaseName(Source.Character));
		}

		const FValue Table = FActionTrackData::Table(*Node, Track.Sub);
		Result.push_back({{"sub", Track.Sub}, {"kind", Track.Kind}, {"rows", Table.at("rows").size()}});
	}

	return Result;
}

FValue FActionTables::LoadFlags(const FActionTrackId& Track, bool Original)
{
	return ReadTrackView(Track, Original, true);
}

FValue FActionTables::LoadTrack(const FActionTrackId& Track, bool Original)
{
	return ReadTrackView(Track, Original, false);
}

void FActionTables::SaveFlags(const FActionTrackId& Track, const FValue& Rows)
{
	const FActionTrackSource Source = OpenTrackSource();
	std::vector<FActionTrackEdit> Edits = ReadTrackEdits();
	ReplaceEdit(Edits, FActionTrackData::Edit(Source.Character, Track, FValue(), Rows));
	CommitTracks(Source, Edits, Track.Motion, false);
}

void FActionTables::SaveTracks(std::string_view Motion, const FValue& Tables)
{
	if (!FActionTrackId::IsMotion(Motion) || (!Tables.is_array() && !Tables.is_null()))
	{
		throw std::runtime_error("Expected an animation number and a list of tracks.");
	}

	const FActionTrackSource Source = OpenTrackSource();
	std::vector<FActionTrackEdit> Edits = ReadTrackEdits();

	for (const FValue& Table : Tables)
	{
		const FActionTrackId Track = FActionTrackId::Parse(
			Motion, Table.at("sub").get_ref<const std::string&>(), Table.at("kind").get_ref<const std::string&>());
		ReplaceEdit(Edits, FActionTrackData::Edit(Source.Character, Track, Table, Table.at("rows")));
	}

	CommitTracks(Source, Edits, Motion, false);
}

void FActionTables::CommitTracks(const FActionTrackSource& Source,
	const std::vector<FActionTrackEdit>& Edits,
	std::string_view Motion,
	bool MissingOnly)
{
	FValue Kept = FValue::array();
	std::vector<FPath> Restored;
	std::map<FPath, FBytes> Files;

	for (const FActionTrackEdit& Edit : Edits)
	{
		if (Edit.Character != Source.Character)
		{
			Kept.push_back(Edit.Write());
			continue;
		}

		const FBxmNode Current = FBxm::ParseXml(Edit.Xml);
		const std::optional<FBxmNode> Original = OriginalTrack(Source, Edit.Track);
		const FPath Output = TrackOutput(Source, Edit.Track);

		if (Original && *Original == Current)
		{
			Restored.push_back(Output);
			continue;
		}

		Kept.push_back(Edit.Write());

		if ((Motion.empty() || Edit.Track.Motion == Motion) && (!MissingOnly || !std::filesystem::exists(Output)))
		{
			Files.try_emplace(Output, FBxm::Encode(Current));
		}
	}

	for (const FPath& File : Restored)
	{
		std::filesystem::remove(File);
	}

	State.Write(EStateFile::TrackEdits, {{"edits", std::move(Kept)}});

	for (const std::pair<const FPath, FBytes>& File : Files)
	{
		FFiles::WriteBytes(File.first, File.second);
	}
}

FActionTrackSource FActionTables::OpenTrackSource()
{
	const FValue Config = ActionConfig();
	std::string Character = SelectedCharacter(Config);

	if (Character.size() != 6 ||
		Character.substr(0, 2).find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos ||
		!FActionTrackId::IsMotion(std::string_view(Character).substr(2)))
	{
		throw std::runtime_error("Invalid animation character code.");
	}

	return {std::move(Character),
		FFiles::FromUtf8(Config.at("flagsDir").get_ref<const std::string&>()),
		Game.OpenArchive()};
}

std::optional<FBxmNode> FActionTables::OriginalTrack(const FActionTrackSource& Source, const FActionTrackId& Track)
{
	const std::string Base = Track.BaseName(Source.Character);
	const FPath File = Source.Extracted / FFiles::FromUtf8(Base);
	const std::string Entry = "pl/" + Source.Character + '/' + Base + ".bxm";

	if (const std::optional<FBytes> Bytes = FindOriginal(Entry, FPath(File).concat(".bxm"), Source.Installed))
	{
		return FBxm::Decode(*Bytes);
	}

	const FPath Xml = FPath(File).concat(".xml");

	if (std::filesystem::is_regular_file(Xml))
	{
		const FBytes Bytes = FFiles::ReadBytes(Xml, TrackSizeLimit);
		return FBxm::ParseXml(std::string_view(reinterpret_cast<const char*>(Bytes.data()), Bytes.size()));
	}

	return {};
}

std::vector<FActionTrackEdit> FActionTables::ReadTrackEdits() const
{
	std::vector<FActionTrackEdit> Edits;
	const FValue Source = State.ReadEdits(EStateFile::TrackEdits);
	Edits.reserve(Source.size());

	for (const FValue& Edit : Source)
	{
		Edits.push_back(FActionTrackEdit::Read(Edit));
	}

	return Edits;
}

FValue FActionTables::ReadTrackView(const FActionTrackId& Track, bool Original, bool Flags)
{
	const FActionTrackSource Source = OpenTrackSource();
	const std::vector<FActionTrackEdit> Edits = Original ? std::vector<FActionTrackEdit>() : ReadTrackEdits();
	const FActionTrackEdit* Edit = FindEdit(Edits, Source.Character, Track);
	const std::optional<FBxmNode> Baseline = OriginalTrack(Source, Track);
	const std::optional<FBxmNode> Edited = Edit ? std::optional(FBxm::ParseXml(Edit->Xml)) : std::nullopt;
	const std::optional<FBxmNode>& Current = Edited ? Edited : Baseline;

	if (!Current)
	{
		throw std::runtime_error("Cannot find original track " + Track.BaseName(Source.Character));
	}

	FValue View = Flags ? FActionTrackData::Flags(*Current) : FActionTrackData::Table(*Current, Track.Sub);

	if (Original)
	{
		return View;
	}

	FValue& Rows = Flags ? View : View.at("rows");
	FValue BaseRows = FValue::array();

	if (Edited && Baseline)
	{
		BaseRows =
			Flags ? FActionTrackData::Flags(*Baseline) : FActionTrackData::Table(*Baseline, Track.Sub).at("rows");
	}

	const FValue Marks = Edit ? Edit->Marks : FValue();
	Rows = FActionTrackData::RestoreRows(std::move(Rows), BaseRows, Marks, Flags);
	return View;
}

FPath FActionTables::TrackOutput(const FActionTrackSource& Source, const FActionTrackId& Track) const
{
	return ModDirectory / "GBFR/data/pl" / FFiles::FromUtf8(Source.Character) /
		FFiles::FromUtf8(Track.BaseName(Source.Character) + ".bxm");
}

static const FActionTrackEdit* FindEdit(
	const std::vector<FActionTrackEdit>& Edits, std::string_view Character, const FActionTrackId& Track)
{
	for (const FActionTrackEdit& Edit : Edits)
	{
		if (Edit.Character == Character && Edit.Track == Track)
		{
			return &Edit;
		}
	}

	return nullptr;
}

static void ReplaceEdit(std::vector<FActionTrackEdit>& Edits, FActionTrackEdit Edit)
{
	for (FActionTrackEdit& Existing : Edits)
	{
		if (Existing.Character == Edit.Character && Existing.Track == Edit.Track)
		{
			Existing = std::move(Edit);
			return;
		}
	}

	Edits.push_back(std::move(Edit));
}

static bool TrackOrder(const FActionTrackId& Left, const FActionTrackId& Right)
{
	return std::tuple(Left.Motion, FActionTrackId::KindOrder(Left.Kind), Left.Sub) <
		std::tuple(Right.Motion, FActionTrackId::KindOrder(Right.Kind), Right.Sub);
}
