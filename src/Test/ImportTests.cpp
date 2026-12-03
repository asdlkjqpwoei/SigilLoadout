#include "Commands.h"
#include "Tests.h"

#include <Windows.h>
#include <iostream>

static void TestActionEdits(FCommands& Commands);
static void TestCaptains(FCommands& Commands);
static void TestImport(FCommands& Commands, const FPath& Custom, const FState& State);
static void TestMasteryConfig(FCommands& Commands);
static void TestSigilEdits(FCommands& Commands, const FValue& Stock);

int RunImportTests(int Count, wchar_t** Arguments)
{
	if (Count != 4)
	{
		std::cerr << "Usage: SigilLoadoutTest imports <package mod directory> <test mod data directory> <scratch state directory>\n";
		return 2;
	}

	try
	{
		const FPath Scratch = std::filesystem::absolute(Arguments[3]);
		if (std::filesystem::exists(Scratch / "imported_tables.yaml"))
		{
			throw std::runtime_error("The import test needs an empty scratch state directory.");
		}

		if (!SetEnvironmentVariableW(L"GBFR_SIGIL_DATA_DIR", Scratch.c_str()))
		{
			throw std::runtime_error("Cannot select the scratch state directory.");
		}

		const FState State(Scratch, FPath());
		FCommands Commands(Arguments[1], State);
		TestCaptains(Commands);
		TestMasteryConfig(Commands);
		TestImport(Commands, Arguments[2], State);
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

static void TestCaptains(FCommands& Commands)
{
	const FValue Names = Commands.Execute("loadoutservice.CharaNames", {"zh"});
	const FValue Roster = Commands.Execute("limitbonusservice.Characters", FValue::array());
	const FValue Exclusives = FValue::parse(Commands.Execute("loadoutservice.LoadExclusives", FValue::array()).get<std::string>());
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

static void TestImport(FCommands& Commands, const FPath& Custom, const FState& State)
{
	const FValue Stock = Commands.Execute("editservice.SkillTable", FValue::array());
	const FPath Tables = Custom / "system" / "table";
	const std::array<const char*, 4> BinaryTables{
		"skill_status.tbl", "skillboard_effect_action_parts.tbl", "skillboard_group.tbl", "skillboard_unlock.tbl"
	};

	size_t Count = 0;
	for (const char* Name : BinaryTables)
	{
		const FValue Report = Commands.ImportTable(Tables / Name);
		++Count;
		Require(Report.at("tables").size() == Count, "Importing one table removed an earlier table.");
		Require(Report.at("tables").at(Name).get<size_t>() > 0, "The edited table reported no changes.");
	}

	const FPath Player = Custom / "system" / "player";
	size_t Messages = 0;
	for (const std::filesystem::directory_entry& Entry : std::filesystem::recursive_directory_iterator(Player))
	{
		if (!Entry.is_regular_file() || Entry.path().extension() != ".msg")
		{
			continue;
		}

		const FValue Report = Commands.ImportTable(Entry.path());
		++Messages;
		Require(Report.at("actions").size() == Messages, "Importing one action table removed an earlier action table.");
		Require(Report.at("tables").size() == Count, "An action import removed a binary table import.");
	}

	const FValue Report = Commands.Execute("extras.ImportSummary", FValue::array());
	Require(!Report.at("details").at("skillboard_group.tbl").empty(), "Imported group fields have no readable report.");
	Require(!Report.at("details").at("skillboard_unlock.tbl").empty(), "Imported unlock fields have no readable report.");
	Require(!State.Read(EStateFile::Imports).at("edits").empty(), "Imported binary edits were not saved.");
	Require(!Commands.Execute("skillboardservice.LoadSkillboardEdits", FValue::array()).empty(), "The mastery editor cannot see its imported values.");
	Require(Messages == 5, "The test mod did not supply its five action tables.");
	TestSigilEdits(Commands, Stock);
	TestActionEdits(Commands);
	std::cout << Count << " .tbl and " << Messages << " .msg files imported individually as edits.\n";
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
	Require(Reloaded.front().at("values").at(Slot) == Replaced, "The import could not be edited from the normal editor.");

	Reloaded.front()["values"][Slot] = nullptr;
	Commands.Execute("editservice.SaveEdits", FValue::array({Reloaded}));
	Reloaded = Commands.Execute("editservice.LoadEdits", FValue::array());
	Require(Reloaded.front().at("values").at(Slot).is_null(), "The imported edit could not be cleared.");
	Require(Commands.Execute("editservice.SkillTable", FValue::array()) == Stock, "An import replaced the original sigil catalog.");
	std::cout << "The stock sigil catalog remains unchanged after import, edit, and clear.\n";
}
