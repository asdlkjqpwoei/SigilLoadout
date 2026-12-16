#include "Mastery.h"

#include <algorithm>
#include <cstring>

static constexpr size_t LayoutRowSize = 140;
static constexpr size_t EffectOffset = 0x48;
static constexpr size_t TreeOffset = 0x50;
static constexpr size_t GroupOffset = 0x54;
static constexpr size_t CharacterOffset = 0x58;
static constexpr size_t FlagOffset = 0x5C;
static constexpr size_t SlotIndexOffset = 0x74;

static constexpr std::array<uint8_t, 32> PhaseEntry{0x41,
	0x56,
	0x56,
	0x57,
	0x55,
	0x53,
	0x48,
	0x83,
	0xEC,
	0x30,
	0x48,
	0x89,
	0xD6,
	0x48,
	0x89,
	0xCF,
	0x41,
	0xB6,
	0x01,
	0x48,
	0x8D,
	0x5C,
	0x24,
	0x28,
	0x31,
	0xED,
	0xEB,
	0x1E,
	0x0F,
	0x1F,
	0x40,
	0x00};
static constexpr std::array<size_t, 3> PhaseActivateCalls{0x75, 0xE4, 0x157};
static constexpr std::array<size_t, 3> PhaseDeactivateCalls{0x2B, 0x9B, 0x10B};
static constexpr std::array<uint8_t, 43> ActivateEntry{0x55,
	0x41,
	0x57,
	0x41,
	0x56,
	0x41,
	0x55,
	0x41,
	0x54,
	0x56,
	0x57,
	0x53,
	0x48,
	0x83,
	0xEC,
	0x58,
	0x48,
	0x8D,
	0x6C,
	0x24,
	0x50,
	0x48,
	0xC7,
	0x45,
	0x00,
	0xFE,
	0xFF,
	0xFF,
	0xFF,
	0x44,
	0x89,
	0xCB,
	0x45,
	0x89,
	0xC4,
	0x89,
	0xD6,
	0x49,
	0x89,
	0xCE,
	0x44,
	0x8B,
	0xB9};
static constexpr std::array<uint8_t, 12> AlternateCharacterCheck{
	0x41, 0x81, 0xFF, 0xB0, 0xE0, 0x7A, 0x88, 0x75, 0x07, 0x45, 0x8B, 0xBE};

static constexpr std::array<uint8_t, 7> ActorPhaseHead{0x4C, 0x89, 0xF9, 0x4C, 0x89, 0xF2, 0xE8};
static constexpr std::array<uint8_t, 21> DeactivateEntry{0x55,
	0x41,
	0x57,
	0x41,
	0x56,
	0x41,
	0x54,
	0x56,
	0x57,
	0x53,
	0x48,
	0x83,
	0xEC,
	0x50,
	0x48,
	0x8D,
	0x6C,
	0x24,
	0x50,
	0x48,
	0xC7};
static constexpr std::array<uint8_t, 16> ActorPhaseTail{
	0x48, 0x8B, 0x7D, 0x10, 0x8B, 0xB7, 0, 0, 0, 0, 0x81, 0xFE, 0xB0, 0xE0, 0x7A, 0x88};
static constexpr std::array<uint8_t, 3> ActorTableLoad{0x4C, 0x8B, 0x3D};
static constexpr std::array<uint8_t, 4> ActorReadyHead{0x4C, 0x89, 0xF9, 0xE8};
static constexpr std::array<uint8_t, 11> ActorReadyTail{0x4D, 0x8D, 0xB7, 0, 0, 0, 0, 0x4C, 0x89, 0xF1, 0xE8};
static constexpr std::array<uint8_t, 12> ActorRefreshEntry{
	0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53};
static constexpr std::array<uint8_t, 10> ProgressionReferenceHead{
	0x44, 0x8B, 0xB6, 0x0C, 0x05, 0x00, 0x00, 0x48, 0x8B, 0x3D};
static constexpr std::array<uint8_t, 18> ProgressionReferenceTail{
	0x48, 0x8D, 0x8F, 0, 0, 0, 0, 0x48, 0x8B, 0x87, 0, 0, 0, 0, 0x48, 0x8D, 0x55, 0xB0};
static constexpr std::array<uint8_t, 23> ProgressionMapLookup{
	0x8B, 0x97, 0, 0, 0, 0, 0x44, 0x21, 0xF2, 0x48, 0x8B, 0x87, 0, 0, 0, 0, 0x4C, 0x8B, 0x87, 0, 0, 0, 0};

struct FMasteryProgressionLayout
{
		uint32_t CurrentCharacterOffset;
		uint32_t StatusMapOffset;
};

static constexpr std::array<FMasteryProgressionLayout, 2> ProgressionLayouts{{{0x3230, 0xED738}, {0x3300, 0xEDA98}}};

static constexpr std::array<uint8_t, 10> OverviewSortEntry{0x8B, 0x8E, 0x0C, 0x05, 0x00, 0x00, 0x4C, 0x89, 0xEA, 0xE8};
static constexpr std::array<uint8_t, 21> OverviewAppendEntry{0x41,
	0x57,
	0x41,
	0x56,
	0x41,
	0x55,
	0x41,
	0x54,
	0x56,
	0x57,
	0x55,
	0x53,
	0x48,
	0x83,
	0xEC,
	0x38,
	0x89,
	0xD7,
	0x48,
	0x89,
	0xCE};
static constexpr std::array<uint8_t, 25> OverviewPhaseCallEntry{0xC6,
	0x44,
	0x24,
	0x20,
	0x00,
	0x48,
	0x89,
	0xD9,
	0x48,
	0x8B,
	0x95,
	0xD8,
	0x0C,
	0x00,
	0x00,
	0x45,
	0x89,
	0xE8,
	0x41,
	0xB9,
	0x01,
	0x00,
	0x00,
	0x00,
	0xE8};
static constexpr std::array<uint8_t, 27> OverviewPhaseViewEntry{0x55,
	0x41,
	0x57,
	0x41,
	0x56,
	0x41,
	0x55,
	0x41,
	0x54,
	0x56,
	0x57,
	0x53,
	0x48,
	0x81,
	0xEC,
	0x88,
	0x00,
	0x00,
	0x00,
	0x48,
	0x8D,
	0xAC,
	0x24,
	0x80,
	0x00,
	0x00,
	0x00};
static constexpr std::array<uint8_t, 16> OverviewCopyCallEntry{
	0x44, 0x89, 0x4D, 0xC0, 0x48, 0x8D, 0x8F, 0xF0, 0x00, 0x00, 0x00, 0x48, 0x89, 0x4D, 0xD8, 0xE8};
static constexpr std::array<std::array<uint8_t, 12>, 2> OverviewCopyDoneEntries{
	{{0x44, 0x89, 0xBF, 0x60, 0x5C, 0x00, 0x00, 0x89, 0x75, 0xC4, 0x89, 0xF0},
		{0x44, 0x89, 0xBF, 0x70, 0x5C, 0x00, 0x00, 0x89, 0x75, 0xC4, 0x89, 0xF0}}};
static constexpr std::array<uint32_t, 2> CharacterPairOffsets{0x59F0, 0x5A00};
static constexpr std::array<uint8_t, 20> OverviewStatusCopyEntry{0x55,
	0x56,
	0x57,
	0x53,
	0x48,
	0x83,
	0xEC,
	0x28,
	0x48,
	0x8D,
	0x6C,
	0x24,
	0x20,
	0x48,
	0xC7,
	0x45,
	0x00,
	0xFE,
	0xFF,
	0xFF};
static constexpr size_t OverviewCopyCallOffset = 0xDB;
static constexpr size_t OverviewAppendFromList = 0x0E;
static constexpr size_t OverviewAppendFromPreset = 0x275;
static constexpr size_t RelativeCallSize = 5;
static constexpr uint32_t ActorPresetDistance = 0x3C8;
static constexpr uint32_t ActorInventoryDistance = 0x20;

static bool CompareSkillIndex(const FMasterySkill& Left, const FMasterySkill& Right);
static std::optional<size_t> DecodeCall(std::span<const uint8_t> Code, size_t Offset);
static std::optional<size_t> FindUnique(std::span<const uint8_t> Code, std::span<const uint8_t> Signature);
static uint64_t MakeKey(uint32_t Character, uint32_t Effect);
static uint32_t ReadWord(const uint8_t* Row, size_t Offset);
static bool SameSkillIndex(const FMasterySkill& Left, const FMasterySkill& Right);
static bool StartsWith(std::span<const uint8_t> Code, size_t Offset, std::span<const uint8_t> Signature);

const FMasteryEffectState* FMasteryEffect::FindState(std::span<const FMasteryEffectState> States) const
{
	for (const FMasteryEffectState& State : States)
	{
		if (State.Effect == Key)
		{
			return &State;
		}
	}

	return nullptr;
}

bool FMasteryEffect::IsActive(std::span<const FMasteryEffectState> States) const
{
	const FMasteryEffectState* State = FindState(States);
	return State && (State->Flags & Mask) != 0;
}

bool FMasteryPhase::HasRequiredSkills(std::span<const FMasteryEffectState> States) const
{
	uint32_t Active = 0;

	for (const FMasteryEffect& Skill : Skills)
	{
		if (Skill.IsActive(States) && ++Active == Required)
		{
			return true;
		}
	}

	return false;
}

bool FMasteryTree::CanActivatePhase(size_t Stage, std::span<const FMasteryEffectState> States) const
{
	if (Stage >= Phases.size())
	{
		return false;
	}

	const FMasteryPhase& Phase = Phases[Stage];
	return Phase.Slot && (Stage == 0 || Phases[Stage - 1].Effect.IsActive(States)) && Phase.HasRequiredSkills(States);
}

FMasteryCatalog::FMasteryCatalog(std::span<const uint8_t> LayoutTable, const FValue& Rules)
{
	const std::array<FMasteryRequirement, 3> Requirements = ReadRequirements(Rules);
	const size_t Header = sizeof(uint64_t);
	uint64_t Rows = 0;

	if (LayoutTable.size() < Header)
	{
		throw std::runtime_error("The mastery layout table has no row count.");
	}

	std::memcpy(&Rows, LayoutTable.data(), Header);

	if (!Rows || (LayoutTable.size() - Header) % LayoutRowSize || (LayoutTable.size() - Header) / LayoutRowSize != Rows)
	{
		throw std::runtime_error("The mastery layout table has an unsupported row layout.");
	}

	Slots.reserve(static_cast<size_t>(Rows));

	for (size_t Index = 0; Index < Rows; ++Index)
	{
		const uint8_t* Row = LayoutTable.data() + Header + Index * LayoutRowSize;
		const uint32_t Character = ReadWord(Row, CharacterOffset);
		const uint32_t Effect = ReadWord(Row, EffectOffset);
		const uint32_t Slot = ReadWord(Row, SlotIndexOffset);

		if (!Character || !Effect || Slot > 999)
		{
			continue;
		}

		const uint32_t Tree = ReadWord(Row, TreeOffset);
		const uint32_t Group = ReadWord(Row, GroupOffset);
		const uint32_t Flag = ReadWord(Row, FlagOffset);
		const uint32_t Mask = Flag < 8 ? 1u << Flag : 0;
		const bool Phase = Slot < 300 && Slot % 100 < 10;
		const std::pair<std::unordered_map<uint64_t, FMasterySlot>::iterator, bool> Inserted =
			Slots.emplace(MakeKey(Character, Effect), FMasterySlot{Slot, Phase, Group, Tree, Mask});

		if (!Inserted.second)
		{
			if (Inserted.first->second.Index != Slot)
			{
				throw std::runtime_error("The mastery table binds an effect to more than one slot.");
			}

			continue;
		}

		const FMasteryEffect StatusEffect{Effect, Mask};

		if (!Phase && Mask)
		{
			Skills[Character].push_back({Slot, StatusEffect});
		}

		for (size_t Stage = 0; Stage < Requirements.size(); ++Stage)
		{
			if (Requirements[Stage].Group != Group || !Mask)
			{
				continue;
			}

			FMasteryPhase& Entry = Trees[Character][Tree].Phases[Stage];
			Entry.Required = Requirements[Stage].Skills;

			if (Phase)
			{
				if (Slot % 100 != Stage || Entry.Slot)
				{
					throw std::runtime_error("The layout has an unexpected mastery phase slot.");
				}

				Entry.Slot = Slot;
				Entry.Effect = StatusEffect;
			}
			else
			{
				Entry.Skills.push_back(StatusEffect);
			}

			break;
		}
	}
}

std::array<FMasteryRequirement, 3> FMasteryCatalog::ReadRequirements(const FValue& Rules)
{
	std::array<FMasteryRequirement, 3> Result{};

	if (!Rules.is_array() || Rules.size() != Result.size())
	{
		throw std::runtime_error("Expected three mastery phase requirements.");
	}

	for (size_t Stage = 0; Stage < Result.size(); ++Stage)
	{
		const FValue& Rule = Rules[Stage];
		const FValue& Count = Rule.at("skills");

		if (!Count.is_number_integer() || Count.get<int64_t>() <= 0 || Count.get<int64_t>() > 255)
		{
			throw std::runtime_error("Invalid mastery phase skill count.");
		}

		Result[Stage] = {FState::ParseHash(Rule.at("group").get_ref<const std::string&>()), Count.get<uint32_t>()};
	}

	return Result;
}

FMasterySelections FMasteryCatalog::Select(const FValue& Characters) const
{
	if (!Characters.is_object())
	{
		throw std::runtime_error("Expected an extra mastery character mapping.");
	}

	FMasterySelections Result;

	for (FValue::const_iterator Character = Characters.begin(); Character != Characters.end(); ++Character)
	{
		const uint32_t CharacterId = FState::ParseHash(Character.key());

		if (!Character.value().is_array() || Character.value().size() > 512)
		{
			throw std::runtime_error("Invalid mastery list for " + Character.key());
		}

		FMasterySelection Selection;

		for (const FValue& Key : Character.value())
		{
			const uint32_t Effect = FState::ParseHash(Key.get_ref<const std::string&>());
			const std::optional<FMasterySlot> Slot = Find(CharacterId, Effect);

			if (!Slot)
			{
				throw std::runtime_error(
					"The game has no mastery " + FState::PrintHash(Effect) + " for " + Character.key());
			}

			if (!Slot->Phase && Slot->Mask)
			{
				Selection.Skills.push_back({Slot->Index, {Effect, Slot->Mask}});
			}
		}

		if (Selection.Skills.empty())
		{
			continue;
		}

		std::sort(Selection.Skills.begin(), Selection.Skills.end(), CompareSkillIndex);
		Selection.Skills.erase(
			std::unique(Selection.Skills.begin(), Selection.Skills.end(), SameSkillIndex), Selection.Skills.end());
		const std::unordered_map<uint32_t, std::map<uint32_t, FMasteryTree>>::const_iterator CharacterTrees =
			Trees.find(CharacterId);

		if (CharacterTrees != Trees.end())
		{
			for (const std::pair<const uint32_t, FMasteryTree>& Tree : CharacterTrees->second)
			{
				Selection.Trees.push_back(Tree.second);
			}
		}

		Result.emplace(CharacterId, std::move(Selection));
	}

	return Result;
}

std::optional<FMasterySlot> FMasteryCatalog::Find(uint32_t Character, uint32_t Effect) const
{
	const std::unordered_map<uint64_t, FMasterySlot>::const_iterator Found = Slots.find(MakeKey(Character, Effect));

	if (Found == Slots.end())
	{
		return std::nullopt;
	}

	return Found->second;
}

std::optional<FMasteryBinding> FMasteryBinding::Resolve(std::span<const uint8_t> Code)
{
	const std::optional<size_t> Located = FindUnique(Code, PhaseEntry);

	if (!Located)
	{
		return std::nullopt;
	}

	const size_t Phase = *Located;
	const std::optional<size_t> Activate = DecodeCall(Code, Phase + PhaseActivateCalls[0]);
	const std::optional<size_t> Deactivate = DecodeCall(Code, Phase + PhaseDeactivateCalls[0]);

	if (!Activate || !StartsWith(Code, *Activate, ActivateEntry) || !Deactivate ||
		!StartsWith(Code, *Deactivate, DeactivateEntry))
	{
		return std::nullopt;
	}

	const size_t AlternateOffset = *Activate + ActivateEntry.size();
	const size_t BaseOffset = AlternateOffset + sizeof(uint32_t) + AlternateCharacterCheck.size();

	if (!StartsWith(Code, AlternateOffset + sizeof(uint32_t), AlternateCharacterCheck) || BaseOffset > Code.size() ||
		sizeof(uint32_t) > Code.size() - BaseOffset)
	{
		return std::nullopt;
	}

	const uint32_t CharacterPair = ReadWord(Code.data(), BaseOffset);

	if (std::find(CharacterPairOffsets.begin(), CharacterPairOffsets.end(), CharacterPair) ==
			CharacterPairOffsets.end() ||
		ReadWord(Code.data(), AlternateOffset) != CharacterPair + sizeof(uint32_t))
	{
		return std::nullopt;
	}

	for (const size_t Call : PhaseActivateCalls)
	{
		if (DecodeCall(Code, Phase + Call) != Activate)
		{
			return std::nullopt;
		}
	}

	for (const size_t Call : PhaseDeactivateCalls)
	{
		if (DecodeCall(Code, Phase + Call) != Deactivate)
		{
			return std::nullopt;
		}
	}

	std::array<uint8_t, ActorPhaseTail.size()> PhaseSignature = ActorPhaseTail;
	const uint32_t ActorCharacter = CharacterPair + FMasteryBinding::ActorStatusOffset + sizeof(uint32_t);
	std::memcpy(PhaseSignature.data() + 6, &ActorCharacter, sizeof(ActorCharacter));
	const std::optional<size_t> PhaseTail = FindUnique(Code, PhaseSignature);
	constexpr size_t TableLoadSize = 7;
	const size_t PhaseHeadSize = ActorPhaseHead.size() - 1 + RelativeCallSize + TableLoadSize;

	if (!PhaseTail || *PhaseTail < PhaseHeadSize || !StartsWith(Code, *PhaseTail - PhaseHeadSize, ActorPhaseHead))
	{
		return std::nullopt;
	}

	const size_t TableReference = *PhaseTail - TableLoadSize;
	const size_t ActorPhase = TableReference - RelativeCallSize;

	if (DecodeCall(Code, ActorPhase) != Phase || !StartsWith(Code, TableReference, ActorTableLoad))
	{
		return std::nullopt;
	}

	const std::span<const uint8_t> ActorCode =
		Code.subspan(*PhaseTail, std::min<size_t>(0x1000, Code.size() - *PhaseTail));
	const uint32_t ActorPreset = CharacterPair + ActorPresetDistance;
	const uint32_t ActorInventory = ActorPreset + ActorInventoryDistance;
	std::array<uint8_t, ActorReadyTail.size()> ReadySignature = ActorReadyTail;
	std::memcpy(ReadySignature.data() + 3, &ActorInventory, sizeof(ActorInventory));
	const std::optional<size_t> ReadyTail = FindUnique(ActorCode, ReadySignature);
	const size_t ReadyHeadSize = ActorReadyHead.size() - 1 + RelativeCallSize;

	if (!ReadyTail || *ReadyTail < ReadyHeadSize)
	{
		return std::nullopt;
	}

	const size_t Ready = *PhaseTail + *ReadyTail - ReadyHeadSize;
	const std::optional<size_t> Refresh = DecodeCall(Code, Ready + ActorReadyHead.size() - 1);

	if (!StartsWith(Code, Ready, ActorReadyHead) || !Refresh || !StartsWith(Code, *Refresh, ActorRefreshEntry))
	{
		return std::nullopt;
	}

	return FMasteryBinding{
		Phase, *Activate, *Deactivate, ActorPhase, Ready, TableReference, CharacterPair, ActorPreset};
}

std::optional<FMasteryActivityBinding> FMasteryActivityBinding::Resolve(std::span<const uint8_t> Code)
{
	const std::optional<size_t> Head = FindUnique(Code, ProgressionReferenceHead);

	if (!Head)
	{
		return std::nullopt;
	}

	for (const FMasteryProgressionLayout& Layout : ProgressionLayouts)
	{
		std::array<uint8_t, ProgressionReferenceTail.size()> Reference = ProgressionReferenceTail;
		std::memcpy(Reference.data() + 3, &Layout.CurrentCharacterOffset, sizeof(uint32_t));
		std::memcpy(Reference.data() + 10, &Layout.CurrentCharacterOffset, sizeof(uint32_t));

		const uint32_t Buckets = Layout.StatusMapOffset + 0x10;
		const uint32_t Mask = Layout.StatusMapOffset + 0x28;
		std::array<uint8_t, ProgressionMapLookup.size()> Map = ProgressionMapLookup;
		std::memcpy(Map.data() + 2, &Mask, sizeof(Mask));
		std::memcpy(Map.data() + 12, &Layout.StatusMapOffset, sizeof(uint32_t));
		std::memcpy(Map.data() + 19, &Buckets, sizeof(Buckets));

		if (StartsWith(Code, *Head + ProgressionReferenceHead.size() + sizeof(int32_t), Reference) &&
			StartsWith(Code, *Head + 0x2D, Map))
		{
			return FMasteryActivityBinding{*Head + 7, Layout.StatusMapOffset, Buckets, Mask};
		}
	}

	return std::nullopt;
}

std::optional<FMasteryOverviewBinding> FMasteryOverviewBinding::Resolve(std::span<const uint8_t> Code)
{
	const std::optional<size_t> Sort = FindUnique(Code, OverviewSortEntry);
	const std::optional<size_t> PhaseCall = FindUnique(Code, OverviewPhaseCallEntry);

	if (!Sort || !PhaseCall || *Sort < OverviewAppendFromPreset || *PhaseCall < *Sort || *PhaseCall - *Sort > 0x2000)
	{
		return std::nullopt;
	}

	const std::optional<size_t> Append = DecodeCall(Code, *Sort - OverviewAppendFromList);

	if (!Append || DecodeCall(Code, *Sort - OverviewAppendFromPreset) != Append ||
		!StartsWith(Code, *Append, OverviewAppendEntry))
	{
		return std::nullopt;
	}

	const size_t Call = *PhaseCall + OverviewPhaseCallEntry.size() - 1;
	const std::optional<size_t> PhaseView = DecodeCall(Code, Call);

	if (!PhaseView || !StartsWith(Code, *PhaseView, OverviewPhaseViewEntry) ||
		Code.size() - *PhaseView < OverviewCopyCallOffset ||
		!StartsWith(Code, *PhaseView + OverviewCopyCallOffset, OverviewCopyCallEntry))
	{
		return std::nullopt;
	}

	const size_t CopyCall = *PhaseView + OverviewCopyCallOffset + OverviewCopyCallEntry.size() - 1;
	const std::optional<size_t> CopyStatus = DecodeCall(Code, CopyCall);
	const size_t AfterCopy = CopyCall + RelativeCallSize;

	if (!CopyStatus || !StartsWith(Code, *CopyStatus, OverviewStatusCopyEntry) ||
		(!StartsWith(Code, AfterCopy, OverviewCopyDoneEntries[0]) &&
			!StartsWith(Code, AfterCopy, OverviewCopyDoneEntries[1])))
	{
		return std::nullopt;
	}

	return FMasteryOverviewBinding{*Sort, *Append, AfterCopy, Call + RelativeCallSize};
}

static bool CompareSkillIndex(const FMasterySkill& Left, const FMasterySkill& Right)
{
	return Left.Index < Right.Index;
}

static std::optional<size_t> DecodeCall(std::span<const uint8_t> Code, size_t Offset)
{
	constexpr size_t Length = 5;

	if (Offset >= Code.size() || Code.size() - Offset < Length || Code[Offset] != 0xE8)
	{
		return std::nullopt;
	}

	int32_t Displacement = 0;
	std::memcpy(&Displacement, Code.data() + Offset + 1, sizeof(Displacement));
	const int64_t Destination = static_cast<int64_t>(Offset + Length) + Displacement;

	if (Destination < 0 || static_cast<uint64_t>(Destination) >= Code.size())
	{
		return std::nullopt;
	}

	return static_cast<size_t>(Destination);
}

static std::optional<size_t> FindUnique(std::span<const uint8_t> Code, std::span<const uint8_t> Signature)
{
	const std::span<const uint8_t>::iterator Entry =
		std::search(Code.begin(), Code.end(), Signature.begin(), Signature.end());

	if (Entry == Code.end() || std::search(Entry + 1, Code.end(), Signature.begin(), Signature.end()) != Code.end())
	{
		return std::nullopt;
	}

	return static_cast<size_t>(Entry - Code.begin());
}

static uint64_t MakeKey(uint32_t Character, uint32_t Effect)
{
	return (static_cast<uint64_t>(Character) << 32) | Effect;
}

static uint32_t ReadWord(const uint8_t* Row, size_t Offset)
{
	uint32_t Result = 0;
	std::memcpy(&Result, Row + Offset, sizeof(Result));
	return Result;
}

static bool SameSkillIndex(const FMasterySkill& Left, const FMasterySkill& Right)
{
	return Left.Index == Right.Index;
}

static bool StartsWith(std::span<const uint8_t> Code, size_t Offset, std::span<const uint8_t> Signature)
{
	return Offset <= Code.size() && Signature.size() <= Code.size() - Offset &&
		std::equal(Signature.begin(), Signature.end(), Code.begin() + Offset);
}
