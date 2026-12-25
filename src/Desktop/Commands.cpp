#include "Commands.h"

#include "MasteryActivity.h"

#include <algorithm>
#include <array>
#include <set>

static const char* ImportEditor(ETable Table);

FCommands::FCommands(FPath ModDirectory, FState State)
	: AssetDirectory(ModDirectory / "assets"), CacheDirectory(FFiles::CacheDirectory(ModDirectory)),
	  State(std::move(State)), Game(ModDirectory, this->State), Actions(Game, ModDirectory, this->State)
{
}

FValue FCommands::Execute(std::string_view Method, const FValue& Arguments)
{
	if (Method == "startup.Load")
	{
		return LoadStartup(Arguments.at(0).get_ref<const std::string&>());
	}

	PrepareState();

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
		return LanguageAsset("chara.lang", Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "loadoutservice.GemNames")
	{
		return LanguageAsset("sigils.lang", Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "editservice.SkillTable")
	{
		return Asset("skill_status");
	}

	if (Method == "editservice.SkillMap")
	{
		return LanguageAsset("skill.lang", Arguments.at(0).get_ref<const std::string&>());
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
		return LanguageAsset("limit_bonus.lang", Arguments.at(0).get_ref<const std::string&>());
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
		return LanguageAsset("skillboard.lang", Arguments.at(0).get_ref<const std::string&>());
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
		return FMasteryActivity::Read(CacheDirectory);
	}

	if (Method == "extras.SaveExtraMasteries")
	{
		State.Write(EStateFile::ExtraMasteries, {{"characters", NormalizeMasteries(Arguments.at(0))}});
		return nullptr;
	}

	if (Method == "actionsservice.LoadActionNames")
	{
		const std::string& Language = Arguments.at(0).get_ref<const std::string&>();
		return Asset("chara.action.lang").value(Language, FValue::object());
	}

	if (Method == "actionsservice.LoadBuffLabels")
	{
		return LanguageAsset("buff_labels", Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "actionsservice.LoadParamLabels")
	{
		const std::string_view Language = Arguments.empty()
			? std::string_view("zh")
			: std::string_view(Arguments.at(0).get_ref<const std::string&>());
		return LanguageAsset("param_labels", Language);
	}

	if (Method.starts_with("gameservice.") || Method.starts_with("actionsservice."))
	{
		return CallAction(Method, Arguments);
	}

	throw std::runtime_error("Unknown desktop command.");
}

FValue FCommands::ImportTable(const FPath& Path)
{
	PrepareState();
	const std::string Filename = FFiles::ToUtf8(Path.filename());

	for (const FTableSchema& Schema : FTableSchema::Supported())
	{
		if (_stricmp(Filename.c_str(), Schema.Name.data()) == 0)
		{
			return ImportBinaryTable(Schema, Path);
		}
	}

	const std::string Action = FActionMessage::ArchivePath(Filename);

	if (Action.empty())
	{
		return {{"ignored", true}};
	}

	constexpr std::string_view CharacterData = FActionMessage::CharacterPrefix();
	const bool Imported = Action.starts_with(CharacterData)
		? Actions.ImportCharacter(std::string_view(Action).substr(CharacterData.size(), 6), Path)
		: Actions.ImportGlobal(std::string_view(Action).substr(FActionMessage::GlobalsPrefix().size()), Path);
	return Imported ? FValue{{"editor", "actions"}} : FValue{{"ignored", true}};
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

const FValue& FCommands::LanguageAsset(std::string_view Name, std::string_view Language)
{
	const FValue& Data = Asset(Name);
	const FValue::const_iterator Found = Data.find(Language);
	return Found == Data.end() ? Data.at("zh") : Found.value();
}

FValue FCommands::LoadEdits(EStateFile File)
{
	const FTableSchema& Schema = FTableSchema::ForEditor(File);
	return FTableEdit::FilterEdits(Schema, State.ReadEdits(File), TableEditKeys(Schema));
}

FValue FCommands::LoadStartup(std::string_view DefaultLanguage)
{
	FValue Data = FValue::object();
	FValue Config;
	try
	{
		PrepareState();
		Config = State.Read(EStateFile::Loadout);
	}
	catch (const std::exception& Error)
	{
		Data["errors"]["config"] = Error.what();
	}

	std::string_view Language = DefaultLanguage;
	const FValue::const_iterator SavedLanguage = Config.find("lang");

	if (SavedLanguage != Config.end() && SavedLanguage->is_string())
	{
		const std::string& Value = SavedLanguage->get_ref<const std::string&>();

		if (Value == "en" || Value == "ja" || Value == "ko" || Value == "zh")
		{
			Language = Value;
		}
	}

	Data["lang"] = Language;
	using FCatalog = std::pair<const char*, std::string_view>;
	static constexpr std::array<FCatalog, 5> Sources{{
		{"charaNames", "chara.lang"},
		{"charaTable", "chara"},
		{"exclusives", "sigils.chara"},
		{"names", "sigils.lang"},
		{"sigils", "sigils"},
	}};

	for (const FCatalog& Source : Sources)
	{
		try
		{
			Data[Source.first] =
				Source.second.ends_with(".lang") ? LanguageAsset(Source.second, Language) : Asset(Source.second);
		}
		catch (const std::exception& Error)
		{
			Data["errors"][Source.first] = Error.what();
		}
	}

	Data["config"] = std::move(Config);
	return Data;
}

void FCommands::SaveEdits(EStateFile File, const FValue& List)
{
	if (List.is_null())
	{
		return;
	}

	const FTableSchema& Schema = FTableSchema::ForEditor(File);
	FValue Document = State.Read(File);
	Document["edits"] = FTableEdit::FilterEdits(Schema, List, TableEditKeys(Schema));
	State.Write(File, Document);
}

FValue FCommands::ImportBinaryTable(const FTableSchema& Schema, const FPath& Path)
{
	const FTable Stock(Schema.Type, Game.ReadAsset(Schema.ArchivePath()));
	const FTable Custom(Schema.Type, FFiles::ReadBytes(Path));
	const FTableEditKeys& Keys = TableEditKeys(Schema);
	const FValue Delta = FTableEdit::FilterImport(Schema, Stock.Diff(Custom), Keys);
	FValue Incoming = FTableEdit::ExtractImported(Schema, Delta);

	if (Incoming.empty())
	{
		return {{"ignored", true}};
	}

	FValue Document = State.Read(Schema.Editor);
	const FValue Previous = FTableEdit::FilterEdits(Schema, Document.value("last_import", FValue::array()), Keys);
	const FValue Current = FTableEdit::FilterEdits(Schema, Document.at("edits"), Keys);
	Document["edits"] = FTableEdit::MergeImport(Current, Previous, Incoming, Schema.Editor);
	Document["last_import"] = std::move(Incoming);
	State.Write(Schema.Editor, Document);
	return {{"editor", ImportEditor(Schema.Type)}};
}

void FCommands::PrepareState()
{
	if (!StatePrepared)
	{
		State.MigrateImports(AssetDirectory);
		StatePrepared = true;
	}
}

const FTableEditKeys& FCommands::TableEditKeys(const FTableSchema& Schema)
{
	const std::map<ETable, FTableEditKeys>::const_iterator Found = EditorKeys.find(Schema.Type);

	if (Found != EditorKeys.end())
	{
		return Found->second;
	}

	return EditorKeys.emplace(Schema.Type, FTableEdit::LoadKeys(Schema, AssetDirectory)).first->second;
}

FValue FCommands::CallAction(std::string_view Method, const FValue& Arguments)
{
	if (Method == "actionsservice.ActionIDs")
	{
		return Actions.ActionIds();
	}

	if (Method == "actionsservice.Deploy")
	{
		Actions.Deploy();
		return nullptr;
	}

	if (Method == "actionsservice.DeployMissingTracks")
	{
		Actions.DeployMissingTracks(Arguments.at(0).get_ref<const std::string&>());
		return nullptr;
	}

	if (Method == "actionsservice.ListCharacters")
	{
		return Actions.ListCharacters();
	}

	if (Method == "actionsservice.ListFsm")
	{
		return Actions.ListFsm();
	}

	if (Method == "actionsservice.ListGlobalParams")
	{
		return Actions.ListGlobals();
	}

	if (Method == "actionsservice.ListHiddenMotions")
	{
		return Actions.ListHiddenMotions();
	}

	if (Method == "actionsservice.ListTracks")
	{
		return Actions.ListTracks(Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "actionsservice.LoadBuffs")
	{
		return LoadBuffs();
	}

	if (Method == "actionsservice.LoadCharacterActions")
	{
		return Actions.LoadCharacter(LanguageAsset("chara.action.lang", "zh"));
	}

	if (Method == "actionsservice.LoadFlags" || Method == "actionsservice.LoadFlagsOriginal")
	{
		const FActionTrackId Track = FActionTrackId::Parse(
			Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1).get_ref<const std::string&>(), "flags");
		return Actions.LoadFlags(Track, Method == "actionsservice.LoadFlagsOriginal");
	}

	if (Method == "actionsservice.LoadFsm")
	{
		return Actions.LoadFsm(Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "actionsservice.LoadGlobalParam")
	{
		return Actions.LoadGlobal(Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "actionsservice.LoadStatusCatalog")
	{
		return LoadStatusCatalog(Arguments.at(0).get_ref<const std::string&>());
	}

	if (Method == "actionsservice.LoadTrack" || Method == "actionsservice.LoadTrackOriginal")
	{
		const FActionTrackId Track = FActionTrackId::Parse(Arguments.at(0).get_ref<const std::string&>(),
			Arguments.at(1).get_ref<const std::string&>(),
			Arguments.at(2).get_ref<const std::string&>());
		return Actions.LoadTrack(Track, Method == "actionsservice.LoadTrackOriginal");
	}

	if (Method == "actionsservice.LoadWorkspace")
	{
		return Actions.LoadWorkspace(LanguageAsset("chara.action.lang", "zh"));
	}

	if (Method == "actionsservice.Path")
	{
		return Actions.SelectedActionPath();
	}

	if (Method == "actionsservice.SaveActions")
	{
		Actions.SaveCharacter(Arguments.at(0));
		return nullptr;
	}

	if (Method == "actionsservice.SaveFlags")
	{
		const FActionTrackId Track = FActionTrackId::Parse(
			Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1).get_ref<const std::string&>(), "flags");
		Actions.SaveFlags(Track, Arguments.at(2));
		return nullptr;
	}

	if (Method == "actionsservice.SaveGlobalParam")
	{
		Actions.SaveGlobal(Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1));
		return nullptr;
	}

	if (Method == "actionsservice.SaveTracks")
	{
		Actions.SaveTracks(Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1));
		return nullptr;
	}

	if (Method == "actionsservice.SetActionIDs")
	{
		Actions.SetActionIds(Arguments.at(0).get<std::string>());
		return nullptr;
	}

	if (Method == "actionsservice.SetCharacter")
	{
		Actions.SelectCharacter(Arguments.at(0).get_ref<const std::string&>());
		return nullptr;
	}

	if (Method == "gameservice.DetectGameDirAuto")
	{
		return FFiles::ToUtf8(FGameData::DetectGameDirectory());
	}

	if (Method == "gameservice.GameDirInfo")
	{
		return FFiles::ToUtf8(Game.GameDirectory());
	}

	if (Method == "gameservice.MotInfo")
	{
		return Game.InspectMotion(
			Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1).get_ref<const std::string&>());
	}

	if (Method == "gameservice.MotScale")
	{
		return Game.MotionScale(
			Arguments.at(0).get_ref<const std::string&>(), Arguments.at(1).get_ref<const std::string&>());
	}

	if (Method == "gameservice.ScaleMotRootMotion")
	{
		return Game.ScaleMotion(Arguments.at(0).get_ref<const std::string&>(),
			Arguments.at(1).get_ref<const std::string&>(),
			Arguments.at(2).get<double>());
	}

	if (Method == "gameservice.SetGameDir")
	{
		Game.SetGameDirectory(FFiles::FromUtf8(Arguments.at(0).get_ref<const std::string&>()));
		return nullptr;
	}

	throw std::runtime_error("Unknown action command: " + std::string(Method));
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

static const char* ImportEditor(ETable Table)
{
	switch (Table)
	{
		case ETable::LimitBonus:
		{
			return "limitBonus";
		}
		case ETable::SigilStatus:
		{
			return "sigilEditor";
		}
		case ETable::SkillboardActions:
		{
			return "skillboard";
		}
		default:
		{
			return nullptr;
		}
	}
}
