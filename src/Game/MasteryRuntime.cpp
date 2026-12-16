#include "MasteryRuntime.h"

#include "native_internal.h"

#include <bitset>
#include <format>

static constexpr size_t EffectStateOffset = 0x18;
static constexpr size_t EffectStateStride = 0x38;
static constexpr size_t EffectStateCount = 400;
static constexpr uint32_t SkillboardGroup = 4;
static constexpr size_t NativeStatusBucketSize = 16;
static constexpr size_t NativeStatusNodeLimit = 64;
static constexpr size_t TrackedActorLimit = 64;

static constexpr size_t OverviewCharacterOffset = 0x50C;
static constexpr std::array<size_t, 3> OverviewSkillLists{0x510, 0x528, 0x540};
static constexpr size_t OverviewControllerStackOffset = 0x18;
static constexpr size_t OverviewReturnStackOffset = 0x48;
static constexpr size_t OverviewStatusOffset = 0xF0;
static constexpr size_t MasterySlotLimit = 1000;

using FEffectStates = std::array<FMasteryEffectState, EffectStateCount>;

static uintptr_t FindNativeStatus(uintptr_t Progression, const FMasteryActivityBinding& Layout, uint32_t Character);
static uint32_t GetCharacter(uint64_t CharacterPair);
static bool IsSelected(std::span<const FMasterySkill> Skills, uint32_t Index);
static bool ReadEffectState(uintptr_t Status, size_t Index, FMasteryEffectState& State);
static bool ReadNativeState(uintptr_t Progression,
	const FMasteryActivityBinding& Layout,
	uint32_t CharacterPairOffset,
	uint32_t Character,
	FEffectStates& States);
static bool ReadOverviewSkills(uintptr_t Overview, std::bitset<MasterySlotLimit>& Active);
static bool ReadStatusEffects(uintptr_t Status, FEffectStates& States);
static bool ReadWord(uintptr_t Address, uint32_t& Value);
static uintptr_t ResolveGlobalReference(const gbfr::native::CodeSectionView& View, size_t Reference);
static bool WriteWord(uintptr_t Address, uint32_t Value);

FMasteryRuntime& FMasteryRuntime::Get()
{
	static FMasteryRuntime Runtime;
	return Runtime;
}

void FMasteryRuntime::Clear()
{
	Selections.store(nullptr, std::memory_order_release);
}

void FMasteryRuntime::Configure(FMasterySelections NewSelections)
{
	if (NewSelections.empty())
	{
		Clear();
		return;
	}

	Prepare();
	const std::shared_ptr<const FMasterySelections> Next =
		std::make_shared<const FMasterySelections>(std::move(NewSelections));
	Reported.store(false, std::memory_order_relaxed);
	OverviewReported.store(false, std::memory_order_relaxed);
	Selections.store(Next, std::memory_order_release);
}

void FMasteryRuntime::Prepare()
{
	if (!ActorReadyHook)
	{
		Install();
	}
}

FValue FMasteryRuntime::ReadNativeMasteries(const FMasteryCatalog& Catalog) const
{
	FValue Characters = FValue::object();
	uint64_t Progression = 0;

	if (!ProgressionAddress || !gbfr::native::SafeReadUint64(ProgressionAddress, Progression) || !Progression)
	{
		return Characters;
	}

	for (const FMasterySkills::value_type& Entry : Catalog.GetSkills())
	{
		FEffectStates States;

		if (!ReadNativeState(Progression, ActivityLayout, ActorLayout.CharacterPairOffset, Entry.first, States))
		{
			continue;
		}

		FValue Skills = FValue::array();

		for (const FMasterySkill& Skill : Entry.second)
		{
			if (Skill.Effect.IsActive(States))
			{
				Skills.push_back(FState::PrintHash(Skill.Effect.Key));
			}
		}

		Characters[FState::PrintHash(Entry.first)] = std::move(Skills);
	}

	return Characters;
}

size_t FMasteryRuntime::ActivateMissingSkills(
	void* Status, std::span<const FMasterySkill> Skills, std::vector<FMasterySkill>* Applied) const
{
	FEffectStates States;

	if (Skills.empty() || !ReadStatusEffects(reinterpret_cast<uintptr_t>(Status), States))
	{
		return 0;
	}

	size_t Added = 0;

	for (const FMasterySkill& Skill : Skills)
	{
		const FMasteryEffectState* Active = Skill.Effect.FindState(States);

		if (!Active || (Active->Flags & Skill.Effect.Mask))
		{
			continue;
		}

		Activate(Status, SkillboardGroup, Skill.Index, 0);
		const size_t Entry = static_cast<size_t>(Active - States.data());

		if (ReadEffectState(reinterpret_cast<uintptr_t>(Status), Entry, States[Entry]) &&
			Active->Effect == Skill.Effect.Key && (Active->Flags & Skill.Effect.Mask))
		{
			++Added;

			if (Applied && !IsSelected(*Applied, Skill.Index))
			{
				Applied->push_back(Skill);
			}
		}
	}

	return Added;
}

void FMasteryRuntime::AppendOverviewSkills(uintptr_t Overview)
{
	const std::shared_ptr<const FMasterySelections> Current = Selections.load(std::memory_order_acquire);
	uint32_t Character = 0;

	if (!Current || !ReadWord(Overview + OverviewCharacterOffset, Character))
	{
		return;
	}

	const FMasterySelections::const_iterator Selection = Current->find(Character);

	if (Selection == Current->end())
	{
		return;
	}

	std::bitset<MasterySlotLimit> Active;

	if (!ReadOverviewSkills(Overview, Active))
	{
		return;
	}

	for (const FMasterySkill& Skill : Selection->second.Skills)
	{
		const uint32_t Index = Skill.Index;

		if (Index < Active.size() && !Active.test(Index))
		{
			AppendOverviewSkill(reinterpret_cast<void*>(Overview), Index);
			Active.set(Index);
		}
	}

	if (!OverviewReported.exchange(true, std::memory_order_relaxed))
	{
		gbfr::native::Log(std::format(
			"Master Trait Details resolved {} distinct skill slots for {:08X}.", Active.count(), Character));
	}
}

void FMasteryRuntime::ApplyVariantPhases(void* Status, std::span<const FMasteryTree> Trees) const
{
	FEffectStates States;

	if (!ReadStatusEffects(reinterpret_cast<uintptr_t>(Status), States))
	{
		return;
	}

	for (const FMasteryTree& Tree : Trees)
	{
		for (size_t Stage = 0; Stage < Tree.Phases.size(); ++Stage)
		{
			const FMasteryPhase& Phase = Tree.Phases[Stage];
			const FMasteryEffectState* Active = Phase.Effect.FindState(States);

			if (!Phase.Slot || !Active)
			{
				continue;
			}

			const bool Eligible = Tree.CanActivatePhase(Stage, States);
			const bool WasActive = (Active->Flags & Phase.Effect.Mask) != 0;

			if (Eligible == WasActive)
			{
				continue;
			}

			if (Eligible)
			{
				Activate(Status, SkillboardGroup, *Phase.Slot, 0);
			}
			else
			{
				Deactivate(Status, SkillboardGroup, *Phase.Slot);
			}

			const size_t Entry = static_cast<size_t>(Active - States.data());

			if (!ReadEffectState(reinterpret_cast<uintptr_t>(Status), Entry, States[Entry]) ||
				Active->Effect != Phase.Effect.Key)
			{
				return;
			}
		}
	}
}

void FMasteryRuntime::Install()
{
	gbfr::native::CodeSectionView View;

	if (!gbfr::native::TryGetCodeSection(View))
	{
		throw std::runtime_error("Could not inspect the game's code section for extra masteries.");
	}

	const uint8_t* Code = reinterpret_cast<const uint8_t*>(gbfr::native::g_image_base + View.rva);
	const std::optional<FMasteryBinding> Binding = FMasteryBinding::Resolve(std::span(Code, View.size));

	if (!Binding)
	{
		throw std::runtime_error("Extra masteries are unavailable for this game layout.");
	}

	ActorTablesAddress = ResolveGlobalReference(View, Binding->ActorTableReference);

	if (!ActorTablesAddress)
	{
		throw std::runtime_error("Could not validate the actor's mastery table reference.");
	}

	if (const std::optional<FMasteryActivityBinding> Activity =
			FMasteryActivityBinding::Resolve(std::span(Code, View.size)))
	{
		ActivityLayout = *Activity;
		ProgressionAddress = ResolveGlobalReference(View, Activity->Reference);
	}

	ActorLayout = *Binding;
	ResolvePhases = reinterpret_cast<FPhaseFunction>(Code + Binding->ResolvePhases);
	Activate = reinterpret_cast<FActivateFunction>(Code + Binding->ActivateSlot);
	Deactivate = reinterpret_cast<FDeactivateFunction>(Code + Binding->DeactivateSlot);
	ActorPhaseReturn = reinterpret_cast<uintptr_t>(Code + Binding->ActorPhaseCall + 5);
	ActorPhasesHook = safetyhook::create_mid(
		const_cast<uint8_t*>(Code + Binding->ActorPhaseCall), &OnActorPhases, safetyhook::MidHook::StartDisabled);
	ActorReadyHook = safetyhook::create_mid(
		const_cast<uint8_t*>(Code + Binding->ActorReady), &OnActorReady, safetyhook::MidHook::StartDisabled);

	if (!ActorPhasesHook || !ActorReadyHook || !ActorPhasesHook.enable().has_value() ||
		!ActorReadyHook.enable().has_value())
	{
		ActorReadyHook.reset();
		ActorPhasesHook.reset();
		throw std::runtime_error("Could not enable the actor mastery hooks.");
	}

	gbfr::native::Log("Actor mastery hooks and the native phase resolver validated.");

	if (ProgressionAddress)
	{
		gbfr::native::Log("Read-only native mastery records validated.");
	}

	InstallOverview(std::span(Code, View.size));
}

void FMasteryRuntime::InstallOverview(std::span<const uint8_t> Code)
{
	const std::optional<FMasteryOverviewBinding> Binding = FMasteryOverviewBinding::Resolve(Code);

	if (!Binding)
	{
		gbfr::native::Log("Could not validate the read-only Master Trait Details layout.");
		return;
	}

	AppendOverviewSkill = reinterpret_cast<FAppendOverviewSkill>(Code.data() + Binding->AppendSkill);
	OverviewPhaseViewReturn = reinterpret_cast<uintptr_t>(Code.data() + Binding->PhaseViewReturn);
	OverviewSkillsHook = safetyhook::create_mid(
		const_cast<uint8_t*>(Code.data() + Binding->SortSkills), &OnOverviewSkills, safetyhook::MidHook::StartDisabled);
	OverviewPhasesHook = safetyhook::create_mid(const_cast<uint8_t*>(Code.data() + Binding->PhaseCopyReady),
		&OnOverviewPhases,
		safetyhook::MidHook::StartDisabled);

	if (!OverviewSkillsHook || !OverviewPhasesHook || !OverviewSkillsHook.enable().has_value() ||
		!OverviewPhasesHook.enable().has_value())
	{
		OverviewSkillsHook.reset();
		OverviewPhasesHook.reset();
		gbfr::native::Log("Could not enable the read-only Master Trait Details hooks.");
		return;
	}

	gbfr::native::Log("Read-only Master Trait Details hooks validated.");
}

void FMasteryRuntime::ProjectOverviewPhases(const safetyhook::Context& Context) const
{
	const std::shared_ptr<const FMasterySelections> Current = Selections.load(std::memory_order_acquire);
	uint64_t ReturnAddress = 0;
	uint64_t Overview = 0;

	if (!Current || !gbfr::native::SafeReadUint64(Context.rbp + OverviewReturnStackOffset, ReturnAddress) ||
		ReturnAddress != OverviewPhaseViewReturn ||
		!gbfr::native::SafeReadUint64(Context.rbp + OverviewControllerStackOffset, Overview))
	{
		return;
	}

	uint32_t Character = 0;

	if (!ReadWord(Overview + OverviewCharacterOffset, Character))
	{
		return;
	}

	const FMasterySelections::const_iterator Selection = Current->find(Character);

	if (Selection == Current->end())
	{
		return;
	}

	const uintptr_t Copy = Context.rdi + OverviewStatusOffset;
	uint64_t CharacterPair = 0;

	if (!gbfr::native::SafeReadUint64(Copy + ActorLayout.CharacterPairOffset, CharacterPair))
	{
		return;
	}

	const uint32_t Base = static_cast<uint32_t>(CharacterPair);

	if (GetCharacter(CharacterPair) != Character)
	{
		return;
	}

	// The UI has already made its own status copy. Resolve the displayed actor's type and
	// tier counts in that copy so the native overview can show the phases it unlocked.
	if (Base != Character && !WriteWord(Copy + ActorLayout.CharacterPairOffset, Character))
	{
		return;
	}

	void* const Status = reinterpret_cast<void*>(Copy);
	ActivateMissingSkills(Status, Selection->second.Skills, nullptr);
	ResolvePhases(reinterpret_cast<void*>(Context.r12), Status);
}

bool FMasteryRuntime::RemoveExtraSkills(void* Status,
	uint32_t Character,
	std::span<const FMasterySkill> Selected,
	std::vector<FMasterySkill>& Applied) const
{
	FEffectStates Live;
	FEffectStates Native;
	uint64_t Progression = 0;
	const uintptr_t Address = reinterpret_cast<uintptr_t>(Status);

	if (Applied.empty() || !ReadStatusEffects(Address, Live) || !ProgressionAddress ||
		!gbfr::native::SafeReadUint64(ProgressionAddress, Progression) ||
		!ReadNativeState(Progression, ActivityLayout, ActorLayout.CharacterPairOffset, Character, Native))
	{
		return false;
	}

	bool Removed = false;
	std::vector<FMasterySkill> Remaining;

	for (const FMasterySkill& Skill : Applied)
	{
		const FMasteryEffectState* Effect = Skill.Effect.FindState(Live);

		if (!Effect || !(Effect->Flags & Skill.Effect.Mask) || Skill.Effect.IsActive(Native))
		{
			continue;
		}

		if (IsSelected(Selected, Skill.Index))
		{
			Remaining.push_back(Skill);
			continue;
		}

		Deactivate(Status, SkillboardGroup, Skill.Index);
		const size_t Entry = static_cast<size_t>(Effect - Live.data());

		if (ReadEffectState(Address, Entry, Live[Entry]) && Effect->Effect == Skill.Effect.Key &&
			!(Effect->Flags & Skill.Effect.Mask))
		{
			Removed = true;
		}
		else
		{
			Remaining.push_back(Skill);
		}
	}

	Applied = std::move(Remaining);
	return Removed;
}

bool FMasteryRuntime::Resolve(void* Tables, void* Status, bool ResolveWithoutChanges, bool InheritApplied)
{
	const std::shared_ptr<const FMasterySelections> Current = Selections.load(std::memory_order_acquire);
	uint64_t CharacterPair = 0;
	const uintptr_t Address = reinterpret_cast<uintptr_t>(Status);

	if ((!Current && !HasAppliedActors.load(std::memory_order_acquire)) || !Status || !Tables ||
		!gbfr::native::SafeReadUint64(Address + ActorLayout.CharacterPairOffset, CharacterPair))
	{
		return false;
	}

	const uint32_t Base = static_cast<uint32_t>(CharacterPair);
	const uint32_t Character = GetCharacter(CharacterPair);
	const FMasterySelection* Desired = nullptr;

	if (Current)
	{
		const FMasterySelections::const_iterator Entry = Current->find(Character);

		if (Entry != Current->end())
		{
			Desired = &Entry->second;
		}
	}

	FAppliedActorMasteries Applied = TakeApplied(Address, Character, InheritApplied);

	if (ResolveWithoutChanges)
	{
		// This call site follows the game's own full mastery load for the actor.
		Applied.Skills.clear();
	}

	if (!Desired && Applied.Skills.empty())
	{
		return false;
	}

	const std::span<const FMasterySkill> Skills =
		Desired ? std::span<const FMasterySkill>(Desired->Skills) : std::span<const FMasterySkill>();
	const bool Removed = RemoveExtraSkills(Status, Character, Skills, Applied.Skills);
	const size_t Added = ActivateMissingSkills(Status, Skills, &Applied.Skills);

	if (Added || Removed || ResolveWithoutChanges)
	{
		// Native and extra skills share these active bits. The game counts each slot once.
		ResolvePhases(Tables, Status);

		if (Base != Character)
		{
			const FMasterySelection& Layout = Desired ? *Desired : Applied.Source->at(Character);
			ApplyVariantPhases(Status, Layout.Trees);
		}
	}

	if (!Applied.Skills.empty())
	{
		if (Desired)
		{
			Applied.Source = Current;
		}

		RememberApplied(std::move(Applied));
	}

	if (Added && !Reported.exchange(true, std::memory_order_relaxed))
	{
		try
		{
			gbfr::native::Log(std::format("Extra mastery activation for {:08X}: {} new skills from {} selections.",
				Character,
				Added,
				Skills.size()));
		}
		catch (...)
		{
		}
	}

	return ResolveWithoutChanges || Added != 0 || Removed;
}

void FMasteryRuntime::RememberApplied(FAppliedActorMasteries Applied)
{
	std::lock_guard Guard(AppliedLock);

	if (AppliedActors.size() >= TrackedActorLimit)
	{
		AppliedActors.erase(AppliedActors.begin());
	}

	AppliedActors.push_back(std::move(Applied));
	HasAppliedActors.store(true, std::memory_order_release);
}

FAppliedActorMasteries FMasteryRuntime::TakeApplied(uintptr_t Status, uint32_t Character, bool InheritApplied)
{
	FAppliedActorMasteries Result{Status, Character, nullptr, {}};

	if (!HasAppliedActors.load(std::memory_order_acquire))
	{
		return Result;
	}

	std::lock_guard Guard(AppliedLock);

	for (std::vector<FAppliedActorMasteries>::iterator Entry = AppliedActors.begin(); Entry != AppliedActors.end();
		++Entry)
	{
		if (Entry->Status == Status)
		{
			if (Entry->Character == Character)
			{
				Result = std::move(*Entry);
			}

			AppliedActors.erase(Entry);
			HasAppliedActors.store(!AppliedActors.empty(), std::memory_order_release);
			break;
		}
	}

	// The local actor can inherit its status from a preview. Carry over the identity
	// of the extra effects we added so the native record can verify their ownership.
	if (InheritApplied)
	{
		for (const FAppliedActorMasteries& Entry : AppliedActors)
		{
			if (Entry.Character != Character)
			{
				continue;
			}

			if (!Result.Source)
			{
				Result.Source = Entry.Source;
			}

			for (const FMasterySkill& Skill : Entry.Skills)
			{
				if (!IsSelected(Result.Skills, Skill.Index))
				{
					Result.Skills.push_back(Skill);
				}
			}
		}
	}

	return Result;
}

void FMasteryRuntime::OnActorPhases(safetyhook::Context& Context)
{
	try
	{
		FMasteryRuntime& Runtime = Get();

		if (Runtime.Resolve(reinterpret_cast<void*>(Context.rcx), reinterpret_cast<void*>(Context.rdx), true, false))
		{
			Context.rip = Runtime.ActorPhaseReturn;
		}
	}
	catch (...)
	{
	}
}

void FMasteryRuntime::OnActorReady(safetyhook::Context& Context)
{
	try
	{
		FMasteryRuntime& Runtime = Get();
		uint64_t Tables = 0;

		if (gbfr::native::SafeReadUint64(Runtime.ActorTablesAddress, Tables))
		{
			gbfr::native::StatusIdentity Actor{};
			uint64_t Preset = 0;
			const bool InheritApplied = gbfr::native::SafeReadStatusIdentity(Context.r15, Actor) &&
				Actor.context_mode == 1 &&
				gbfr::native::SafeReadUint64(Context.r15 + Runtime.ActorLayout.ActorPresetOffset, Preset) && !Preset;
			Runtime.Resolve(reinterpret_cast<void*>(Tables),
				reinterpret_cast<void*>(Context.r15 + FMasteryBinding::ActorStatusOffset),
				false,
				InheritApplied);
		}
	}
	catch (...)
	{
	}
}

void FMasteryRuntime::OnOverviewPhases(safetyhook::Context& Context)
{
	try
	{
		Get().ProjectOverviewPhases(Context);
	}
	catch (...)
	{
	}
}

void FMasteryRuntime::OnOverviewSkills(safetyhook::Context& Context)
{
	try
	{
		Get().AppendOverviewSkills(Context.rsi);
	}
	catch (...)
	{
	}
}

static uintptr_t FindNativeStatus(uintptr_t Progression, const FMasteryActivityBinding& Layout, uint32_t Character)
{
	uint64_t Sentinel = 0;
	uint64_t Buckets = 0;
	uint32_t Mask = 0;

	if (!gbfr::native::SafeReadUint64(Progression + Layout.SentinelOffset, Sentinel) || !Sentinel ||
		!gbfr::native::SafeReadUint64(Progression + Layout.BucketsOffset, Buckets) || !Buckets ||
		!ReadWord(Progression + Layout.MaskOffset, Mask) || Mask > 4095 || (Mask & (Mask + 1)))
	{
		return 0;
	}

	const uintptr_t Bucket = Buckets + NativeStatusBucketSize * (Character & Mask);
	uint64_t First = 0;
	uint64_t Node = 0;

	if (!gbfr::native::SafeReadUint64(Bucket, First) || !gbfr::native::SafeReadUint64(Bucket + sizeof(First), Node))
	{
		return 0;
	}

	for (size_t Count = 0; Node && Node != Sentinel && Count < NativeStatusNodeLimit; ++Count)
	{
		uint32_t Key = 0;

		if (!ReadWord(Node + 0x10, Key))
		{
			break;
		}

		if (Key == Character)
		{
			uint64_t Status = 0;
			return gbfr::native::SafeReadUint64(Node + 0x18, Status) ? Status : 0;
		}

		if (Node == First || !gbfr::native::SafeReadUint64(Node + 8, Node))
		{
			break;
		}
	}

	return 0;
}

static uint32_t GetCharacter(uint64_t CharacterPair)
{
	const uint32_t Alternate = static_cast<uint32_t>(CharacterPair >> 32);
	return Alternate == gbfr::native::kUnwornCharacterHash ? static_cast<uint32_t>(CharacterPair) : Alternate;
}

static bool IsSelected(std::span<const FMasterySkill> Skills, uint32_t Index)
{
	for (const FMasterySkill& Skill : Skills)
	{
		if (Skill.Index == Index)
		{
			return true;
		}
	}

	return false;
}

static bool ReadEffectState(uintptr_t Status, size_t Index, FMasteryEffectState& State)
{
	const uintptr_t Address = Status + EffectStateOffset + Index * EffectStateStride;
	uint64_t Word = 0;

	if (!gbfr::native::SafeReadUint64(Address, Word))
	{
		return false;
	}

	State = {static_cast<uint32_t>(Word), static_cast<uint32_t>(Word >> 32)};
	return true;
}

static bool ReadNativeState(uintptr_t Progression,
	const FMasteryActivityBinding& Layout,
	uint32_t CharacterPairOffset,
	uint32_t Character,
	FEffectStates& States)
{
	if (!Progression)
	{
		return false;
	}

	const uintptr_t Status = FindNativeStatus(Progression, Layout, Character);
	uint64_t Identity = 0;
	return Status && gbfr::native::SafeReadUint64(Status + CharacterPairOffset, Identity) &&
		GetCharacter(Identity) == Character && ReadStatusEffects(Status, States) &&
		FindNativeStatus(Progression, Layout, Character) == Status;
}

static bool ReadOverviewSkills(uintptr_t Overview, std::bitset<MasterySlotLimit>& Active)
{
	for (const size_t Offset : OverviewSkillLists)
	{
		uint64_t First = 0;
		uint64_t Last = 0;

		if (!gbfr::native::SafeReadUint64(Overview + Offset, First) ||
			!gbfr::native::SafeReadUint64(Overview + Offset + sizeof(First), Last) || Last < First ||
			(Last - First) % sizeof(uint32_t) || Last - First > MasterySlotLimit * sizeof(uint32_t))
		{
			return false;
		}

		for (uintptr_t Next = First; Next < Last; Next += sizeof(uint32_t))
		{
			uint32_t Slot = 0;

			if (!ReadWord(Next, Slot) || Slot >= Active.size())
			{
				return false;
			}

			Active.set(Slot);
		}
	}

	return true;
}

static bool ReadStatusEffects(uintptr_t Status, FEffectStates& States)
{
	for (size_t Index = 0; Index < States.size(); ++Index)
	{
		if (!ReadEffectState(Status, Index, States[Index]))
		{
			return false;
		}
	}

	return true;
}

static bool ReadWord(uintptr_t Address, uint32_t& Value)
{
	__try
	{
		Value = *reinterpret_cast<const uint32_t*>(Address);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}
}

static uintptr_t ResolveGlobalReference(const gbfr::native::CodeSectionView& View, size_t Reference)
{
	uintptr_t Target = 0;

	if (!gbfr::native::DecodeRipTarget(
			gbfr::native::g_image_base, View.image_size, View.rva + Reference, 3, 7, Target) ||
		!gbfr::native::IsInWritableImageSection(Target, sizeof(uintptr_t)))
	{
		return 0;
	}

	return gbfr::native::g_image_base + Target;
}

static bool WriteWord(uintptr_t Address, uint32_t Value)
{
	__try
	{
		*reinterpret_cast<uint32_t*>(Address) = Value;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}
}
