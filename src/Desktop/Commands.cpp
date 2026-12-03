#include "Commands.h"

#include "Archive.h"
#include "MasteryActivity.h"

#include <cctype>
#include <format>
#include <set>

static std::string ArchiveMessageName(std::string Filename);
static const char* ImportEditor(ETable Table);

FCommands::FCommands(FPath ModDirectory, FState State)
	: AssetDirectory(ModDirectory / "assets"), State(std::move(State)), Codec(ModDirectory / "SigilActionCodec.exe")
{
}

FValue FCommands::Execute(std::string_view Method, const FValue& Arguments)
{
	if (Method == "loadoutservice.LoadSigils")
	{
		return Asset("sigils").dump();
	}

	if (Method == "loadoutservice.LoadExclusives")
	{
		return Asset("sigils.chara").dump();
	}

	if (Method == "loadoutservice.LoadConfig")
	{
		return State.Read(EStateFile::Loadout).dump();
	}

	if (Method == "loadoutservice.SaveLoadout")
	{
		const FValue Payload = FValue::parse(Arguments.at(0).get_ref<const std::string&>());
		FState::ParseLoadout(Payload);
		State.Write(EStateFile::Loadout, Payload);
		return nullptr;
	}

	if (Method == "loadoutservice.CharaNames")
	{
		return LanguageAsset("chara.lang", Arguments);
	}

	if (Method == "loadoutservice.GemNames")
	{
		return LanguageAsset("sigils.lang", Arguments);
	}

	if (Method == "editservice.SkillTable")
	{
		return Asset("skill_status");
	}

	if (Method == "editservice.SkillMap")
	{
		return LanguageAsset("skill.lang", Arguments);
	}

	if (Method == "editservice.LoadEdits")
	{
		return LoadEdits(EStateFile::SigilEdits);
	}

	if (Method == "editservice.SaveEdits")
	{
		SaveEdits(EStateFile::SigilEdits, Arguments.at(0));
		return nullptr;
	}

	if (Method == "limitbonusservice.Characters")
	{
		return Asset("chara");
	}

	if (Method == "limitbonusservice.LoadLimitBonusCharacters")
	{
		return Asset("limit_bonus");
	}

	if (Method == "limitbonusservice.LoadLimitBonus")
	{
		return LanguageAsset("limit_bonus.lang", Arguments);
	}

	if (Method == "limitbonusservice.LoadLimitBonusEdits")
	{
		return LoadEdits(EStateFile::LimitBonus);
	}

	if (Method == "limitbonusservice.SaveLimitBonusEdits")
	{
		SaveEdits(EStateFile::LimitBonus, Arguments.at(0));
		return nullptr;
	}

	if (Method == "skillboardservice.LoadSkillboardCharacters")
	{
		return Asset("skillboard");
	}

	if (Method == "skillboardservice.LoadSkillboard")
	{
		return LanguageAsset("skillboard.lang", Arguments);
	}

	if (Method == "skillboardservice.LoadSkillboardEdits")
	{
		return LoadEdits(EStateFile::Skillboard);
	}

	if (Method == "skillboardservice.SaveSkillboardEdits")
	{
		SaveEdits(EStateFile::Skillboard, Arguments.at(0));
		return nullptr;
	}

	if (Method == "extras.LoadExtraMasteries")
	{
		return NormalizeMasteries(State.Read(EStateFile::ExtraMasteries).at("characters"));
	}

	if (Method == "extras.LoadMasteryRules")
	{
		return Asset("mastery_rules");
	}

	if (Method == "extras.LoadNativeMasteries")
	{
		return FMasteryActivity::Read(State.GetDirectory());
	}

	if (Method == "extras.SaveExtraMasteries")
	{
		State.Write(EStateFile::ExtraMasteries, {{"characters", NormalizeMasteries(Arguments.at(0))}});
		return nullptr;
	}

	if (Method == "extras.ImportSummary")
	{
		return GetImportSummary();
	}

	if (Method == "extras.GetHotkey")
	{
		return State.Read(EStateFile::Settings).value("hotkey", 112);
	}

	if (Method == "extras.ChooseHotkey")
	{
		const int Key = Arguments.at(0).get<int>();
		if (Key < 112 || Key > 123)
		{
			throw std::runtime_error("The overlay shortcut must be F1 through F12.");
		}

		FValue Settings = State.Read(EStateFile::Settings);
		Settings["hotkey"] = Key;
		State.Write(EStateFile::Settings, Settings);
		return Key;
	}

	if (Method.starts_with("gameservice.") || Method.starts_with("actionsservice."))
	{
		return CallAction(Method, Arguments);
	}

	throw std::runtime_error("Unknown desktop command.");
}

FValue FCommands::ImportTable(const FPath& Path)
{
	const std::string Filename = FFiles::ToUtf8(Path.filename());
	FValue Imports = State.Read(EStateFile::Imports);
	for (const FTableSchema& Schema : FTableSchema::Supported())
	{
		if (_stricmp(Filename.c_str(), Schema.Name.data()) == 0)
		{
			const FPath Game = FFiles::FromUtf8(CallAction("gameservice.GameDirInfo", FValue::array()).get<std::string>());
			if (Game.empty())
			{
				throw std::runtime_error("Select the game executable in Settings before importing a binary table.");
			}

			const FArchive Archive(Game);
			const FTable Stock(Schema.Type, Archive.Read(Schema.ArchivePath()));
			const FTable Custom(Schema.Type, FFiles::ReadBytes(Path));
			const FValue Delta = Stock.Diff(Custom);
			if (Schema.Editor)
			{
				const FValue& Tables = Imports.at("tables");
				const FValue Previous = FTableEdit::ExtractImported(Schema, Tables.value(Schema.Name, FValue()));
				const FValue Incoming = FTableEdit::ExtractImported(Schema, Delta);
				const FValue Edits = FTableEdit::MergeImport(State.ReadEdits(*Schema.Editor, Imports), Previous, Incoming, *Schema.Editor);
				State.WriteEdits(*Schema.Editor, Edits, Imports);
			}

			Imports["tables"][Schema.Name] = Delta;
			State.Write(EStateFile::Imports, Imports);
			FValue Report = GetImportSummary();
			if (const char* Editor = ImportEditor(Schema.Type))
			{
				Report["editor"] = Editor;
			}

			return Report;
		}
	}

	const std::string Action = ArchiveMessageName(Filename);
	if (Action.empty())
	{
		throw std::runtime_error("Unsupported table: " + Filename);
	}

	const FValue ActionImport = Codec.Call("imports.ImportActionTable", {Action, FFiles::ToUtf8(Path)});
	Imports["actions"][ActionImport.at("path").get<std::string>()] = ActionImport.at("changes");
	State.Write(EStateFile::Imports, Imports);
	FValue Report = GetImportSummary();
	Report["editor"] = "actions";
	return Report;
}

const FValue& FCommands::Asset(std::string_view Name)
{
	const std::map<std::string, FValue, std::less<>>::iterator Found = Catalogs.find(Name);
	if (Found != Catalogs.end())
	{
		return Found->second;
	}

	FValue Data = FFiles::ReadDocument(AssetDirectory / (std::string(Name) + ".yaml"));
	return Catalogs.emplace(Name, std::move(Data)).first->second;
}

FValue FCommands::LanguageAsset(std::string_view Name, const FValue& Arguments)
{
	const FValue& Data = Asset(Name);
	const std::string& Language = Arguments.at(0).get_ref<const std::string&>();
	const FValue::const_iterator Found = Data.find(Language);
	return Found == Data.end() ? Data.at("zh") : Found.value();
}

FValue FCommands::LoadEdits(EStateFile File)
{
	FValue List = State.ReadEdits(File, State.Read(EStateFile::Imports));
	if (List.is_null())
	{
		return FValue::array();
	}

	if (!List.is_array())
	{
		throw std::runtime_error("Expected an edits array.");
	}

	return List;
}

void FCommands::SaveEdits(EStateFile File, const FValue& List)
{
	if (List.is_null())
	{
		return;
	}

	FValue Workspace = State.Read(EStateFile::Imports);
	State.WriteEdits(File, List, Workspace);
	State.Write(EStateFile::Imports, Workspace);
}

FValue FCommands::CallAction(std::string_view Method, const FValue& Arguments)
{
	return Codec.Call(Method, Arguments);
}

FValue FCommands::GetImportSummary()
{
	const FValue Report = State.Read(EStateFile::Imports);
	FValue Tables = FValue::object();
	FValue Details = FValue::object();
	for (const FTableSchema& Schema : FTableSchema::Supported())
	{
		const FValue& AllTables = Report.at("tables");
		const FValue::const_iterator Table = AllTables.find(Schema.Name);
		if (Table == AllTables.end())
		{
			continue;
		}

		const FValue& Changes = Table.value().at("changes");
		Tables[Schema.Name] = Changes.size();
		FValue Fields = FValue::array();
		for (const FValue& Row : Changes)
		{
			for (const FValue& Word : Row.at("words"))
			{
				const size_t Offset = Word.at(0).get<size_t>();
				if (!Schema.IsValueField(Offset))
				{
					Fields.push_back({
						{"row", Row.at("row").get<size_t>() + 1},
						{"offset", std::format("0x{:02X}", Offset)},
						{"original", std::format("0x{:08X}", Word.at(1).get<uint32_t>())},
						{"value", std::format("0x{:08X}", Word.at(2).get<uint32_t>())},
					});
				}
			}
		}

		if (!Fields.empty())
		{
			Details[Schema.Name] = std::move(Fields);
		}
	}

	FValue Names = FValue::array();
	for (FValue::const_iterator Action = Report.at("actions").begin(); Action != Report.at("actions").end(); ++Action)
	{
		Names.push_back(Action.key());
	}

	return {{"tables", std::move(Tables)}, {"actions", std::move(Names)}, {"details", std::move(Details)}};
}

FValue FCommands::NormalizeMasteries(const FValue& Characters)
{
	const FValue& Catalog = Asset("skillboard");
	if (!Characters.is_object() || Characters.size() > Catalog.size())
	{
		throw std::runtime_error("Invalid extra mastery selection.");
	}

	const FValue& Roster = Asset("chara");
	FValue Result = FValue::object();
	for (const FValue& Character : Catalog)
	{
		const std::string& Id = Character.at("id").get_ref<const std::string&>();
		const std::string& Hash = Roster.at(Id).at("hash").get_ref<const std::string&>();
		const FValue::const_iterator Selected = Characters.find(Hash);
		if (Selected == Characters.end())
		{
			continue;
		}

		if (!Selected->is_array() || Selected->size() > 512)
		{
			throw std::runtime_error("Invalid mastery list for " + Id);
		}

		std::set<std::string_view> Skills;
		for (const FValue& Tree : Character.at("types"))
		{
			for (const FValue& Tier : Tree.at("skills"))
			{
				for (const FValue& Row : Tier.at("rows"))
				{
					Skills.emplace(Row.at("hash").get_ref<const std::string&>());
				}
			}
		}

		std::set<std::string> Keys;
		for (const FValue& Key : *Selected)
		{
			const std::string Effect = FState::PrintHash(FState::ParseHash(Key.get_ref<const std::string&>()));
			if (Skills.contains(Effect))
			{
				Keys.insert(Effect);
			}
		}

		if (!Keys.empty())
		{
			Result[Hash] = Keys;
		}
	}

	return Result;
}

static std::string ArchiveMessageName(std::string Filename)
{
	for (char& Character : Filename)
	{
		Character = static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));
	}

	if (!Filename.ends_with(".msg"))
	{
		return {};
	}

	if (Filename.starts_with("pl") && Filename.size() == 17 && Filename.ends_with("_action.msg") &&
		Filename.find_first_not_of("0123456789abcdef", 2) == 6)
	{
		return "system/player/data/" + Filename.substr(0, 6) + '/' + Filename;
	}

	return "system/player/" + Filename;
}

static const char* ImportEditor(ETable Table)
{
	switch (Table)
	{
	case ETable::LimitBonus:
		return "limitBonus";
	case ETable::SigilStatus:
		return "sigilEditor";
	case ETable::SkillboardActions:
		return "skillboard";
	default:
		return nullptr;
	}
}
