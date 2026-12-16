#include "ActionTables.h"

#include <algorithm>
#include <set>
#include <sstream>

static constexpr std::string_view CharacterPrefix = FActionMessage::CharacterPrefix();
static constexpr EStateFile CharacterState = EStateFile::ActionEdits;

using FActionFields = std::map<std::string, std::optional<size_t>, std::less<>>;

static FActionChanges DiffCharacter(
	const FMessagePack& Stock, const FMessagePack& Reference, const FMessagePack& Imported);
static FActionFields FindActionFields(const FMessagePack& Table, size_t Record);
static std::map<std::string, size_t, std::less<>> FindCharacterRows(const FMessagePack& Table);
static bool SameCharacterLayout(const FMessagePack& Reference, const FMessagePack& Imported);
static std::string FormatActionIds(const FValue& Config);

std::string FActionTables::ActionIds() const
{
	return FormatActionIds(ActionConfig());
}

FValue FActionTables::ListCharacters()
{
	std::set<std::string, std::less<>> Characters;

	if (FZip* Archive = StockArchive())
	{
		for (const std::string& Entry : Archive->Entries(CharacterPrefix))
		{
			const std::string_view Relative = std::string_view(Entry).substr(CharacterPrefix.size());
			const std::string_view Code = Relative.substr(0, Relative.find('/'));

			if (FActionMessage::CharacterCode(Code) && Entry == FActionMessage::ActionEntry(Code))
			{
				Characters.emplace(Code);
			}
		}
	}
	else
	{
		const FValue Config = ActionConfig();
		const FPath Data =
			FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>()).parent_path().parent_path();

		for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Data))
		{
			const std::string Code = FFiles::ToUtf8(Entry.path().filename());

			if (!Entry.is_directory() || !FActionMessage::CharacterCode(Code))
			{
				continue;
			}

			const FValue Candidate = CharacterConfig(Config, Code);

			if (std::filesystem::is_regular_file(
					FFiles::FromUtf8(Candidate.at("path").get_ref<const std::string&>())) &&
				std::filesystem::is_directory(
					FFiles::FromUtf8(Candidate.at("flagsDir").get_ref<const std::string&>())) &&
				std::filesystem::is_directory(FFiles::FromUtf8(Candidate.at("fsmDir").get_ref<const std::string&>())))
			{
				Characters.insert(Code);
			}
		}
	}

	FValue Result = FValue::array();
	const FValue Roster = FFiles::ReadDocument(ModDirectory / "assets/chara.yaml");

	for (FValue::const_iterator Entry = Roster.cbegin(); Entry != Roster.cend(); ++Entry)
	{
		std::string Code = Entry.key();

		for (char& Byte : Code)
		{
			if (Byte >= 'A' && Byte <= 'Z')
			{
				Byte += 'a' - 'A';
			}
		}

		if (Characters.erase(Code) != 0)
		{
			Result.push_back(Code);
		}
	}

	for (const std::string& Code : Characters)
	{
		Result.push_back(Code);
	}

	return Result;
}

void FActionTables::SelectCharacter(std::string_view Character)
{
	const std::string Entry = FActionMessage::ActionEntry(Character);
	const FValue Config = CharacterConfig(ActionConfig(), Character);

	if (FZip* Archive = StockArchive())
	{
		if (!Archive->Contains(Entry))
		{
			throw std::runtime_error("The action catalog does not contain " + std::string(Character));
		}
	}
	else if (!std::filesystem::is_regular_file(FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>())) ||
		!std::filesystem::is_directory(FFiles::FromUtf8(Config.at("flagsDir").get_ref<const std::string&>())) ||
		!std::filesystem::is_directory(FFiles::FromUtf8(Config.at("fsmDir").get_ref<const std::string&>())))
	{
		throw std::runtime_error("The extracted action data is incomplete for " + std::string(Character));
	}

	SaveActionConfig(Config);
}

std::string FActionTables::SelectedActionPath() const
{
	return ActionConfig().at("path").get<std::string>();
}

void FActionTables::SetActionIds(std::string Text) const
{
	std::ranges::replace(Text, ',', ' ');
	std::istringstream Input(Text);
	FValue Ids = FValue::array();
	std::string Id;
	while (Input >> Id)
	{
		Ids.push_back(Id);
	}

	FValue Config = ActionConfig();
	Config["ids"] = std::move(Ids);
	SaveActionConfig(Config);
}

bool FActionTables::ImportCharacter(std::string_view Character, const FPath& Input)
{
	const FValue Characters = ListCharacters();

	if (std::ranges::find(Characters, FValue(Character)) == Characters.end())
	{
		return false;
	}

	const FMessagePack Original = LoadOriginalCharacter(Character);
	const FMessagePack Incoming(FFiles::ReadBytes(Input, 16 * 1024 * 1024));
	std::optional<FMessagePack> Previous;

	if (!SameCharacterLayout(Original, Incoming))
	{
		Previous = ReadLegacyCharacter(FActionMessage::ActionEntry(Character));
	}

	const FMessagePack& Reference = Previous && SameCharacterLayout(*Previous, Incoming) ? *Previous : Original;
	const FActionChanges Changes = DiffCharacter(Original, Reference, Incoming);

	if (Changes.empty())
	{
		return false;
	}

	FValue Edits = FValue::array();

	for (const FValue& Edit : State.ReadEdits(CharacterState))
	{
		if (Edit.at("char").get_ref<const std::string&>() != Character ||
			!Changes.contains({Edit.at("id").get<std::string>(), Edit.at("field").get<std::string>()}))
		{
			Edits.push_back(Edit);
		}
	}

	for (const FActionChanges::value_type& Change : Changes)
	{
		Edits.push_back({{"char", Character},
			{"id", Change.first.first},
			{"field", Change.first.second},
			{"value", Change.second}});
	}

	WriteCharacter(Character, Original, Edits, true);
	return true;
}

FValue FActionTables::LoadCharacter(const FValue& Names)
{
	return LoadCharacterRows(ActionConfig(), Names);
}

FValue FActionTables::LoadWorkspace(const FValue& Names)
{
	const FValue Config = ActionConfig();
	FValue Result = {{"path", Config.at("path")}, {"characters", ListCharacters()}, {"ids", FormatActionIds(Config)}};
	try
	{
		Result["rows"] = LoadCharacterRows(Config, Names);
	}
	catch (const std::exception& Error)
	{
		Result["error"] = Error.what();
	}

	return Result;
}

void FActionTables::SaveCharacter(const FValue& Rows)
{
	const std::string Character = SelectedCharacter(ActionConfig());
	const FMessagePack Original = LoadOriginalCharacter(Character);
	const std::vector<FCharacterAction> Records = FActionMessage::ReadActions(Original);
	std::set<std::string, std::less<>> Replaced;
	FValue Edits = FValue::array();

	if (!Rows.is_array())
	{
		throw std::runtime_error("Expected a list of character action rows.");
	}

	for (const FValue& Row : Rows)
	{
		const std::string& Id = Row.at("id").get_ref<const std::string&>();
		const std::vector<FCharacterAction>::const_iterator Record =
			std::ranges::find(Records, Id, &FCharacterAction::Id);

		if (Record == Records.end() || !Row.at("fields").is_array())
		{
			throw std::runtime_error("Invalid character action row: " + Id);
		}

		Replaced.insert(Id);

		for (const FValue& Field : Row.at("fields"))
		{
			const std::string& Key = Field.at("key").get_ref<const std::string&>();

			if (!Original.FindKey(Record->Node, Key))
			{
				throw std::runtime_error("Unknown character action field: " + Id + "." + Key);
			}

			if (!Field.at("value").is_null())
			{
				Edits.push_back({{"char", Character}, {"id", Id}, {"field", Key}, {"value", Field.at("value")}});
			}
		}
	}

	for (const FValue& Edit : State.ReadEdits(CharacterState))
	{
		if (Edit.at("char") != Character || !Replaced.contains(Edit.at("id").get_ref<const std::string&>()))
		{
			Edits.push_back(Edit);
		}
	}

	WriteCharacter(Character, Original, Edits);
}

void FActionTables::DeployCharacter()
{
	const std::string Character = SelectedCharacter(ActionConfig());
	WriteCharacter(Character, LoadOriginalCharacter(Character), State.ReadEdits(CharacterState), true);
}

FValue FActionTables::ActionConfig() const
{
	FValue Config = FValue::object();
	try
	{
		Config = State.Read(EStateFile::ActionSettings);
	}
	catch (const std::exception&)
	{
		// The bundled catalog supports the editor without a configured extraction path.
	}

	if (!Config["path"].is_string() || Config["path"] == "")
	{
		Config["path"] = FActionMessage::ActionEntry("pl1000");
	}

	const std::string Character = SelectedCharacter(Config);

	if (!Config["flagsDir"].is_string() || Config["flagsDir"] == "")
	{
		Config["flagsDir"] = "pl/" + Character;
	}

	if (!Config["fsmDir"].is_string() || Config["fsmDir"] == "")
	{
		Config["fsmDir"] = "system/fsm/" + Character;
	}

	if (!Config["ids"].is_array())
	{
		Config["ids"] = FValue::array({"4", "6", "954"});
	}

	return Config;
}

FValue FActionTables::CharacterConfig(const FValue& Config, std::string_view Character) const
{
	FValue Result = Config;
	const FPath Code = FFiles::FromUtf8(Character);
	const FPath Current = FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>());
	Result["path"] = FFiles::ToUtf8(
		Current.parent_path().parent_path() / Code / FFiles::FromUtf8(std::string(Character) + "_action.msg"));

	for (const char* Key : {"flagsDir", "fsmDir"})
	{
		Result[Key] =
			FFiles::ToUtf8(FFiles::FromUtf8(Config.at(Key).get_ref<const std::string&>()).parent_path() / Code);
	}

	return Result;
}

void FActionTables::SaveActionConfig(const FValue& Config) const
{
	State.Write(EStateFile::ActionSettings, Config);
}

FValue FActionTables::LoadCharacterRows(const FValue& Config, const FValue& Names)
{
	const std::string Character = SelectedCharacter(Config);
	const FMessagePack Table(ReadOriginal(
		FActionMessage::ActionEntry(Character), FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>())));
	const FActionChanges Changes = FActionMessage::CharacterChanges(Character, State.ReadEdits(CharacterState));
	FValue Rows = FValue::array();

	for (const FCharacterAction& Record : FActionMessage::ReadActions(Table))
	{
		const std::optional<size_t> Name = Table.FindKey(Record.Node, "actionName_");
		FValue Fields = FValue::array();

		for (size_t Key = Record.Node + 1; Key < Table.GetNode(Record.Node).Next;)
		{
			const size_t Field = Table.GetNode(Key).Next;
			const std::string Label = Table.Text(Key);
			const std::string Original = Label == "abilityTag_"
				? Names.value(Name ? Table.Text(*Name) : std::string(), std::string())
				: FActionMessage::ActionField(Table, Field);
			FValue Value;

			if (const FActionChanges::const_iterator Edit = Changes.find({Record.Id, Label}); Edit != Changes.end() &&
				Label != "id_" && Label != "actionName_" && Label != "abilityTag_" &&
				FActionMessage::IsActionValue(Table, Field))
			{
				Value = Edit->second;
			}

			Fields.push_back({{"key", Label}, {"original", Original}, {"value", std::move(Value)}});
			Key = Table.GetNode(Field).Next;
		}

		Rows.push_back({{"id", Record.Id}, {"fields", std::move(Fields)}});
	}

	return Rows;
}

FMessagePack FActionTables::LoadOriginalCharacter(std::string_view Character)
{
	const FValue Current = ActionConfig();
	const FValue Config = SelectedCharacter(Current) == Character ? Current : CharacterConfig(Current, Character);
	return FMessagePack(ReadOriginal(
		FActionMessage::ActionEntry(Character), FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>())));
}

std::optional<FMessagePack> FActionTables::ReadLegacyCharacter(std::string_view Name)
{
	const FPath Previous = ModDirectory / "assets/legacy-actions.zip";

	if (std::filesystem::is_regular_file(Previous))
	{
		FZip Archive(Previous);

		if (std::optional<FBytes> Data = Archive.Read(Name))
		{
			return FMessagePack(std::move(*Data));
		}
	}

	if (FZip* Archive = StockArchive())
	{
		if (std::optional<FBytes> Data = Archive->Read(Name))
		{
			return FMessagePack(std::move(*Data));
		}
	}

	return std::nullopt;
}

void FActionTables::WriteCharacter(
	std::string_view Character, const FMessagePack& Original, const FValue& Edits, bool DropStale) const
{
	const FActionMessageEdits Result = FActionMessage::BuildCharacter(Character, Original, Edits, DropStale);
	State.Write(CharacterState, {{"edits", Result.Edits}});
}

std::map<std::string, size_t, std::less<>> FActionTables::MotionReferences(
	std::string_view Character, const FValue& Edits, bool IncludeOriginal)
{
	const FMessagePack Table = LoadOriginalCharacter(Character);
	const FActionChanges Changes = FActionMessage::CharacterChanges(Character, Edits);
	std::map<std::string, size_t, std::less<>> References;

	for (const FCharacterAction& Record : FActionMessage::ReadActions(Table))
	{
		for (size_t Key = Record.Node + 1; Key < Table.GetNode(Record.Node).Next;)
		{
			const size_t Field = Table.GetNode(Key).Next;
			const std::string Name = Table.Text(Key);

			if (Name.starts_with("saveMotId"))
			{
				const FActionChanges::const_iterator Edit = Changes.find({Record.Id, Name});
				const std::string Value =
					IncludeOriginal || Edit == Changes.end() ? FActionMessage::ActionField(Table, Field) : Edit->second;

				if (!Value.empty())
				{
					++References[Value];
				}
			}

			Key = Table.GetNode(Field).Next;
		}
	}

	if (IncludeOriginal)
	{
		for (const FActionChanges::value_type& Edit : Changes)
		{
			if (Edit.first.second.starts_with("saveMotId"))
			{
				++References[Edit.second];
			}
		}
	}

	return References;
}

static FActionChanges DiffCharacter(
	const FMessagePack& Stock, const FMessagePack& Reference, const FMessagePack& Imported)
{
	const std::vector<FCharacterAction> Records = FActionMessage::ReadActions(Stock);

	if (Records.empty() || Imported.GetNode(0).Type != EMessageType::Map)
	{
		return {};
	}

	const std::set<std::string, std::less<>> Columns = FActionMessage::CharacterColumns(Stock, Records.front().Node);
	const std::map<std::string, size_t, std::less<>> OldRows = FindCharacterRows(Reference);
	const std::map<std::string, size_t, std::less<>> NewRows = FindCharacterRows(Imported);
	FActionChanges Changes;

	for (const FCharacterAction& Record : Records)
	{
		const std::map<std::string, size_t, std::less<>>::const_iterator Before = OldRows.find(Record.Id);
		const std::map<std::string, size_t, std::less<>>::const_iterator After = NewRows.find(Record.Id);

		if (Before == OldRows.end() || After == NewRows.end())
		{
			continue;
		}

		const FActionFields Fields = FindActionFields(Stock, Record.Node);
		const FActionFields OldFields = FindActionFields(Reference, Before->second);
		const FActionFields NewFields = FindActionFields(Imported, After->second);

		for (const FActionFields::value_type& Field : Fields)
		{
			const std::string& Name = Field.first;

			if (!Field.second || !Columns.contains(Name) || !FActionMessage::IsActionValue(Stock, *Field.second))
			{
				continue;
			}

			const FActionFields::const_iterator Old = OldFields.find(Name);
			const FActionFields::const_iterator New = NewFields.find(Name);

			if (Old == OldFields.end() || New == NewFields.end() || !Old->second || !New->second)
			{
				continue;
			}

			const EMessageType Type = Stock.GetNode(*Field.second).Type;

			if (Reference.GetNode(*Old->second).Type != Type || Imported.GetNode(*New->second).Type != Type ||
				!FActionMessage::IsActionValue(Reference, *Old->second) ||
				!FActionMessage::IsActionValue(Imported, *New->second))
			{
				continue;
			}

			const std::string Value = FActionMessage::ActionField(Imported, *New->second);

			if (!Value.empty() && Value != FActionMessage::ActionField(Reference, *Old->second) &&
				Value != FActionMessage::ActionField(Stock, *Field.second))
			{
				Changes.emplace(std::make_pair(Record.Id, Name), Value);
			}
		}
	}

	return Changes;
}

static FActionFields FindActionFields(const FMessagePack& Table, size_t Record)
{
	FActionFields Fields;

	for (size_t Key = Record + 1; Key < Table.GetNode(Record).Next;)
	{
		const size_t Value = Table.GetNode(Key).Next;
		const std::pair<FActionFields::iterator, bool> Entry = Fields.try_emplace(Table.Text(Key), Value);

		if (!Entry.second)
		{
			Entry.first->second.reset();
		}

		Key = Table.GetNode(Value).Next;
	}

	return Fields;
}

static std::map<std::string, size_t, std::less<>> FindCharacterRows(const FMessagePack& Table)
{
	std::map<std::string, size_t, std::less<>> Rows;

	for (const FCharacterAction& Row : FActionMessage::ReadActions(Table))
	{
		Rows.emplace(Row.Id, Row.Node);
	}

	return Rows;
}

static std::string FormatActionIds(const FValue& Config)
{
	std::string Result;

	for (const FValue& Id : Config.at("ids"))
	{
		if (!Result.empty())
		{
			Result += ' ';
		}

		Result += Id.get_ref<const std::string&>();
	}

	return Result;
}

static bool SameCharacterLayout(const FMessagePack& Reference, const FMessagePack& Imported)
{
	const FMessageNode& Root = Reference.GetNode(0);
	const FMessageNode& NewRoot = Imported.GetNode(0);

	if (Root.Type != EMessageType::Map || NewRoot.Type != EMessageType::Map || Root.Length != NewRoot.Length)
	{
		return false;
	}

	size_t NewKey = 1;

	for (size_t Key = 1; Key < Root.Next;)
	{
		const size_t OldRow = Reference.GetNode(Key).Next;
		const size_t NewRow = Imported.GetNode(NewKey).Next;

		if (!Reference.Matches(Key, Imported, NewKey) ||
			Reference.GetNode(OldRow).Length != Imported.GetNode(NewRow).Length)
		{
			return false;
		}

		const std::optional<size_t> OldId = Reference.FindKey(OldRow, "id_");
		const std::optional<size_t> NewId = Imported.FindKey(NewRow, "id_");

		if (!OldId || !NewId || !Reference.Matches(*OldId, Imported, *NewId))
		{
			return false;
		}

		size_t NewField = NewRow + 1;

		for (size_t OldField = OldRow + 1; OldField < Reference.GetNode(OldRow).Next;)
		{
			if (!Reference.Matches(OldField, Imported, NewField))
			{
				return false;
			}

			OldField = Reference.GetNode(Reference.GetNode(OldField).Next).Next;
			NewField = Imported.GetNode(Imported.GetNode(NewField).Next).Next;
		}

		Key = Reference.GetNode(OldRow).Next;
		NewKey = Imported.GetNode(NewRow).Next;
	}

	return true;
}

std::string FActionTables::SelectedCharacter(const FValue& Config)
{
	const FPath Path = FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>());
	return FFiles::ToUtf8(Path.parent_path().filename());
}
