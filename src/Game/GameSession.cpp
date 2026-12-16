#include "GameSession.h"

#include "ActionMessage.h"
#include "MasteryActivity.h"
#include "MasteryRuntime.h"

#include "native_api.h"
#include "native_internal.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <format>
#include <functional>
#include <mutex>
#include <set>

FBytes FGameFileAccess::ReadEffective(const std::string& Name) const
{
	uint32_t Size = 0;
	const uint8_t* Data = Read(Name.c_str(), &Size);
	const std::unique_ptr<const uint8_t, FReleaseGameFile> Owner(Data, Release);

	if (!Data || !Size)
	{
		throw std::runtime_error("Utility Manager could not read " + Name);
	}

	return FBytes(Data, Data + Size);
}

void FGameFileAccess::Register(const std::string& Name, const FBytes& Bytes) const
{
	if (!Store(Name.c_str(), Bytes.data(), static_cast<uint32_t>(Bytes.size())))
	{
		throw std::runtime_error("Utility Manager could not register " + Name);
	}
}

FGameSession::FGameSession(FPath ModDirectory, FGameFileAccess Files)
	: ModDirectory(std::move(ModDirectory)), State(this->ModDirectory), Files(Files)
{
}

FGameSession::~FGameSession()
{
	if (Worker.joinable())
	{
		Worker.request_stop();
		Worker.join();
	}
}

void FGameSession::Start()
{
	try
	{
		State.MigrateImports(ModDirectory / "assets");
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	try
	{
		PrepareMasteries();
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	RegisterActionMessages(EStateFile::ActionEdits);
	RegisterActionMessages(EStateFile::GlobalParamEdits);
	RefreshAll(true);
	Worker = std::jthread(&FGameSession::WorkerMain, this);
}

void FGameSession::ApplyHotTables()
{
	for (size_t Index = 0; Index < Tables.size(); ++Index)
	{
		FTableState& Data = Tables[Index];

		if (!Data.Pending)
		{
			continue;
		}

		const ETable Table = static_cast<ETable>(Index);

		if (Table == ETable::SigilStatus)
		{
			const int Result =
				GBFR20_WriteSkillStatusTable(Data.Desired.data(), static_cast<uint32_t>(Data.Desired.size()));
			Data.Pending = Result == GBFR20_TABLE_BUFFER_UNREADABLE || Result == GBFR20_TABLE_NOT_READY;

			if (Result >= 0)
			{
				gbfr::native::Log(std::format("Loaded {} edited skill status rows into the live table.", Result));
			}

			continue;
		}

		size_t Completed = 0;

		for (const FTableEdit& Edit : Data.PendingValues)
		{
			const int Result = Table == ETable::LimitBonus
				? GBFR20_SetLimitBonusLevels(Edit.Key, Edit.Mask, Edit.Values.data())
				: GBFR20_SetSkillboardValues(Edit.Key, Edit.Mask, Edit.Values.data());

			if (Result == GBFR20_TABLE_BUFFER_UNREADABLE || Result == GBFR20_TABLE_NOT_READY ||
				(Table == ETable::SkillboardActions && Result == GBFR20_TABLE_SLOT_UNRESOLVED))
			{
				// Readiness is shared by all keys in this table.
				break;
			}

			++Completed;
		}

		if (Table == ETable::LimitBonus && Completed != Data.PendingValues.size())
		{
			// This table has no registered replacement. A new buffer needs the whole batch.
			continue;
		}

		Data.PendingValues.erase(Data.PendingValues.begin(), Data.PendingValues.begin() + Completed);
		Data.Pending = !Data.PendingValues.empty();

		if (Table == ETable::LimitBonus && Completed)
		{
			gbfr::native::Log(std::format("Updated {} character enhancement parameter keys.", Completed));
		}
	}
}

bool FGameSession::ApplyLoadout()
{
	FLoadout Loadout = FState::ParseLoadout(State.Read(EStateFile::Loadout));

	if (Loadout == AppliedLoadout)
	{
		return false;
	}

	std::vector<GBFR20_TemplateSlot> Slots;
	std::vector<GBFR20_ExclusiveOverride> Overrides;
	Slots.reserve(Loadout.Slots.size());
	Overrides.reserve(Loadout.DisabledExclusives.size());

	for (const FLoadoutSlot& Slot : Loadout.Slots)
	{
		const uint32_t Secondary = Slot.SubSkill ? Slot.SubSkill : gbfr::native::kUnwornCharacterHash;
		Slots.push_back({Slot.Gem, Slot.MainSkill, Slot.MainLevel, Secondary, Slot.SubLevel, Slot.MainLevel});
	}

	for (const FExclusiveToggle& Toggle : Loadout.DisabledExclusives)
	{
		Overrides.push_back({Toggle.Character, Toggle.Skill, 1, {}});
	}

	if (!GBFR20_ApplyLoadout(Slots.data(),
			static_cast<uint32_t>(Slots.size()),
			Overrides.data(),
			static_cast<uint32_t>(Overrides.size())))
	{
		return false;
	}

	AppliedLoadout = std::move(Loadout);
	gbfr::native::Log("Additional sigil selections loaded.");
	return true;
}

bool FGameSession::ApplyMasteries()
{
	FValue Characters = State.Read(EStateFile::ExtraMasteries).at("characters");

	if (Characters == AppliedMasteries)
	{
		return false;
	}

	if (Characters.empty())
	{
		FMasteryRuntime::Get().Clear();
	}
	else
	{
		PrepareMasteries();
		FMasteryRuntime::Get().Configure(MasteryCatalog->Select(Characters));
	}

	AppliedMasteries = std::move(Characters);
	return true;
}

void FGameSession::PrepareMasteries()
{
	if (!MasteryCatalog)
	{
		const FValue Rules = FFiles::ReadDocument(ModDirectory / "assets" / "mastery_rules.yaml");
		MasteryCatalog.emplace(Files.ReadEffective("system/table/skillboard_layout.tbl"), Rules);
	}

	FMasteryRuntime::Get().Prepare();
}

void FGameSession::RefreshAll(bool Startup)
{
	using FClock = std::chrono::steady_clock;
	const FClock::time_point Now = FClock::now();
	static constexpr std::array WatchedFiles{
		EStateFile::Loadout,
		EStateFile::SigilEdits,
		EStateFile::LimitBonus,
		EStateFile::Skillboard,
		EStateFile::LegacyImports,
		EStateFile::ExtraMasteries,
	};
	bool Queued = false;

	for (EStateFile File : WatchedFiles)
	{
		try
		{
			const size_t Index = static_cast<size_t>(File);
			FPath Path = State.ExistingPath(File);
			const std::filesystem::file_time_type Stamp =
				Path.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(Path);
			const std::pair<FPath, std::filesystem::file_time_type> Version(std::move(Path), Stamp);

			if (Version != Observed[Index])
			{
				Observed[Index] = Version;
				PendingFiles[Index] = true;
				Queued = true;
			}
		}
		catch (const std::exception& Error)
		{
			gbfr::native::Log(Error.what());
		}
	}

	if (Queued)
	{
		if (EditBatchStarted == FClock::time_point())
		{
			EditBatchStarted = Now;
		}

		ApplyEditsAfter = std::min(Now + std::chrono::milliseconds(350), EditBatchStarted + std::chrono::seconds(2));
	}

	if (!Startup && Now < ApplyEditsAfter)
	{
		return;
	}

	const std::array<bool, StateFileCount> Changed = PendingFiles;
	PendingFiles.fill(false);
	ApplyEditsAfter = {};
	EditBatchStarted = {};

	bool Rebuild = false;
	try
	{
		if (Changed[static_cast<size_t>(EStateFile::ExtraMasteries)])
		{
			Rebuild = ApplyMasteries();
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	try
	{
		if (Changed[static_cast<size_t>(EStateFile::Loadout)] && ApplyLoadout())
		{
			// Applying a new loadout already refreshes the party using the current masteries.
			Rebuild = false;
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	if (Rebuild)
	{
		try
		{
			gbfr::native::RebuildPartyStatusesOnce();
		}
		catch (const std::exception& Error)
		{
			gbfr::native::Log(Error.what());
		}
	}

	const bool ImportsChanged = Changed[static_cast<size_t>(EStateFile::LegacyImports)];

	if (ImportsChanged || Changed[static_cast<size_t>(EStateFile::LimitBonus)] ||
		Changed[static_cast<size_t>(EStateFile::SigilEdits)] || Changed[static_cast<size_t>(EStateFile::Skillboard)])
	{
		try
		{
			const FValue LegacyImports = State.Read(EStateFile::LegacyImports);

			for (const FTableSchema& Schema : FTableSchema::Supported())
			{
				if (ImportsChanged || Changed[static_cast<size_t>(Schema.Editor)])
				{
					try
					{
						ReloadTable(Schema, LegacyImports);
					}
					catch (const std::exception& Error)
					{
						gbfr::native::Log(Error.what());
					}
				}
			}
		}
		catch (const std::exception& Error)
		{
			gbfr::native::Log(Error.what());
		}
	}

	if (IndexDirty && Files.Commit())
	{
		IndexDirty = false;
	}
}

void FGameSession::RefreshMasteryActivity()
{
	if (!MasteryCatalog)
	{
		return;
	}

	try
	{
		FValue Active = FMasteryRuntime::Get().ReadNativeMasteries(*MasteryCatalog);

		if (Active != PublishedMasteries)
		{
			FMasteryActivity::Publish(FFiles::CacheDirectory(ModDirectory), Active);
			PublishedMasteries = std::move(Active);
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}
}

void FGameSession::RegisterActionMessages(EStateFile File)
{
	try
	{
		const bool Character = File == EStateFile::ActionEdits;
		const FValue Edits = State.ReadEdits(File);
		std::set<std::string, std::less<>> MessageNames;

		for (const FValue& Edit : Edits)
		{
			if (!Edit.at("value").is_null())
			{
				MessageNames.emplace(Edit.at(Character ? "char" : "table").get_ref<const std::string&>());
			}
		}

		for (const std::string& Table : MessageNames)
		{
			try
			{
				const std::string Name =
					Character ? FActionMessage::ActionEntry(Table) : FActionMessage::GlobalTableName(Table);
				const FMessagePack Original(Files.ReadEffective(Name));
				const FActionMessageEdits Result = Character
					? FActionMessage::BuildCharacter(Table, Original, Edits, true)
					: FActionMessage::BuildGlobal(
						  Table, Original, Edits, FActionMessage::GlobalEdits(Table, Edits), true);

				if (!Result.Output.empty())
				{
					Files.Register(Name, Result.Output);
					IndexDirty = true;
				}
			}
			catch (const std::exception& Error)
			{
				gbfr::native::Log(std::format("{}: {}", Table, Error.what()));
			}
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(std::format("{}: {}", FState::FileStem(File), Error.what()));
	}
}

void FGameSession::ReloadTable(const FTableSchema& Schema, const FValue& LegacyImports)
{
	const ETable Table = Schema.Type;
	FTableState& Data = Tables.at(static_cast<size_t>(Table));
	FValue Document = State.Read(Schema.Editor);

	if (!Data.EditorKeys)
	{
		if (LegacyImports.empty() && Document.at("edits").empty())
		{
			return;
		}

		Data.EditorKeys = FTableEdit::LoadKeys(Schema, ModDirectory / "assets");
	}

	FTableEdit::MigrateLegacy(Schema, Document, LegacyImports, *Data.EditorKeys);
	FValue DesiredEdits = FTableEdit::FilterEdits(Schema, Document.at("edits"), *Data.EditorKeys);

	if (Data.LastEdits == DesiredEdits)
	{
		return;
	}

	const std::vector<FTableEdit> Edits = FTableEdit::Parse(DesiredEdits, Schema.Editor);

	if (Edits.empty() && Data.Desired.empty())
	{
		Data.LastEdits = std::move(DesiredEdits);
		return;
	}

	if (Data.Baseline.empty())
	{
		Data.Baseline = Files.ReadEffective(Schema.ArchivePath());
	}

	const FTable Base(Table, Data.Baseline);
	FTable Next = Base;

	if (!Edits.empty())
	{
		Next.ApplyEdits(Edits);
	}

	if (Next.GetBytes() == Data.Desired || (Data.Desired.empty() && Next.GetBytes() == Data.Baseline))
	{
		Data.LastEdits = std::move(DesiredEdits);
		return;
	}

	if (Table != ETable::LimitBonus)
	{
		Files.Register(Schema.ArchivePath(), Next.GetBytes());
		IndexDirty |= !Data.Registered;
		Data.Registered = true;
	}

	if (Table == ETable::LimitBonus)
	{
		Data.PendingValues = Next.ChangedValuesFrom(Base, Data.PriorValues);
		Data.PriorValues = Next.ChangedValuesFrom(Base);
	}
	else if (Table == ETable::SkillboardActions)
	{
		if (Data.Desired.empty())
		{
			Data.PendingValues = Next.ChangedValuesFrom(Base);
		}
		else
		{
			const FTable Previous(Table, Data.Desired);
			Data.PendingValues = Next.ChangedValuesFrom(Previous, Data.PendingValues);
		}
	}

	Data.LastEdits = std::move(DesiredEdits);
	Data.Desired = Next.GetBytes();
	Data.Pending = Table == ETable::SigilStatus || !Data.PendingValues.empty();
	gbfr::native::Log(std::format("Merged {} with {} explicit parameter edits.", Schema.Name, Edits.size()));
}

void FGameSession::Run(std::stop_token Stop)
{
	using FClock = std::chrono::steady_clock;
	constexpr std::chrono::milliseconds ReadInterval(500);
	constexpr std::chrono::seconds LiveInterval(2);
	FClock::time_point NextRead = FClock::now();
	FClock::time_point NextLive = NextRead;
	std::mutex WaitMutex;
	std::unique_lock Guard(WaitMutex);
	std::condition_variable_any Wake;

	while (!Stop.stop_requested())
	{
		const FClock::time_point Now = FClock::now();

		if (Now >= NextRead)
		{
			RefreshAll();
			NextRead = Now + ReadInterval;
		}

		if (Now >= NextLive)
		{
			ApplyHotTables();
			RefreshMasteryActivity();
			NextLive = Now + LiveInterval;
		}

		Wake.wait_until(
			Guard, Stop, std::min(NextRead, NextLive), std::bind_front(&std::stop_token::stop_requested, Stop));
	}
}

void FGameSession::WorkerMain(std::stop_token Stop, FGameSession* Session)
{
	Session->Run(Stop);
}
