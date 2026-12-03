#include "Archive.h"
#include "Mastery.h"
#include "MasteryActivity.h"
#include "Tables.h"
#include "Tests.h"

#include <Windows.h>
#include <bit>
#include <cstring>
#include <iostream>

static void TestDocument(const FPath& Directory);
static void TestFieldMerge();
static void TestImportedValues();
static void TestInstalledMasteries(const FPath& Game, const FPath& Assets);
static void TestInstalledTables(const FPath& Game, const FPath& Custom);
static void TestMasteryActivity(const FPath& Directory);
static void TestMasteryStages();
static void TestNativeMasteryRequirements(const FArchive& Archive, const FValue& Rules);

int RunCoreTests(int Count, wchar_t** Arguments)
{
	const FPath Scratch = std::filesystem::temp_directory_path() /
		(L"GBFRSigilLoadoutWinUITest-" + std::to_wstring(GetCurrentProcessId()));
	try
	{
		TestDocument(Scratch);
		TestFieldMerge();
		TestImportedValues();
		TestMasteryActivity(Scratch);
		TestMasteryStages();
		if (Count >= 3)
		{
			TestInstalledTables(Arguments[1], Arguments[2]);
		}

		if (Count == 4)
		{
			TestInstalledMasteries(Arguments[1], Arguments[3]);
		}

		std::filesystem::remove_all(Scratch);
		std::cout << "YAML state and table merge checks passed.\n";
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::error_code Ignored;
		std::filesystem::remove_all(Scratch, Ignored);
		std::cerr << Error.what() << '\n';
		return 1;
	}
}

static void TestDocument(const FPath& Directory)
{
	const FState State(Directory / "new", Directory / "old");
	const FValue Workspace = {
		{"lang", "zh"},
		{"slots", FValue::array()},
		{"sample", {"00888888", "true", "00000001", "\xe4\xb8\xad", false, nullptr, 5.25}}
	};
	FFiles::WriteDocument(Directory / "old" / "loadout.json", Workspace);
	Require(State.Read(EStateFile::Loadout) == Workspace, "Legacy settings did not load.");
	State.Write(EStateFile::Loadout, Workspace);
	Require(State.Read(EStateFile::Loadout) == Workspace, "YAML round trip did not preserve types.");
	const FBytes Data = FFiles::ReadBytes(State.Path(EStateFile::Loadout));
	for (size_t Index = 0; Index < Data.size(); ++Index)
	{
		Require(Data[Index] < 128, "YAML text is not ASCII.");
		Require(Data[Index] != '\n' || (Index && Data[Index - 1] == '\r'), "YAML text has an LF line ending.");
	}
}

static void TestFieldMerge()
{
	FBytes Bytes(8 + 52, 0);
	Bytes[0] = 1;
	FTable Base(ETable::SigilStatus, Bytes);
	Base.WriteWord(0, 40, 0xABCDEF12);
	Base.WriteWord(0, 48, 2);
	FTable Custom = Base;
	Custom.WriteWord(0, 0, std::bit_cast<uint32_t>(8.5f));
	Custom.WriteWord(0, 4, std::bit_cast<uint32_t>(4.0f));
	const FValue Delta = Base.Diff(Custom);

	FTable Output = Base;
	Output.ApplyImport(Delta);
	FTableEdit Edit;
	Edit.Key = 0xABCDEF12;
	Edit.Level = 2;
	Edit.Mask = 1;
	Edit.Values[0] = 9.5f;
	Output.ApplyEdits(std::span(&Edit, 1));
	Require(Output.ReadValue(0, 0) == 9.5f, "The explicit cell edit did not win.");
	Require(Output.ReadValue(0, 1) == 4.0f, "The imported sibling cell was lost.");
	Require(Output.RowKey(0) == Base.RowKey(0), "The edit changed the row identity.");

	FValue Broken = Delta;
	Broken["changes"][0]["key"] = 0;
	const FBytes Before = Output.GetBytes();
	try
	{
		Output.ApplyImport(Broken);
	}
	catch (const std::exception&)
	{
		Require(Output.GetBytes() == Before, "Invalid patch partially modified the destination.");
		return;
	}

	throw std::runtime_error("An invalid row identity was accepted.");
}

static void TestImportedValues()
{
	FBytes Bytes(8 + 52, 0);
	Bytes[0] = 1;
	FTable Stock(ETable::SigilStatus, Bytes);
	Stock.WriteWord(0, 40, 0xABCDEF12);
	Stock.WriteWord(0, 48, 2);
	FTable Modified = Stock;
	Modified.WriteWord(0, 0, std::bit_cast<uint32_t>(5.25f));
	Modified.WriteWord(0, 4, std::bit_cast<uint32_t>(7.5f));

	const FValue Delta = Stock.Diff(Modified);
	const FValue Incoming = FTableEdit::ExtractImported(Stock.GetSchema(), Delta);
	Require(Incoming.size() == 1 && Incoming.front().at("level") == 2, "Imported file did not produce an editor row.");
	const EStateFile Editor = EStateFile::SigilEdits;
	FValue Edits = FTableEdit::MergeImport(FValue::array(), FValue::array(), Incoming, Editor);
	Require(Edits == Incoming, "Imported changes were not stored as manual edits.");

	FTable Output = Modified;
	Output.ApplyImport(Delta, true);
	Output.ApplyEdits(FTableEdit::Parse(Edits, Editor));
	Require(Output.GetBytes() == Modified.GetBytes(), "The editor model lost imported differences.");

	Edits[0]["values"][0] = 6.0f;
	Edits[0]["values"][1] = nullptr;
	Output = Modified;
	Output.ApplyImport(Delta, true);
	Output.ApplyEdits(FTableEdit::Parse(Edits, Editor));
	Require(Output.ReadValue(0, 0) == 6.0f, "The normal editor could not replace an imported value.");
	Require(Output.ReadValue(0, 1) == Stock.ReadValue(0, 1), "Clearing an imported override did not recover the stock value.");

	FTable Reimport = Stock;
	Reimport.WriteWord(0, 8, std::bit_cast<uint32_t>(4.0f));
	const FValue Next = FTableEdit::ExtractImported(Stock.GetSchema(), Stock.Diff(Reimport));
	Edits = FTableEdit::MergeImport(Edits, Incoming, Next, Editor);
	Require(Edits[0]["values"][0] == 6.0f && Edits[0]["values"][1].is_null() && Edits[0]["values"][2] == 4.0f,
		"Reimport lost an unrelated manual change.");
}

static void TestInstalledMasteries(const FPath& Game, const FPath& Assets)
{
	const FArchive Archive(Game);
	const FValue Rules = FFiles::ReadDocument(Assets / "mastery_rules.yaml");
	const FMasteryCatalog Layout(Archive.Read("system/table/skillboard_layout.tbl"), Rules);
	TestNativeMasteryRequirements(Archive, Rules);
	const FValue Roster = FFiles::ReadDocument(Assets / "chara.yaml");
	const FValue Masteries = FFiles::ReadDocument(Assets / "skillboard.yaml");
	FValue Selection = FValue::object();
	size_t Checked = 0;
	size_t Phases = 0;
	for (const FValue& Character : Masteries)
	{
		const std::string Owner = Roster.at(Character.at("id").get<std::string>()).at("hash").get<std::string>();
		const uint32_t GameId = FState::ParseHash(Owner);
		FValue Rows = FValue::array();
		for (const FValue& Type : Character.at("types"))
		{
			uint32_t Tree = 0;
			size_t Stage = 0;
			for (const FValue& Phase : Type.at("rows"))
			{
				const std::string Key = Phase.at("hash").get<std::string>();
				const std::optional<FMasterySlot> Slot = Layout.Find(GameId, FState::ParseHash(Key));
				Require(Slot && Slot->Phase && Slot->Index % 100 == Stage, "A phase maps to the wrong native slot.");
				const uint32_t ExpectedGroup = FState::ParseHash(Rules.at(Stage).at("group").get_ref<const std::string&>());
				Require(Slot->Group == ExpectedGroup && (!Stage || Slot->Tree == Tree), "Phase progression crosses a tree or rank.");
				Tree = Slot->Tree;
				++Stage;
				Rows.push_back(Key);
				++Checked;
				++Phases;
			}

			for (const FValue& Tier : Type.at("skills"))
			{
				const std::string& TierKey = Tier.at("key").get_ref<const std::string&>();
				const uint32_t Group = FState::ParseHash(std::string_view(TierKey).substr(TierKey.size() - 8));
				for (const FValue& Skill : Tier.at("rows"))
				{
					const std::string Key = Skill.at("hash").get<std::string>();
					const std::optional<FMasterySlot> Slot = Layout.Find(GameId, FState::ParseHash(Key));
					Require(Slot && !Slot->Phase && Slot->Tree == Tree && Slot->Group == Group,
						"A skill maps to the wrong tree or rank.");
					Rows.push_back(Key);
					++Checked;
				}
			}
		}

		Selection[Owner] = std::move(Rows);
	}

	const FMasterySelections Resolved = Layout.Select(Selection);
	const uint32_t Gran = FState::ParseHash(Roster.at("PL0000").at("hash").get<std::string>());
	const uint32_t Djeeta = FState::ParseHash(Roster.at("PL0100").at("hash").get<std::string>());
	Require(Gran != Djeeta && Resolved.contains(Gran) && Resolved.contains(Djeeta), "Captain variants were merged.");
	Require(Resolved.at(Gran).Skills.size() > 50, "An external skill selection lost slots above 50.");
	Require(Resolved.at(Gran).Trees.size() == 3, "The captain's trees did not remain independent.");
	const std::string GranKey = FState::PrintHash(Gran);
	const FValue& GranFirstPhase = Masteries.front().at("types").front().at("rows").front().at("hash");
	Require(Layout.Select({{GranKey, FValue::array({GranFirstPhase})}}).empty(), "A direct phase selection bypassed the requirements.");
	FBytes Binary = FFiles::ReadBytes(Game / "granblue_fantasy_relink.exe", 256u << 20);
	const std::optional<FMasteryBinding> Binding = FMasteryBinding::Resolve(Binary);
	Require(Binding.has_value(), "The native mastery routines could not be located in the installed game.");
	const std::optional<size_t> NativeActivity = FMasteryActivityBinding::ResolveReference(Binary);
	Require(NativeActivity.has_value(), "The native mastery activity record could not be located.");
	const std::optional<FMasteryOverviewBinding> Overview = FMasteryOverviewBinding::Resolve(Binary);
	Require(Overview.has_value(), "The read-only mastery overview could not be located in the installed game.");
	Binary[Overview->PhaseCopyReady] ^= 1u;
	Require(!FMasteryOverviewBinding::Resolve(Binary), "A changed overview status copy was accepted.");
	Binary[Overview->PhaseCopyReady] ^= 1u;
	Binary[Overview->AppendSkill] ^= 1u;
	Require(!FMasteryOverviewBinding::Resolve(Binary), "A changed overview row allocator was accepted.");
	Binary[Binding->ActorReady] ^= 1u;
	Require(!FMasteryBinding::Resolve(Binary), "A changed actor status refresh was accepted.");
	Binary[Binding->ActorReady] ^= 1u;
	Binary[Binding->ActivateSlot] ^= 1u;
	Require(!FMasteryBinding::Resolve(Binary), "Changed native mastery code was accepted.");
	Binary[*NativeActivity] ^= 1u;
	Require(!FMasteryActivityBinding::ResolveReference(Binary), "A changed activity reference was accepted.");
	std::cout << Checked << " mastery rows including " << Phases << " phase effects resolve to native activation slots.\n";
}

static void TestInstalledTables(const FPath& Game, const FPath& Custom)
{
	const FArchive Archive(Game);
	size_t Count = 0;
	for (const FTableSchema& Schema : FTableSchema::Supported())
	{
		const FPath Source = Custom / Schema.Name;
		if (!std::filesystem::is_regular_file(Source))
		{
			continue;
		}

		const FTable Modified(Schema.Type, FFiles::ReadBytes(Source));
		FTable Base(Schema.Type, Archive.Read(Schema.ArchivePath()));
		const FValue Delta = Base.Diff(Modified);
		Base.ApplyImport(Delta, true);
		if (Schema.Editor)
		{
			Base.ApplyEdits(FTableEdit::Parse(FTableEdit::ExtractImported(Schema, Delta), *Schema.Editor));
		}

		Require(Base.GetBytes() == Modified.GetBytes(), "The normal edit path did not reproduce the imported table.");
		std::cout << Schema.Name << ": " << Delta.at("changes").size() << " modified rows\n";
		++Count;
	}

	Require(Count == 4, "Expected all four local Custom Sigil Modify tables.");
}

static void TestMasteryActivity(const FPath& Directory)
{
	const FValue Native = {{"2A26B1B2", FValue::array({"FF561659"})}};
	Require(FMasteryActivity::Read(Directory).empty(), "An absent game snapshot was mistaken for a live session.");
	FMasteryActivity::Publish(Directory, Native);
	Require(FMasteryActivity::Read(Directory) == Native, "The live native mastery snapshot was lost.");

	const FPath SnapshotPath = Directory / "native_masteries.yaml";
	FValue Snapshot = FFiles::ReadDocument(SnapshotPath);
	Snapshot["started"] = 0;
	FFiles::WriteDocument(SnapshotPath, Snapshot);
	Require(FMasteryActivity::Read(Directory).empty(), "A recycled process ID kept stale mastery locks.");
}

static void TestMasteryStages()
{
	const std::array<uint32_t, 3> Requirements{3, 6, 6};
	FMasteryTree Tree;
	std::vector<FMasteryEffectState> States;
	uint32_t Key = 1;
	for (size_t Stage = 0; Stage < Requirements.size(); ++Stage)
	{
		FMasteryPhase& Phase = Tree.Phases[Stage];
		Phase.Slot = static_cast<uint32_t>(Stage * 100);
		Phase.Effect = {static_cast<uint32_t>(Stage + 90), 1};
		Phase.Required = Requirements[Stage];
		for (uint32_t Index = 0; Index < Phase.Required; ++Index)
		{
			Phase.Skills.push_back({Key, 1});
			States.push_back({Key, 1});
			++Key;
		}
	}

	States[2].Flags = 0;
	States[8].Flags = 0;
	States[14].Flags = 0;
	States.push_back({90, 0});
	States.push_back({91, 0});
	States.push_back({16, 1});
	Require(!Tree.CanActivatePhase(0, States), "Two native skills unlocked the first phase.");
	Require(Tree.Phases[0].Skills.front().IsActive(States), "An already active native skill was eligible for reactivation.");
	States[0].Flags |= 1;
	Require(!Tree.CanActivatePhase(0, States), "A repeated native and extra choice counted twice.");
	States[2].Flags |= 1;
	Require(Tree.CanActivatePhase(0, States), "Two native skills and one extra did not unlock the first phase.");

	States[15].Flags |= 1;
	Require(!Tree.CanActivatePhase(1, States), "A skill from another tier or tree unlocked the second phase.");
	States[8].Flags |= 1;
	Require(Tree.CanActivatePhase(1, States), "Five native skills and one extra did not unlock the second phase.");
	States[15].Flags = 0;
	Require(!Tree.CanActivatePhase(1, States), "An eligible first-phase skill count bypassed actual first-phase activation.");
	States[15].Flags |= 1;

	States[14].Flags |= 1;
	Require(!Tree.CanActivatePhase(2, States), "Third-phase skills bypassed actual second-phase activation.");
	States[16].Flags |= 1;
	Require(Tree.CanActivatePhase(2, States), "Five native skills and one extra did not unlock the third phase.");
	States[14].Flags = 2;
	Require(!Tree.CanActivatePhase(2, States), "A different activation bit counted as the sixth skill.");
}

static void TestNativeMasteryRequirements(const FArchive& Archive, const FValue& Rules)
{
	const FBytes Categories = Archive.Read("system/table/skillboard_category.tbl");
	const std::array<FMasteryRequirement, 3> Requirements = FMasteryCatalog::ReadRequirements(Rules);
	constexpr size_t RowSize = 20;
	Require(Categories.size() > sizeof(uint64_t) && (Categories.size() - sizeof(uint64_t)) % RowSize == 0,
		"The game's mastery category table has an unsupported layout.");
	for (size_t Row = sizeof(uint64_t); Row < Categories.size(); Row += RowSize)
	{
		for (size_t Stage = 0; Stage < Requirements.size(); ++Stage)
		{
			uint32_t Count = 0;
			std::memcpy(&Count, Categories.data() + Row + Stage * sizeof(uint32_t), sizeof(Count));
			Require(Count == Requirements[Stage].Skills, "The desktop rule differs from the game's threshold.");
		}
	}
}
