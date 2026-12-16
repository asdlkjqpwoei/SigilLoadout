#include "ActionTables.h"

#include <algorithm>
#include <set>

static constexpr std::string_view GlobalsPrefix = FActionMessage::GlobalsPrefix();
static constexpr EStateFile GlobalState = EStateFile::GlobalParamEdits;
static constexpr size_t TableSizeLimit = 16 * 1024 * 1024;

FActionTables::FActionTables(FGameData& Game, FPath ModDirectory, const FState& State)
	: Game(Game), ModDirectory(std::move(ModDirectory)), State(State)
{
}

bool FActionTables::ImportGlobal(std::string_view Table, const FPath& Input)
{
	const FValue Tables = ListGlobals();

	if (std::ranges::find(Tables, FValue(Table)) == Tables.end())
	{
		return false;
	}

	const FMessagePack Original = LoadOriginalGlobal(Table);
	const FMessagePack Imported(FFiles::ReadBytes(Input, TableSizeLimit));
	std::map<std::string, size_t, std::less<>> Fields;

	for (const FMessageField& Field : Imported.Fields())
	{
		Fields.emplace(Field.Path, Field.Node);
	}

	FValue Changes = FValue::array();

	for (const FMessageField& Field : Original.Fields())
	{
		const EMessageType Type = Original.GetNode(Field.Node).Type;
		const std::map<std::string, size_t, std::less<>>::const_iterator Incoming = Fields.find(Field.Path);

		if (!FActionMessage::IsGlobalValue(Type) || Incoming == Fields.end() ||
			Imported.GetNode(Incoming->second).Type != Type)
		{
			continue;
		}

		const std::string Value = Imported.Text(Incoming->second);

		if (!Value.empty() && Value != Original.Text(Field.Node))
		{
			Changes.push_back({{"key", Field.Path}, {"value", Value}});
		}
	}

	if (Changes.empty())
	{
		return false;
	}

	SaveGlobal(Table, Changes);
	return true;
}

FValue FActionTables::ListGlobals()
{
	std::vector<std::string> Names;

	if (FZip* Archive = StockArchive())
	{
		for (const std::string& Entry : Archive->Entries(GlobalsPrefix))
		{
			const std::string_view Table = std::string_view(Entry).substr(GlobalsPrefix.size());

			if (Table.ends_with(".msg") && Table.find('/') == std::string_view::npos)
			{
				Names.emplace_back(Table);
			}
		}
	}
	else if (const FPath Directory = ExtractedPlayerDirectory(); !Directory.empty())
	{
		for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Directory))
		{
			if (Entry.is_regular_file() && Entry.path().extension() == ".msg")
			{
				Names.push_back(FFiles::ToUtf8(Entry.path().filename()));
			}
		}

		std::ranges::sort(Names);
	}

	return Names;
}

FValue FActionTables::LoadGlobal(std::string_view Table)
{
	const FMessagePack Original = LoadOriginalGlobal(Table);
	const FGlobalChanges Changes = FActionMessage::GlobalEdits(Table, State.ReadEdits(GlobalState));
	FValue Fields = FValue::array();

	for (const FMessageField& Field : Original.Fields())
	{
		FValue Row = {{"key", Field.Path}, {"original", Original.Text(Field.Node)}, {"value", nullptr}};
		const EMessageType Type = Original.GetNode(Field.Node).Type;

		if (!FActionMessage::IsGlobalValue(Type))
		{
			Row["kind"] = "readonly";
			Fields.push_back(std::move(Row));
			continue;
		}

		Row["kind"] = Type == EMessageType::Boolean ? "bool" : "string";

		if (const FGlobalChanges::const_iterator Edit = Changes.find(Field.Path); Edit != Changes.end())
		{
			Row["value"] = Edit->second;
		}

		Fields.push_back(std::move(Row));
	}

	return Fields;
}

void FActionTables::SaveGlobal(std::string_view Table, const FValue& Fields)
{
	if (!Fields.is_array())
	{
		throw std::runtime_error("Expected a list of global parameter fields.");
	}

	const FMessagePack Original = LoadOriginalGlobal(Table);
	const FValue Previous = State.ReadEdits(GlobalState);
	FGlobalChanges Changes = FActionMessage::GlobalEdits(Table, Previous);

	for (const FValue& Field : Fields)
	{
		const std::string& Path = Field.at("key").get_ref<const std::string&>();
		const FValue& Value = Field.at("value");

		if (Value.is_null() || Value == "")
		{
			Changes.erase(Path);
		}
		else
		{
			Changes[Path] = Value.get<std::string>();
		}
	}

	WriteGlobalChanges(Table, Original, Previous, std::move(Changes), false);
}

void FActionTables::DeployGlobals()
{
	std::set<std::string, std::less<>> Tables;

	for (const FValue& Edit : State.ReadEdits(GlobalState))
	{
		Tables.insert(Edit.at("table").get<std::string>());
	}

	for (const std::string& Table : Tables)
	{
		const FMessagePack Original = LoadOriginalGlobal(Table);
		const FValue Previous = State.ReadEdits(GlobalState);
		WriteGlobalChanges(Table, Original, Previous, FActionMessage::GlobalEdits(Table, Previous), true);
	}
}

void FActionTables::WriteGlobalChanges(std::string_view Table,
	const FMessagePack& Original,
	const FValue& Previous,
	FGlobalChanges Changes,
	bool DropStale) const
{
	const FActionMessageEdits Result =
		FActionMessage::BuildGlobal(Table, Original, Previous, std::move(Changes), DropStale);
	State.Write(GlobalState, {{"edits", Result.Edits}});
}

FPath FActionTables::ExtractedPlayerDirectory() const
{
	try
	{
		const FPath Table = FFiles::FromUtf8(State.Read(EStateFile::ActionSettings).value("path", std::string()));
		return Table.parent_path().parent_path().parent_path();
	}
	catch (const std::exception&)
	{
		// An unreadable optional extraction path is equivalent to an unset path.
	}

	return {};
}

std::optional<FBytes> FActionTables::FindOriginal(
	std::string_view Name, const FPath& Extracted, const FArchive* Installed)
{
	if (Installed)
	{
		if (std::optional<FBytes> Data = Installed->Find(Name))
		{
			return Data;
		}
	}
	else if (FZip* Archive = StockArchive())
	{
		if (std::optional<FBytes> Data = Archive->Read(Name))
		{
			return Data;
		}
	}

	if (!Extracted.empty() && std::filesystem::is_regular_file(Extracted))
	{
		return FFiles::ReadBytes(Extracted, TableSizeLimit);
	}

	return {};
}

bool FActionTables::HasOriginal(std::string_view Name, const FPath& Extracted, const FArchive* Installed)
{
	const FZip* Bundled = Installed ? nullptr : StockArchive();
	return (Installed && Installed->Contains(Name)) || (Bundled && Bundled->Contains(Name)) ||
		(!Extracted.empty() && std::filesystem::is_regular_file(Extracted));
}

FMessagePack FActionTables::LoadOriginalGlobal(std::string_view Table)
{
	const FPath Directory = ExtractedPlayerDirectory();
	FMessagePack Message(ReadOriginal(
		FActionMessage::GlobalTableName(Table), Directory.empty() ? FPath() : Directory / FFiles::FromUtf8(Table)));

	if (Message.GetNode(0).Type != EMessageType::Map)
	{
		throw std::runtime_error("The root of the global parameter table must be a map.");
	}

	return Message;
}

FBytes FActionTables::ReadOriginal(std::string_view Name, const FPath& Extracted)
{
	std::optional<FBytes> Data = FindOriginal(Name, Extracted, Game.OpenArchive());

	if (!Data)
	{
		throw std::runtime_error("Cannot find the original game asset: " + std::string(Name));
	}

	return std::move(*Data);
}

FZip* FActionTables::StockArchive()
{
	if (!Stock)
	{
		const FPath Path = ModDirectory / "assets/data.zip";

		if (std::filesystem::is_regular_file(Path))
		{
			Stock.emplace(Path);
		}
	}

	return Stock ? &*Stock : nullptr;
}
