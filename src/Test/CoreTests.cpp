#include "Archive.h"
#include "Commands.h"
#include "Mastery.h"
#include "MasteryActivity.h"
#include "MessagePack.h"
#include "Motion.h"
#include "Tables.h"
#include "Tests.h"

#include <Windows.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <iostream>
#include <lz4.h>
#include <xxhash.h>

template <typename T> static void StoreArchiveScalar(FBytes& Bytes, size_t Offset, T Value);

static void TestArchiveRanges(const FPath& Directory);
static void TestDocument(const FPath& Directory);
static void TestEditorMigration(const FPath& Directory);
static void TestFieldMerge();
static void TestImportedValues();
static void TestInstalledMasteries(const FPath& Game, const FPath& Assets);
static void TestInstalledTables(const FPath& Game, const FPath& Custom);
static void TestLiveValueChanges();
static void TestMasteryActivity(const FPath& Directory);
static void TestMasteryStages();
static void TestMessagePackEdits();
static void TestMotionScaling();
static void TestNativeMasteryDescription(
	const FArchive& Archive, const FPath& Assets, const std::string& Tree, size_t Index);
static void TestNativeMasteryRequirements(const FArchive& Archive, const FValue& Rules);
static void TestRestrictedTableImport();
static void TestStartup(const FPath& Directory);
static void WriteJsonFixture(const FPath& Path, const FValue& Value);

int RunCoreTests(int Count, wchar_t** Arguments)
{
	const FPath Scratch = std::filesystem::temp_directory_path() /
		(L"GBFRSigilLoadoutWinUITest-" + std::to_wstring(GetCurrentProcessId()));
	try
	{
		TestArchiveRanges(Scratch / "archive");
		TestDocument(Scratch);
		TestEditorMigration(Scratch / "migration");
		TestFieldMerge();
		TestImportedValues();
		TestLiveValueChanges();
		TestMasteryActivity(Scratch);
		TestMasteryStages();
		TestMessagePackEdits();
		TestMotionScaling();
		TestRestrictedTableImport();
		TestStartup(Scratch / "startup");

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

template <typename T> static void StoreArchiveScalar(FBytes& Bytes, size_t Offset, T Value)
{
	std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
}

static void TestArchiveRanges(const FPath& Directory)
{
	constexpr std::string_view Entry = "system/table/range.tbl";
	constexpr uint32_t DiskOffset = 8;
	constexpr uint32_t EntryOffset = 73;
	constexpr int ChunkSize = 4096;
	const FBytes Expected{10, 23, 91, 137, 255};
	FBytes Chunk(ChunkSize, 42);
	std::copy(Expected.begin(), Expected.end(), Chunk.begin() + EntryOffset);

	for (const bool Compressed : {false, true})
	{
		const FPath Location = Directory / (Compressed ? "compressed" : "stored");
		FBytes Payload = Chunk;

		if (Compressed)
		{
			Payload.resize(static_cast<size_t>(LZ4_compressBound(ChunkSize)));
			const int Size = LZ4_compress_default(reinterpret_cast<const char*>(Chunk.data()),
				reinterpret_cast<char*>(Payload.data()),
				ChunkSize,
				static_cast<int>(Payload.size()));
			Require(Size > 0 && Size < ChunkSize, "The test archive was not compressed.");
			Payload.resize(static_cast<size_t>(Size));
		}

		// One hash, one file record and one chunk record in the game's index layout.
		FBytes Index(120, 0);
		StoreArchiveScalar<uint32_t>(Index, 0, 32);
		StoreArchiveScalar<uint16_t>(Index, 4, 16);
		StoreArchiveScalar<uint16_t>(Index, 14, 4);
		StoreArchiveScalar<uint16_t>(Index, 16, 8);
		StoreArchiveScalar<uint16_t>(Index, 18, 12);
		StoreArchiveScalar<int32_t>(Index, 32, 28);
		StoreArchiveScalar<uint32_t>(Index, 36, 24);
		StoreArchiveScalar<uint32_t>(Index, 40, 32);
		StoreArchiveScalar<uint32_t>(Index, 44, 44);
		StoreArchiveScalar<uint32_t>(Index, 60, 1);
		StoreArchiveScalar<uint64_t>(Index, 64, XXH64(Entry.data(), Entry.size(), 0));
		StoreArchiveScalar<uint32_t>(Index, 72, 1);
		StoreArchiveScalar<uint32_t>(Index, 80, static_cast<uint32_t>(Expected.size()));
		StoreArchiveScalar<uint32_t>(Index, 84, EntryOffset);
		StoreArchiveScalar<uint32_t>(Index, 88, 1);
		StoreArchiveScalar<uint64_t>(Index, 96, DiskOffset);
		StoreArchiveScalar<uint32_t>(Index, 104, static_cast<uint32_t>(Payload.size()));
		StoreArchiveScalar<uint32_t>(Index, 108, ChunkSize);
		FFiles::WriteBytes(Location / "data.i", Index);

		FBytes Volume(DiskOffset, 0);
		Volume.insert(Volume.end(), Payload.begin(), Payload.end());
		FFiles::WriteBytes(Location / "data.0", Volume);
		const FArchive Archive(Location);
		Require(
			Archive.Contains("SYSTEM\\TABLE\\RANGE.TBL"), "The archive existence check did not normalize the name.");
		Require(!Archive.Contains("system/table/missing.tbl"), "The archive index reported a missing entry.");
		Require(Archive.Read(Entry) == Expected, "The archive returned bytes outside the requested entry.");

		if (Compressed)
		{
			const FPath Path = Location / "data.0";
			const std::filesystem::file_time_type Timestamp = std::filesystem::last_write_time(Path);
			FBytes Changed = Expected;
			Changed.front() = 11;
			Chunk[EntryOffset] = Changed.front();
			FBytes Replacement(static_cast<size_t>(LZ4_compressBound(ChunkSize)));
			const int Size = LZ4_compress_default(reinterpret_cast<const char*>(Chunk.data()),
				reinterpret_cast<char*>(Replacement.data()),
				ChunkSize,
				static_cast<int>(Replacement.size()));
			Require(Size == static_cast<int>(Payload.size()), "The replacement volume has a different size.");
			std::copy_n(Replacement.begin(), Size, Volume.begin() + DiskOffset);
			FFiles::WriteBytes(Path, Volume);
			std::filesystem::last_write_time(Path, Timestamp);
			Require(Archive.Read(Entry) == Changed, "The cache returned bytes from a replaced archive volume.");
		}

		Volume.pop_back();
		FFiles::WriteBytes(Location / "data.0", Volume);
		Require(Archive.Contains(Entry), "An index lookup attempted to read the truncated volume.");
		bool Rejected = false;
		try
		{
			Archive.Read(Entry);
		}
		catch (const std::runtime_error&)
		{
			Rejected = true;
		}
		Require(Rejected, "The archive read accepted a truncated chunk.");
	}
}

static void TestDocument(const FPath& Directory)
{
	const FState State(Directory);
	const FValue Workspace = {{"lang", "zh"},
		{"slots", FValue::array()},
		{"sample", {"00888888", "true", "00000001", "\xe4\xb8\xad", "\xf0\x9f\x98\x80", false, nullptr, 5.25, 2.0}}};
	WriteJsonFixture(Directory / "loadout.json", Workspace);
	const FValue Local = State.Read(EStateFile::Loadout);
	Require(Local == Workspace, "The local JSON file could not be read.");
	State.Write(EStateFile::Loadout, Local);
	const FValue Reloaded = State.Read(EStateFile::Loadout);
	Require(Reloaded == Workspace && Reloaded.at("sample").back().is_number_float(),
		"Saving local JSON as YAML did not preserve the values and their types.");
	const FBytes Data = FFiles::ReadBytes(State.Path(EStateFile::Loadout));
	const std::string_view Text(reinterpret_cast<const char*>(Data.data()), Data.size());
	Require(Text.front() != '{' && Text.find("\r\n  - ") != std::string_view::npos,
		"The saved document does not use block maps and sequences.");

	for (size_t Index = 0; Index < Data.size(); ++Index)
	{
		Require(Data[Index] < 128, "YAML text is not ASCII.");
		Require(Data[Index] != '\n' || (Index && Data[Index - 1] == '\r'), "YAML text has an LF line ending.");
	}
}

static void TestEditorMigration(const FPath& Directory)
{
	const FPath Mod = Directory / "mod";
	const FState State(Mod);
	const FPath Assets = Mod / "assets";
	FFiles::WriteDocument(Assets / "limit_bonus.yaml", {{"characters", FValue::array()}});
	FFiles::WriteDocument(Assets / "limit_bonus.lang.yaml", FValue::object());
	FFiles::WriteDocument(Assets / "skillboard.yaml", FValue::array());

	const EStateFile Editor = EStateFile::SigilEdits;
	const FTableSchema& Schema = FTableSchema::ForEditor(Editor);
	const uint64_t Key = 0x00000002ABCDEF12;
	const FValue Edits = FValue::array({{{"key", "ABCDEF12"}, {"level", 2}, {"values", {5.5, nullptr}}}});
	const FValue Delta = {{"rowCount", 1},
		{"changes",
			FValue::array({
				{{"row", 0},
					{"key", Key},
					{"words",
						{{0, 0, std::bit_cast<uint32_t>(5.0f)}, {4, 0, std::bit_cast<uint32_t>(7.0f)}, {44, 0, 1}}}},
			})}};
	const FValue Workspace = {
		{"version", 3},
		{"edits", {{"sigiledits", Edits}}},
		{"tables", {{Schema.Name, Delta}, {"skillboard_unlock.tbl", {{"changes", FValue::array()}}}}},
	};
	const FPath Source = State.Path(EStateFile::LegacyImports);
	WriteJsonFixture(Source, Workspace);

	FValue RuntimeDocument = State.Read(Editor);
	Require(FTableEdit::MigrateLegacy(Schema, RuntimeDocument, Workspace, {}) && RuntimeDocument.at("edits") == Edits,
		"The game cannot read legacy edits before the editor migrates them.");
	const FValue ExpectedImport = RuntimeDocument.at("last_import");
	Require(ExpectedImport.front().at("values")[0] == 5.0 && ExpectedImport.front().at("values")[1] == 7.0,
		"Legacy table cells were not converted to editable values.");

	FValue OlderEdits = Edits;
	OlderEdits[0]["values"][0] = 3.0;
	State.Write(Editor, {{"edits", OlderEdits}});
	const FPath Blocked = State.Path(EStateFile::Skillboard);
	FFiles::WriteBytes(Blocked, FBytes{'['});
	FCommands Commands(Mod, State);
	bool Interrupted = false;
	try
	{
		Commands.Execute("editservice.LoadEdits", FValue::array());
	}
	catch (const std::exception&)
	{
		Interrupted = true;
	}

	Require(Interrupted && State.Read(EStateFile::LegacyImports) == Workspace,
		"An interrupted migration removed the source import file.");
	FValue Migrated = State.Read(Editor);
	Require(Migrated.at("edits") == Edits && Migrated.at("last_import") == ExpectedImport,
		"Migration lost manual values, restored a cleared value, or kept an unsupported field.");
	Migrated["edits"][0]["values"][0] = 6.5;
	State.Write(Editor, Migrated);
	State.Write(EStateFile::Skillboard, FState::Default(EStateFile::Skillboard));
	Require(Commands.Execute("editservice.LoadEdits", FValue::array()) == Migrated.at("edits") &&
			!std::filesystem::exists(Source),
		"Retrying migration overwrote the migrated document or left the source behind.");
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
	FValue Edits = FTableEdit::ExtractImported(Base.GetSchema(), Base.Diff(Custom));
	Edits.front()["values"][0] = 9.5;
	FTable Output = Base;
	Output.ApplyEdits(FTableEdit::Parse(Edits, EStateFile::SigilEdits));
	Require(Output.ReadValue(0, 0) == 9.5f, "The explicit cell edit did not win.");
	Require(Output.ReadValue(0, 1) == 4.0f, "The imported sibling cell was lost.");
	Require(Output.RowKey(0) == Base.RowKey(0), "The edit changed the row identity.");

	FTable Broken = Custom;
	Broken.WriteWord(0, 40, 0);
	try
	{
		Base.Diff(Broken);
	}
	catch (const std::exception&)
	{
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

	FTable Output = Stock;
	Output.ApplyEdits(FTableEdit::Parse(Edits, Editor));
	Require(Output.GetBytes() == Modified.GetBytes(), "The editor model lost imported differences.");

	Edits[0]["values"][0] = 6.0f;
	Edits[0]["values"][1] = nullptr;
	Output = Stock;
	Output.WriteWord(0, 4, std::bit_cast<uint32_t>(3.5f));
	Output.ApplyEdits(FTableEdit::Parse(Edits, Editor));
	Require(Output.ReadValue(0, 0) == 6.0f, "The normal editor could not replace an imported value.");
	Require(Output.ReadValue(0, 1) == 3.5f, "Clearing an imported override did not recover the effective table value.");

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
				const uint32_t ExpectedGroup =
					FState::ParseHash(Rules.at(Stage).at("group").get_ref<const std::string&>());
				Require(Slot->Group == ExpectedGroup && (!Stage || Slot->Tree == Tree),
					"Phase progression crosses a tree or rank.");
				Tree = Slot->Tree;
				++Stage;
				Rows.push_back(Key);
				++Checked;
				++Phases;
			}

			size_t Description = Type.at("rows").size();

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

					if (Key == "5458F3EA")
					{
						TestNativeMasteryDescription(
							Archive, Assets, Type.at("hash").get_ref<const std::string&>(), Description);
					}

					Rows.push_back(Key);
					++Checked;
					++Description;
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
	Require(Layout.Select({{GranKey, FValue::array({GranFirstPhase})}}).empty(),
		"A direct phase selection bypassed the requirements.");
	FBytes Binary = FFiles::ReadBytes(Game / "granblue_fantasy_relink.exe", 256u << 20);
	const std::optional<FMasteryBinding> Binding = FMasteryBinding::Resolve(Binary);
	Require(Binding.has_value(), "The native mastery routines could not be located in the installed game.");
	const std::optional<FMasteryActivityBinding> NativeActivity = FMasteryActivityBinding::Resolve(Binary);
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
	Binary[NativeActivity->Reference] ^= 1u;
	Require(!FMasteryActivityBinding::Resolve(Binary), "A changed activity reference was accepted.");
	std::cout << Checked << " mastery rows including " << Phases
			  << " phase effects resolve to native activation slots.\n";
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
		const FTable Stock(Schema.Type, Archive.Read(Schema.ArchivePath()));
		FTableEditKeys Keys;

		for (size_t Row = 0; Row < Stock.GetRows(); ++Row)
		{
			Keys.insert(static_cast<uint32_t>(Stock.RowKey(Row)));
		}

		const FValue Delta = FTableEdit::FilterImport(Schema, Stock.Diff(Modified), Keys);
		FTable Effective = Stock;
		Effective.ApplyEdits(FTableEdit::Parse(FTableEdit::ExtractImported(Schema, Delta), Schema.Editor));

		for (size_t Row = 0; Row < Stock.GetRows(); ++Row)
		{
			for (size_t Offset = 0; Offset < Schema.RowSize; Offset += sizeof(uint32_t))
			{
				const uint32_t Expected =
					Schema.IsValueField(Offset) ? Modified.ReadWord(Row, Offset) : Stock.ReadWord(Row, Offset);
				Require(Effective.ReadWord(Row, Offset) == Expected, "The editor path changed the wrong table field.");
			}
		}

		std::cout << Schema.Name << ": " << Delta.at("changes").size() << " modified rows\n";
		++Count;
	}

	Require(Count == 2, "Expected both editable local Custom Sigil Modify tables.");
}

static void TestLiveValueChanges()
{
	FBytes Bytes(8 + 136 * 2, 0);
	Bytes[0] = 2;
	FTable Stock(ETable::SkillboardActions, std::move(Bytes));
	Stock.WriteWord(0, 72, 0xABCDEF12);
	Stock.WriteWord(1, 72, 0xABCDEF13);
	FTable First = Stock;
	First.WriteWord(0, 32, std::bit_cast<uint32_t>(5.0f));
	First.WriteWord(1, 36, std::bit_cast<uint32_t>(7.0f));

	FTable Next = First;
	Next.WriteWord(1, 36, Stock.ReadWord(1, 36));
	const std::vector<FTableEdit> Changes = Next.ChangedValuesFrom(First);
	Require(Changes.size() == 1 && Changes.front().Key == 0xABCDEF13 && Changes.front().Mask == 2 &&
			Changes.front().Values[1] == 0.0f,
		"A live edit rewrote a settled value or lost a restored value.");

	const std::vector<FTableEdit> Pending = First.ChangedValuesFrom(Stock);
	const std::vector<FTableEdit> Merged = Next.ChangedValuesFrom(First, Pending);
	FTable Live = Stock;
	Live.ApplyEdits(Merged);
	Require(Live.GetBytes() == Next.GetBytes(), "A new save discarded a write waiting for the live table.");
}

static void TestNativeMasteryDescription(
	const FArchive& Archive, const FPath& Assets, const std::string& Tree, size_t Index)
{
	static constexpr std::array<std::pair<const char*, const char*>, 4> Languages{{
		{"zh", "cs"},
		{"en", "en"},
		{"ja", "jp"},
		{"ko", "ko"},
	}};
	const FValue Descriptions = FFiles::ReadDocument(Assets / "skillboard.lang.yaml");

	for (const std::pair<const char*, const char*>& Language : Languages)
	{
		const FMessagePack Native(
			Archive.Read(std::string("system/table/text/") + Language.second + "/text_skillboard.msg"));
		const size_t Rows = Native.FindKey(0, "rows_").value();
		std::string Text;

		for (size_t Row = Rows + 1; Row < Native.GetNode(Rows).Next; Row = Native.GetNode(Row).Next)
		{
			const size_t Column = Native.FindKey(Row, "column_").value();
			const size_t Key = Native.FindKey(Column, "id_hash_").value();

			if (Native.Text(Key) == "TXT_SB_EXPL_PL1200_CM023")
			{
				Text = Native.Text(Native.FindKey(Column, "text_").value());
				break;
			}
		}

		Require(!Text.empty() && Descriptions.at(Language.first).at(Tree).at("rows").at(Index) == Text,
			"Charlotta's rank 2 Holy Ladder description differs from the native catalog.");
	}
}

static void TestRestrictedTableImport()
{
	FBytes Bytes(8 + 84 * 2, 0);
	Bytes[0] = 2;
	FTable Stock(ETable::LimitBonus, Bytes);
	Stock.WriteWord(0, 52, 0xABCDEF12);
	Stock.WriteWord(1, 52, 0xABCDEF13);

	FTable Imported = Stock;
	Imported.WriteWord(0, 12, std::bit_cast<uint32_t>(7.0f));
	Imported.WriteWord(0, 16, std::bit_cast<uint32_t>(11.0f));
	Imported.WriteWord(0, 56, 100);
	Imported.WriteWord(1, 12, std::bit_cast<uint32_t>(9.0f));
	const FTableEditKeys Visible{0xABCDEF12};
	const FValue Delta = FTableEdit::FilterImport(Stock.GetSchema(), Stock.Diff(Imported), Visible);
	Require(Delta.at("changes").size() == 1 && Delta.at("changes").front().at("words").size() == 1,
		"The limit bonus import kept an invisible row, a higher level, or a structural word.");

	const FValue Loaded = FTableEdit::ExtractImported(Stock.GetSchema(), Delta);
	FValue OldEdits = Loaded;
	OldEdits.front()["values"][1] = 11.0f;
	OldEdits.push_back({{"key", "ABCDEF13"}, {"values", FValue::array({9.0f})}});
	const FValue Filtered = FTableEdit::FilterEdits(Stock.GetSchema(), OldEdits, Visible);
	Require(Filtered.size() == 1 && Filtered.front().at("values") == FValue::array({7.0f}),
		"Legacy edits can still retain invisible limit bonus parameters.");

	FTable Effective = Stock;
	Effective.ApplyEdits(FTableEdit::Parse(Filtered, EStateFile::LimitBonus));
	Require(Effective.ReadValue(0, 0) == 7.0f && Effective.ReadValue(0, 1) == 0.0f && Effective.ReadWord(0, 56) == 0 &&
			Effective.ReadValue(1, 0) == 0.0f,
		"An unsupported limit bonus field reached the game table.");
}

static void TestMasteryActivity(const FPath& Directory)
{
	const FValue Native = {{"2A26B1B2", FValue::array({"FF561659"})}};
	const FPath Mod = Directory / "mod";
	const FPath Cache = FFiles::CacheDirectory(Mod);
	const FState State(Mod);
	FCommands Commands(Mod, State);
	FMasteryActivity::Publish(State.GetDirectory(), Native);
	Require(Commands.Execute("extras.LoadNativeMasteries", FValue::array()).empty(),
		"The editor used a game snapshot outside the mod cache directory.");
	FMasteryActivity::Publish(Cache, Native);
	Require(Commands.Execute("extras.LoadNativeMasteries", FValue::array()) == Native,
		"The editor could not read the native mastery snapshot from the mod cache directory.");

	const FPath SnapshotPath = Mod / "Cache/native_masteries.yaml";
	FValue Snapshot = FFiles::ReadDocument(SnapshotPath);
	Snapshot["started"] = 0;
	FFiles::WriteDocument(SnapshotPath, Snapshot);
	Require(Commands.Execute("extras.LoadNativeMasteries", FValue::array()).empty(),
		"A recycled process ID kept stale mastery locks.");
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
	Require(Tree.Phases[0].Skills.front().IsActive(States),
		"An already active native skill was eligible for reactivation.");
	States[0].Flags |= 1;
	Require(!Tree.CanActivatePhase(0, States), "A repeated native and extra choice counted twice.");
	States[2].Flags |= 1;
	Require(Tree.CanActivatePhase(0, States), "Two native skills and one extra did not unlock the first phase.");

	States[15].Flags |= 1;
	Require(!Tree.CanActivatePhase(1, States), "A skill from another tier or tree unlocked the second phase.");
	States[8].Flags |= 1;
	Require(Tree.CanActivatePhase(1, States), "Five native skills and one extra did not unlock the second phase.");
	States[15].Flags = 0;
	Require(!Tree.CanActivatePhase(1, States),
		"An eligible first-phase skill count bypassed actual first-phase activation.");
	States[15].Flags |= 1;

	States[14].Flags |= 1;
	Require(!Tree.CanActivatePhase(2, States), "Third-phase skills bypassed actual second-phase activation.");
	States[16].Flags |= 1;
	Require(Tree.CanActivatePhase(2, States), "Five native skills and one extra did not unlock the third phase.");
	States[14].Flags = 2;
	Require(!Tree.CanActivatePhase(2, States), "A different activation bit counted as the sixth skill.");
}

static void TestMessagePackEdits()
{
	const FMessagePack Table({0x82, 0xa1, 'x', 0xd9, 1, '1', 0xa1, 'x', 0xc2});
	const std::vector<FMessageField> Fields = Table.Fields();
	Require(Fields.size() == 2 && Fields[0].Path == "x" && Fields[1].Path == "x#1",
		"Duplicate MessagePack keys were lost.");
	const FBytes Edited = Table.ReplaceScalars({{Fields[0].Node, "2"}, {Fields[1].Node, "true"}});
	Require(Edited == FBytes({0x82, 0xa1, 'x', 0xd9, 1, '2', 0xa1, 'x', 0xc3}),
		"A MessagePack edit changed an untouched byte.");
}

static void TestMotionScaling()
{
	FBytes Data(64, 0);
	std::memcpy(Data.data(), "mot\0", 4);
	Data[16] = 1;
	Data[44] = 0xff;
	Data[45] = 0xff;
	Data[47] = 1;
	Data[48] = 2;
	Data[52] = 12;
	const float First = 5.0f;
	const float Last = 8.0f;
	std::memcpy(Data.data() + 56, &First, sizeof(First));
	std::memcpy(Data.data() + 60, &Last, sizeof(Last));
	Require(FMotion::Inspect(Data).Delta[0] == 3.0, "The original root motion delta is wrong.");
	Require(FMotion::Scale(Data, 2.0).Delta[0] == 6.0, "The scaled root motion delta is wrong.");
	Require(std::memcmp(Data.data() + 56, &First, sizeof(First)) == 0, "Scaling moved the original first frame.");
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

static void TestStartup(const FPath& Directory)
{
	const FPath Assets = Directory / "assets";
	const FValue Sigils = {{"sigils", FValue::array({{{"hash", "0123ABCD"}, {"skill1", "1234ABCD"}}})}};
	const FValue Labels = {
		{"en", {{"0123ABCD", "Attack Power"}}}, {"zh", {{"0123ABCD", "\xe6\x94\xbb\xe5\x87\xbb\xe5\x8a\x9b"}}}};
	const FValue Names = {{"en", {{"PL0000", "Gran"}}}, {"zh", {{"PL0000", "\xe5\x8f\xa4\xe5\x85\xb0"}}}};
	FFiles::WriteDocument(Assets / "chara.lang.yaml", Names);
	FFiles::WriteDocument(Assets / "chara.yaml", FValue::object());
	FFiles::WriteDocument(Assets / "sigils.chara.yaml", FValue::array());
	FFiles::WriteDocument(Assets / "sigils.lang.yaml", Labels);
	FFiles::WriteDocument(Assets / "sigils.yaml", Sigils);

	const FState State(Directory);
	const FPath Loadout = State.Path(EStateFile::Loadout);
	FCommands Commands(Directory, State);
	const FValue Fresh = Commands.Execute("startup.Load", {"en"});
	Require(Fresh.at("lang") == "en" && Fresh.at("config") == FState::Default(EStateFile::Loadout),
		"First launch did not use the requested locale and empty loadout.");
	Require(!std::filesystem::exists(Loadout), "Reading startup data created a loadout file.");

	FValue Saved = Fresh.at("config");
	Saved["lang"] = "zh";
	Saved["slots"].push_back(
		{{"enabled", false}, {"items", FValue::array({{{"gem", "0123ABCD"}, {"hash", "1234ABCD"}, {"level", 23}}})}});
	State.Write(EStateFile::Loadout, Saved);
	const FValue Localized = Commands.Execute("startup.Load", {"en"});
	Require(Localized.at("config") == Saved && Localized.at("lang") == "zh",
		"Startup lost the saved loadout or its locale.");
	Require(Localized.at("charaNames") == Names.at("zh") && Localized.at("names") == Labels.at("zh") &&
			Localized.at("sigils") == Sigils,
		"The initial page received the wrong catalog or locale.");

	const FBytes Invalid{'[', '\r', '\n'};
	FFiles::WriteBytes(Loadout, Invalid);
	const FValue Broken = Commands.Execute("startup.Load", {"en"});
	Require(Broken.at("config").is_null() && Broken.at("errors").contains("config") && Broken.at("sigils") == Sigils,
		"A broken loadout prevented the initial catalog from loading.");
	Require(FFiles::ReadBytes(Loadout) == Invalid, "Startup overwrote an unreadable loadout.");
}

static void WriteJsonFixture(const FPath& Path, const FValue& Value)
{
	const std::string Text = Value.dump(-1, ' ', true) + "\r\n";
	FFiles::WriteBytes(Path, std::span(reinterpret_cast<const uint8_t*>(Text.data()), Text.size()));
}
