#include "Commands.h"
#include "Tests.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>

static void TestActionEdits(FCommands& Commands);
static void TestActionLocales(FCommands& Commands);
static void TestCaptains(FCommands& Commands);
static void TestCharacterImportFields(FCommands& Commands, FGameData& Game, const FState& State);
static void TestGlobalParameterLocales(FCommands& Commands);
static void TestImport(FCommands& Commands, const FPath& Package, const FPath& Custom, const FState& State);
static void TestImportedMessage(FGameData& Game, const FState& State, std::string_view Name, const FPath& Input);
static void TestMasteryConfig(FCommands& Commands);
static void TestMotionOverride(FCommands& Commands);
static void TestNativeActionCatalogs(FCommands& Commands);
static void TestSigilEdits(FCommands& Commands, const FValue& Stock);

int RunImportTests(int Count, wchar_t** Arguments)
{
	if (Count != 4)
	{
		std::cerr
			<< "Usage: SigilLoadoutTest imports <package mod directory> <test mod data directory> <scratch state directory>\n";
		return 2;
	}

	try
	{
		const FPath Scratch = std::filesystem::absolute(Arguments[3]);

		if (std::filesystem::exists(Scratch) && !std::filesystem::is_empty(Scratch))
		{
			throw std::runtime_error("The import test needs an empty scratch state directory.");
		}

		const FState State(Scratch);
		FCommands Commands(Arguments[1], State);
		TestCaptains(Commands);
		TestMasteryConfig(Commands);
		TestMotionOverride(Commands);
		TestNativeActionCatalogs(Commands);
		TestActionLocales(Commands);
		TestGlobalParameterLocales(Commands);
		TestImport(Commands, Arguments[1], Arguments[2], State);
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}

static void TestActionEdits(FCommands& Commands)
{
	FValue Global = Commands.Execute("actionsservice.LoadGlobalParam", {"guardparam.msg"});
	bool Cleared = false;

	for (FValue& Field : Global)
	{
		if (Field.at("value").is_null())
		{
			continue;
		}

		const std::string Key = Field.at("key").get<std::string>();
		const FValue Original = Field.at("original");
		Require(Original != Field.at("value"), "The global import replaced the original placeholder.");
		std::cout << Key << ": original " << Original << ", imported " << Field.at("value") << '\n';
		Field["value"] = nullptr;
		Commands.Execute("actionsservice.SaveGlobalParam", {"guardparam.msg", FValue::array({Field})});
		Global = Commands.Execute("actionsservice.LoadGlobalParam", {"guardparam.msg"});

		for (const FValue& Reloaded : Global)
		{
			if (Reloaded.at("key") == Key)
			{
				Cleared = Reloaded.at("value").is_null() && Reloaded.at("original") == Original;
				break;
			}
		}

		break;
	}

	Require(Cleared, "Clearing an imported global parameter did not recover the original.");

	for (const char* Character : {"pl0000", "pl0100", "pl2600"})
	{
		Commands.Execute("actionsservice.SetCharacter", {Character});
		const FValue Actions = Commands.Execute("actionsservice.LoadCharacterActions", FValue::array());
		size_t Changes = 0;

		for (const FValue& Action : Actions)
		{
			for (const FValue& Field : Action.at("fields"))
			{
				if (!Field.at("value").is_null())
				{
					Require(Field.at("value") != Field.at("original"), "An imported action changed the placeholder.");
					++Changes;
				}
			}
		}

		Require(Changes != 0, "The action editor could not see the imported changes.");
		std::cout << Character << ": " << Changes << " editable action fields\n";
	}
}

static void TestActionLocales(FCommands& Commands)
{
	const FValue Chinese = Commands.Execute("actionsservice.LoadActionNames", {"zh"});
	const FValue English = Commands.Execute("actionsservice.LoadActionNames", {"en"});
	Require(English.is_object() && English.size() == Chinese.size(),
		"English action label coverage differs from the stock catalog.");
	Require(English.at("\u93e1\u82b1\u6c34\u6708(\u7a81\u9032\u65ac\u308a)") == "Kyokasuigetsu",
		"Narmaya's Kyokasuigetsu did not use the official English title.");
	Require(English.at("\u5239\u90a3(\u30c1\u30e3\u30fc\u30b8\u65ac\u308a)") == "Setsuna",
		"Narmaya's Setsuna did not use the official English title.");

	for (FValue::const_iterator Name = Chinese.cbegin(); Name != Chinese.cend(); ++Name)
	{
		const FValue::const_iterator Localized = English.find(Name.key());
		Require(
			Localized != English.cend() && Localized->is_string() && !Localized->get_ref<const std::string&>().empty(),
			"An action lacks an English label.");
	}

	Require(Commands.Execute("actionsservice.LoadActionNames", {"unknown"}).empty(),
		"An unknown action locale used another language.");
	std::cout << English.size() << " action names have English labels.\n";
}

static void TestCaptains(FCommands& Commands)
{
	const FValue Names = Commands.Execute("loadoutservice.CharaNames", {"zh"});
	const FValue Roster = Commands.Execute("limitbonusservice.Characters", FValue::array());
	const FValue Exclusives =
		FValue::parse(Commands.Execute("loadoutservice.LoadExclusives", FValue::array()).get<std::string>());
	Require(Names.at("PL0000") == "\xe5\x8f\xa4\xe5\x85\xb0", "Gran has the wrong Chinese label.");
	Require(Names.at("PL0100") == "\xe5\xa7\xac\xe5\xa1\x94", "Djeeta has the wrong Chinese label.");

	for (const std::string_view Code : {"PL0000", "PL0100"})
	{
		const FValue& Hash = Roster.at(Code).at("hash");
		bool Found = false;

		for (const FValue& Exclusive : Exclusives)
		{
			if (Exclusive.at("hash") == Hash)
			{
				Found = Exclusive.at("player").get_ref<const std::string&>() == Code;
				break;
			}
		}

		Require(Found, "An exclusive sigil row used the wrong captain ID.");
	}

	std::cout << "Gran and Djeeta have independent names and exclusive rows.\n";
}

static void TestCharacterImportFields(FCommands& Commands, FGameData& Game, const FState& State)
{
	const std::string_view Character = "pl2600";
	const FMessagePack Original(Game.ReadAsset(FActionMessage::ActionEntry(Character)));
	const std::vector<FCharacterAction> Records = FActionMessage::ReadActions(Original);
	Require(!Records.empty(), "The Beatrix action table is empty.");
	const FCharacterAction& First = Records.front();
	const std::optional<size_t> Name = Original.FindKey(First.Node, "actionName_");
	const std::optional<size_t> Points = Original.FindKey(First.Node, "usePoint_");
	Require(Name && Points, "The action fixture is missing its read-only name or editable contribution points.");

	const FPath Source = State.GetDirectory() / "mixed" / "pl2600_action.msg";
	const FBytes Mixed = Original.ReplaceScalars({{*Name, "Ignored import name"}, {*Points, "713"}});
	FFiles::WriteBytes(Source, Mixed);
	Require(Commands.ImportTable(Source) == FValue{{"editor", "actions"}},
		"A read-only field blocked a valid action edit.");

	const FValue Edits = State.ReadEdits(EStateFile::ActionEdits);
	const FActionChanges Changes = FActionMessage::CharacterChanges(Character, Edits);
	Require(!Changes.contains({First.Id, "actionName_"}) && Changes.at({First.Id, "usePoint_"}) == "713",
		"The mixed import lost its editable field or kept the read-only one.");
}

static void TestImport(FCommands& Commands, const FPath& Package, const FPath& Custom, const FState& State)
{
	const FValue Stock = Commands.Execute("editservice.SkillTable", FValue::array());
	const FPath Tables = Custom / "system" / "table";

	struct FImportCase
	{
			const char* Filename;
			const char* EditorName;
			EStateFile Editor;
	};

	const std::array<FImportCase, 2> BinaryTables{{
		{"skill_status.tbl", "sigilEditor", EStateFile::SigilEdits},
		{"skillboard_effect_action_parts.tbl", "skillboard", EStateFile::Skillboard},
	}};

	for (const FImportCase& Table : BinaryTables)
	{
		const FValue Result = Commands.ImportTable(Tables / Table.Filename);
		Require(Result.value("editor", std::string()) == Table.EditorName, "The import returned the wrong editor.");
		const FValue Document = State.Read(Table.Editor);
		Require(!Document.at("edits").empty() && Document.at("edits") == Document.at("last_import"),
			"The edited table was not saved in its editor's file.");
	}

	const FValue SigilEdits = State.Read(EStateFile::SigilEdits);
	const FValue MasteryEdits = State.Read(EStateFile::Skillboard);

	for (const char* Name : {"skillboard_group.tbl", "skillboard_unlock.tbl", "pl2600_parameter.msg"})
	{
		Require(
			Commands.ImportTable(Tables / Name) == FValue{{"ignored", true}}, "A file without an editor was accepted.");
	}

	const FPath Player = Custom / "system" / "player";
	FGameData Game(Package, State);
	size_t Messages = 0;

	for (const std::filesystem::directory_entry& Entry : std::filesystem::recursive_directory_iterator(Player))
	{
		if (!Entry.is_regular_file() || Entry.path().extension() != ".msg")
		{
			continue;
		}

		const std::string Name = FActionMessage::ArchivePath(FFiles::ToUtf8(Entry.path().filename()));
		const FPath Output = Package / "GBFR/data" / FFiles::FromUtf8(Name);
		const std::optional<FBytes> Previous =
			std::filesystem::exists(Output) ? std::optional<FBytes>(FFiles::ReadBytes(Output)) : std::nullopt;
		const FValue Result = Commands.ImportTable(Entry.path());
		Require(Result == FValue{{"editor", "actions"}}, "The action import returned an unexpected result.");
		Require(Previous ? *Previous == FFiles::ReadBytes(Output) : !std::filesystem::exists(Output),
			"Importing a message table wrote a copy in the mod directory.");
		TestImportedMessage(Game, State, Name, Entry.path());
		++Messages;
	}

	Require(
		!std::filesystem::exists(State.Path(EStateFile::LegacyImports)), "An import created a separate import file.");
	Require(State.Read(EStateFile::SigilEdits) == SigilEdits && State.Read(EStateFile::Skillboard) == MasteryEdits,
		"Importing a different table changed an editor file.");

	FCommands Reopened(Package, State);
	Require(Reopened.Execute("skillboardservice.LoadSkillboardEdits", FValue::array()) == MasteryEdits.at("edits"),
		"The mastery editor cannot see its imported values.");
	Require(Messages == 5, "The test mod did not supply its five action tables.");
	TestSigilEdits(Reopened, Stock);
	TestActionEdits(Reopened);
	TestCharacterImportFields(Reopened, Game, State);
	std::cout << BinaryTables.size() << " .tbl and " << Messages << " .msg files imported as persistent edits.\n";
}

static void TestImportedMessage(FGameData& Game, const FState& State, std::string_view Name, const FPath& Input)
{
	const FMessagePack Original(Game.ReadAsset(Name));

	if (Name.starts_with(FActionMessage::CharacterPrefix()))
	{
		const std::string_view Character = Name.substr(FActionMessage::CharacterPrefix().size(), 6);
		const FValue Edits = State.ReadEdits(EStateFile::ActionEdits);
		const FActionMessageEdits Built = FActionMessage::BuildCharacter(Character, Original, Edits, true);
		Require(!Built.Output.empty(), "The runtime could not rebuild the imported action table.");
		const FMessagePack Patched(Built.Output);
		const std::vector<FCharacterAction> Rows = FActionMessage::ReadActions(Patched);

		for (const FActionChanges::value_type& Edit : FActionMessage::CharacterChanges(Character, Edits))
		{
			const std::vector<FCharacterAction>::const_iterator Row =
				std::ranges::find(Rows, Edit.first.first, &FCharacterAction::Id);
			Require(Row != Rows.end(), "The rebuilt action table lost a record.");
			const std::optional<size_t> Node = Patched.FindKey(Row->Node, Edit.first.second);
			Require(Node && FActionMessage::ActionField(Patched, *Node) == Edit.second,
				"The rebuilt action table lost an imported value.");
		}

		return;
	}

	const std::string_view Table = Name.substr(FActionMessage::GlobalsPrefix().size());
	const FValue Edits = State.ReadEdits(EStateFile::GlobalParamEdits);
	const FActionMessageEdits Built =
		FActionMessage::BuildGlobal(Table, Original, Edits, FActionMessage::GlobalEdits(Table, Edits), true);
	Require(!Built.Output.empty() && FMessagePack(Built.Output).Matches(FMessagePack(FFiles::ReadBytes(Input))),
		"The runtime could not rebuild the imported global parameter table.");
}

static void TestMasteryConfig(FCommands& Commands)
{
	const FValue Rules = Commands.Execute("extras.LoadMasteryRules", FValue::array());
	Require(Rules.size() == 3 && Rules[0].at("skills") == 3 && Rules[1].at("skills") == 6 && Rules[2].at("skills") == 6,
		"The desktop does not expose the requested stage thresholds.");
	const FValue Catalog = Commands.Execute("skillboardservice.LoadSkillboardCharacters", FValue::array());
	const FValue& Tree = Catalog.front().at("types").front();
	const FValue Phase = Tree.at("rows").front().at("hash");
	const FValue Skill = Tree.at("skills").front().at("rows").front().at("hash");
	const std::string Captain = "2A26B1B2";
	Commands.Execute("extras.SaveExtraMasteries", FValue::array({{{Captain, {Phase, Skill, Skill}}}}));
	const FValue Saved = Commands.Execute("extras.LoadExtraMasteries", FValue::array());
	Require(Saved.at(Captain) == FValue::array({Skill}), "An explicit phase or duplicate skill could be saved.");
	std::cout << "Phase selections are derived from the usual skills and 3/6/6 rules.\n";
}

static void TestMotionOverride(FCommands& Commands)
{
	const FValue Motion = {"pl1000", "3400"};
	const FValue Original = Commands.Execute("gameservice.MotInfo", Motion);
	const double Root = Original.at("rootZ").get<double>();
	Require(std::isfinite(Root) && std::abs(Root) > 0.01, "The test motion has no usable root displacement.");
	const FValue Edited = Commands.Execute("gameservice.ScaleMotRootMotion", {"pl1000", "3400", 1.5});
	Require(std::abs(Edited.at("rootZ").get<double>() - Root * 1.5) < 0.1, "The root motion was not scaled on disk.");
	const double Ratio = Commands.Execute("gameservice.MotScale", Motion).get<double>();
	Require(std::abs(Ratio - 1.5) < 0.02, "The saved motion override could not be read.");
	const FValue Reset = Commands.Execute("gameservice.ScaleMotRootMotion", {"pl1000", "3400", 1.0});
	Require(Reset == Original && Commands.Execute("gameservice.MotScale", Motion) == 1.0,
		"Resetting the motion did not restore the stock values.");
	std::cout << "The motion override scales and restores the installed data.\n";
}

static void TestNativeActionCatalogs(FCommands& Commands)
{
	const FValue Characters = Commands.Execute("actionsservice.ListCharacters", FValue::array());
	Require(std::ranges::find(Characters, FValue("pl0000")) != Characters.end(),
		"Gran is missing from the action catalog.");
	Require(std::ranges::find(Characters, FValue("pl0100")) != Characters.end(),
		"Djeeta is missing from the action catalog.");
	Commands.Execute("actionsservice.SetCharacter", {"pl1000"});
	Commands.Execute("actionsservice.SetActionIDs", {"4,6\t954"});
	Require(Commands.Execute("actionsservice.ActionIDs", FValue::array()) == "4 6 954",
		"Action ID filtering was not saved.");
	Commands.Execute("actionsservice.SetActionIDs", {""});
	Require(Commands.Execute("actionsservice.ActionIDs", FValue::array()) == "",
		"An empty Action ID filter reverted to the default.");
	const FValue Workspace = Commands.Execute("actionsservice.LoadWorkspace", FValue::array());
	Require(Workspace.at("ids") == "" &&
			Workspace.at("path") == Commands.Execute("actionsservice.Path", FValue::array()) &&
			Workspace.at("characters") == Characters &&
			Workspace.at("rows") == Commands.Execute("actionsservice.LoadCharacterActions", FValue::array()),
		"The action workspace does not match the selected character and its filters.");
	std::cout << "The native action selection and ID settings loaded.\n";
	const FValue Names = Commands.Execute("actionsservice.ListFsm", FValue::array());
	Require(Names.is_array() && !Names.empty(), "The native FSM catalog is empty.");
	std::cout << "The native FSM list contains " << Names.size() << " references.\n";
	Require(!Commands.Execute("actionsservice.LoadFsm", FValue::array({Names.at(0)})).empty(),
		"The native FSM reader returned no fields.");
	std::cout << Names.size() << " FSM references resolve through the native catalog.\n";
	Require(
		!Commands.Execute("actionsservice.LoadBuffs", FValue::array()).empty(), "The native buff catalog is empty.");
	std::cout << "The native buff catalog loaded.\n";
	const FValue Status = Commands.Execute("actionsservice.LoadStatusCatalog", {"ja"});
	Require(!Status.at("categories").empty(), "The native status catalog is empty.");
}

static void TestGlobalParameterLocales(FCommands& Commands)
{
	const FValue Japanese = Commands.Execute("actionsservice.LoadParamLabels", {"ja"});
	const FValue Korean = Commands.Execute("actionsservice.LoadParamLabels", {"ko"});
	const FValue Tables = Commands.Execute("actionsservice.ListGlobalParams", FValue::array());
	Require(Japanese.at("tables").at("guardparam.msg") == "\u30ac\u30fc\u30c9\u30d1\u30e9\u30e1\u30fc\u30bf",
		"The Japanese parameter request returned a different language.");
	Require(Korean.at("tables").at("guardparam.msg") == "\uac00\ub4dc \ud30c\ub77c\ubbf8\ud130",
		"The Korean parameter request returned a different language.");

	for (const FValue& Table : Tables)
	{
		const std::string& Name = Table.get_ref<const std::string&>();
		Require(Japanese.at("tables").contains(Name) && Korean.at("tables").contains(Name),
			"A global parameter table is missing a Japanese or Korean label.");
		const FValue Fields = Commands.Execute("actionsservice.LoadGlobalParam", FValue::array({Table}));

		for (const FValue& Field : Fields)
		{
			const std::string& Path = Field.at("key").get_ref<const std::string&>();

			for (size_t Dot = Path.find('.'); Dot != std::string::npos;)
			{
				const size_t End = Path.find('.', Dot + 1);
				const std::string_view Segment = std::string_view(Path).substr(Dot + 1, End - Dot - 1);
				const std::string_view Key = Segment.substr(0, Segment.find_first_of("[#"));

				if (Key != "Element" && Key.find_first_not_of("0123456789") != std::string_view::npos)
				{
					Require(Japanese.at("segments").contains(Key) && Korean.at("segments").contains(Key),
						"A global parameter field is missing a Japanese or Korean label.");
				}

				Dot = End;
			}
		}
	}

	std::cout << "Japanese and Korean labels cover " << Tables.size() << " global parameter tables.\n";
}

static void TestSigilEdits(FCommands& Commands, const FValue& Stock)
{
	FValue List = Commands.Execute("editservice.LoadEdits", FValue::array());
	Require(!List.empty(), "The sigil editor cannot see its imported values.");
	FValue& Edit = List.front();
	FValue& Values = Edit.at("values");
	FValue::iterator Changed = Values.begin();
	while (Changed != Values.end() && Changed->is_null())
	{
		++Changed;
	}

	Require(Changed != Values.end(), "The imported row has no overridden cells.");

	const size_t Slot = static_cast<size_t>(std::distance(Values.begin(), Changed));
	const double Imported = Changed->get<double>();
	const FValue Replaced = Imported + 1.0;
	*Changed = Replaced;
	Commands.Execute("editservice.SaveEdits", FValue::array({List}));
	FValue Reloaded = Commands.Execute("editservice.LoadEdits", FValue::array());
	Require(
		Reloaded.front().at("values").at(Slot) == Replaced, "The import could not be edited from the normal editor.");

	Reloaded.front()["values"][Slot] = nullptr;
	Commands.Execute("editservice.SaveEdits", FValue::array({Reloaded}));
	Reloaded = Commands.Execute("editservice.LoadEdits", FValue::array());
	Require(Reloaded.front().at("values").at(Slot).is_null(), "The imported edit could not be cleared.");
	Require(Commands.Execute("editservice.SkillTable", FValue::array()) == Stock,
		"An import replaced the original sigil catalog.");
	std::cout << "The stock sigil catalog remains unchanged after import, edit, and clear.\n";
}
