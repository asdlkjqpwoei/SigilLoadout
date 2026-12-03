#include "GameSession.h"

#include "MasteryActivity.h"
#include "MasteryRuntime.h"

#include "native_api.h"
#include "native_internal.h"

#include <ShellApi.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <format>
#include <unordered_map>

static constexpr wchar_t ToolWindowProperty[] = L"GBFR.SigilLoadout.WinUI.Window";

static BOOL CALLBACK FindToolWindow(HWND Window, LPARAM Result);
static std::vector<FTableEdit> ChangedValues(const FTable& Baseline, const FTable& Desired, std::span<const FTableEdit> Prior);

FBytes FGameFileAccess::ReadEffective(const std::string& Name) const
{
	uint32_t Size = 0;
	const uint8_t* Data = Read(Name.c_str(), &Size);
	if (!Data || !Size)
	{
		throw std::runtime_error("Utility Manager could not read " + Name);
	}

	const std::unique_ptr<const uint8_t, FReleaseGameFile> Owner(Data, Release);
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
	: ModDirectory(std::move(ModDirectory)), Files(Files)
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
		PrepareMasteries();
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	RefreshAll();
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
			const int Result = GBFR20_WriteSkillStatusTable(Data.Desired.data(), static_cast<uint32_t>(Data.Desired.size()));
			Data.Pending = Result == GBFR20_TABLE_BUFFER_UNREADABLE || Result == GBFR20_TABLE_NOT_READY;
			if (Result >= 0)
			{
				gbfr::native::Log(std::format("Loaded {} edited skill status rows into the live table.", Result));
			}

			continue;
		}

		bool Retry = false;
		for (const FTableEdit& Edit : Data.PendingValues)
		{
			const int Result = Table == ETable::LimitBonus
				? GBFR20_SetLimitBonusLevels(Edit.Key, Edit.Mask, Edit.Values.data())
				: GBFR20_SetSkillboardValues(Edit.Key, Edit.Mask, Edit.Values.data());
			Retry |= Result == GBFR20_TABLE_BUFFER_UNREADABLE || Result == GBFR20_TABLE_NOT_READY ||
				(Table == ETable::SkillboardActions && Result == GBFR20_TABLE_SLOT_UNRESOLVED);
		}

		Data.Pending = Retry;
		if (Table == ETable::LimitBonus && !Retry)
		{
			gbfr::native::Log(std::format("Updated {} character enhancement parameter keys.", Data.PendingValues.size()));
		}
	}
}

void FGameSession::ApplyLoadout()
{
	const FLoadout Loadout = FState::ParseLoadout(State.Read(EStateFile::Loadout));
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

	if (GBFR20_ApplyLoadout(Slots.data(), static_cast<uint32_t>(Slots.size()), Overrides.data(),
		static_cast<uint32_t>(Overrides.size())) != 0)
	{
		gbfr::native::Log("Additional sigil selections loaded.");
	}
}

void FGameSession::ApplyMasteries()
{
	const FValue Characters = State.Read(EStateFile::ExtraMasteries).at("characters");
	if (Characters.empty())
	{
		FMasteryRuntime::Get().Clear();
	}
	else
	{
		PrepareMasteries();
		FMasteryRuntime::Get().Configure(MasteryCatalog->Select(Characters));
	}

	gbfr::native::RebuildPartyStatusesOnce();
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

void FGameSession::RefreshAll()
{
	std::array<bool, 7> Changed{};
	for (size_t Index = 0; Index < Changed.size(); ++Index)
	{
		try
		{
			const EStateFile File = static_cast<EStateFile>(Index);
			FPath Path = State.ExistingPath(File);
			const std::filesystem::file_time_type Stamp = Path.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(Path);
			const std::pair<FPath, std::filesystem::file_time_type> Version(std::move(Path), Stamp);
			Changed[Index] = Version != Observed[Index];
			Observed[Index] = Version;
		}
		catch (const std::exception& Error)
		{
			gbfr::native::Log(Error.what());
		}
	}

	try
	{
		if (Changed[static_cast<size_t>(EStateFile::Loadout)])
		{
			ApplyLoadout();
		}

		if (Changed[static_cast<size_t>(EStateFile::Settings)])
		{
			RefreshSettings();
		}

		if (Changed[static_cast<size_t>(EStateFile::ExtraMasteries)])
		{
			ApplyMasteries();
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}

	const bool ImportsChanged = Changed[static_cast<size_t>(EStateFile::Imports)];
	if (ImportsChanged || Changed[static_cast<size_t>(EStateFile::LimitBonus)] ||
		Changed[static_cast<size_t>(EStateFile::SigilEdits)] || Changed[static_cast<size_t>(EStateFile::Skillboard)])
	{
		try
		{
			const FValue Workspace = State.Read(EStateFile::Imports);
			for (const FTableSchema& Schema : FTableSchema::Supported())
			{
				const std::optional<EStateFile> Editor = Schema.Editor;
				if (ImportsChanged || (Editor && Changed[static_cast<size_t>(*Editor)]))
				{
					try
					{
						ReloadTable(Schema.Type, Workspace);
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
			FMasteryActivity::Publish(State.GetDirectory(), Active);
			PublishedMasteries = std::move(Active);
		}
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
	}
}

void FGameSession::RefreshSettings()
{
	const int Key = State.Read(EStateFile::Settings).value("hotkey", static_cast<int>(VK_F1));
	if (Key >= VK_F1 && Key <= VK_F12)
	{
		VirtualKey = Key;
	}
}

void FGameSession::ReloadTable(ETable Table, const FValue& Workspace)
{
	FTableState& Data = Tables.at(static_cast<size_t>(Table));
	const FTableSchema& Schema = FTableSchema::Get(Table);
	const FValue& Imports = Workspace.at("tables");
	const FValue Delta = Imports.value(Schema.Name, FValue());
	const FValue DesiredEdits = Schema.Editor ? State.ReadEdits(*Schema.Editor, Workspace) : FValue::array();
	if (Data.LastImport == Delta && Data.LastEdits == DesiredEdits)
	{
		return;
	}

	const std::vector<FTableEdit> Edits = Schema.Editor
		? FTableEdit::Parse(DesiredEdits, *Schema.Editor) : std::vector<FTableEdit>();

	const bool HasImport = !Delta.is_null() && !Delta.at("changes").empty();
	if (!HasImport && Edits.empty() && Data.Desired.empty())
	{
		return;
	}

	if (Data.Baseline.empty())
	{
		Data.Baseline = Files.ReadEffective(Schema.ArchivePath());
	}

	const FTable Base(Table, Data.Baseline);
	FTable Next = Base;
	if (HasImport)
	{
		Next.ApplyImport(Delta, true);
	}

	if (!Edits.empty())
	{
		Next.ApplyEdits(Edits);
	}

	if (Next.GetBytes() == Data.Desired || (Data.Desired.empty() && Next.GetBytes() == Data.Baseline))
	{
		Data.LastImport = Delta;
		Data.LastEdits = DesiredEdits;
		return;
	}

	if (Table != ETable::LimitBonus || HasImport || Data.Registered)
	{
		Files.Register(Schema.ArchivePath(), Next.GetBytes());
		IndexDirty |= !Data.Registered;
		Data.Registered = true;
	}

	if (Table == ETable::LimitBonus || Table == ETable::SkillboardActions)
	{
		Data.PendingValues = ChangedValues(Base, Next, Data.PriorValues);
		Data.PriorValues = ChangedValues(Base, Next, {});
	}

	Data.LastImport = Delta;
	Data.LastEdits = DesiredEdits;
	Data.Desired = Next.GetBytes();
	Data.Pending = Table == ETable::SigilStatus || !Data.PendingValues.empty();
	gbfr::native::Log(std::format("Merged {} with {} explicit parameter edits.", Schema.Name, Edits.size()));
}

void FGameSession::Run(std::stop_token Stop)
{
	uint64_t LastRead = 0;
	uint64_t LastLive = 0;
	while (!Stop.stop_requested())
	{
		PollHotkey();
		const uint64_t Now = GetTickCount64();
		if (Now - LastRead >= 500)
		{
			RefreshAll();
			LastRead = Now;
		}

		if (Now - LastLive >= 2000)
		{
			ApplyHotTables();
			RefreshMasteryActivity();
			LastLive = Now;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(45));
	}
}

void FGameSession::PollHotkey()
{
	const bool Pressed = (GetAsyncKeyState(VirtualKey) & 0x8000) != 0;
	const bool Triggered = Pressed && !KeyDown;
	KeyDown = Pressed;
	if (!Triggered)
	{
		return;
	}

	const HWND Foreground = GetForegroundWindow();
	DWORD Owner = 0;
	GetWindowThreadProcessId(Foreground, &Owner);
	if (GetPropW(Foreground, ToolWindowProperty))
	{
		ShowWindowAsync(Foreground, SW_MINIMIZE);
		return;
	}

	if (Owner != GetCurrentProcessId())
	{
		return;
	}

	HWND Existing = nullptr;
	EnumWindows(&FindToolWindow, reinterpret_cast<LPARAM>(&Existing));
	if (Existing)
	{
		if (IsIconic(Existing))
		{
			ShowWindowAsync(Existing, SW_RESTORE);
		}

		SetForegroundWindow(Existing);
		return;
	}

	const FPath Tool = ModDirectory / "SigilLoadout.exe";
	const HINSTANCE Result = ShellExecuteW(nullptr, L"open", Tool.c_str(), nullptr, ModDirectory.c_str(), SW_SHOWNORMAL);
	if (reinterpret_cast<INT_PTR>(Result) <= 32)
	{
		gbfr::native::Log("Cannot launch SigilLoadout.exe.");
	}
}

void FGameSession::WorkerMain(std::stop_token Stop, FGameSession* Session)
{
	Session->Run(Stop);
}

static BOOL CALLBACK FindToolWindow(HWND Window, LPARAM Result)
{
	if (GetPropW(Window, ToolWindowProperty))
	{
		*reinterpret_cast<HWND*>(Result) = Window;
		return FALSE;
	}

	return TRUE;
}

static std::vector<FTableEdit> ChangedValues(const FTable& Baseline, const FTable& Desired, std::span<const FTableEdit> Prior)
{
	std::unordered_map<uint64_t, uint16_t> PriorMasks;
	std::unordered_map<uint64_t, size_t> Index;
	for (const FTableEdit& Edit : Prior)
	{
		PriorMasks.emplace(Edit.Key, Edit.Mask);
	}

	const size_t Offset = Baseline.GetSchema().ValueOffset;
	std::vector<FTableEdit> Result;
	for (size_t Row = 0; Row < Baseline.GetRows(); ++Row)
	{
		const uint64_t Key = Baseline.RowKey(Row);
		const std::pair<std::unordered_map<uint64_t, size_t>::iterator, bool> Added = Index.emplace(Key, Row);
		if (!Added.second)
		{
			continue;
		}

		FTableEdit Edit;
		Edit.Key = static_cast<uint32_t>(Key);
		const std::unordered_map<uint64_t, uint16_t>::const_iterator Found = PriorMasks.find(Key);
		Edit.Mask = Found == PriorMasks.end() ? 0 : Found->second;
		for (size_t Slot = 0; Slot < Edit.Values.size(); ++Slot)
		{
			const size_t Position = Offset + Slot * sizeof(float);
			const uint32_t Value = Desired.ReadWord(Row, Position);
			if (Value != Baseline.ReadWord(Row, Position))
			{
				Edit.Mask |= static_cast<uint16_t>(1u << Slot);
			}

			Edit.Values[Slot] = std::bit_cast<float>(Value);
		}

		if (Edit.Mask)
		{
			Result.push_back(Edit);
		}
	}

	return Result;
}
