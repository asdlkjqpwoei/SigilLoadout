#pragma once

#include "State.h"

#include <array>
#include <map>
#include <optional>
#include <unordered_map>

struct FMasteryEffectState
{
		uint32_t Effect = 0;
		uint32_t Flags = 0;
};

struct FMasteryEffect
{
		uint32_t Key = 0;
		uint32_t Mask = 0;

		const FMasteryEffectState* FindState(std::span<const FMasteryEffectState> States) const;
		bool IsActive(std::span<const FMasteryEffectState> States) const;
};

struct FMasteryRequirement
{
		uint32_t Group = 0;
		uint32_t Skills = 0;
};

struct FMasteryPhase
{
		std::optional<uint32_t> Slot;
		FMasteryEffect Effect;
		std::vector<FMasteryEffect> Skills;
		uint32_t Required = 0;

		bool HasRequiredSkills(std::span<const FMasteryEffectState> States) const;
};

struct FMasteryTree
{
		std::array<FMasteryPhase, 3> Phases;

		bool CanActivatePhase(size_t Stage, std::span<const FMasteryEffectState> States) const;
};

struct FMasterySkill
{
		uint32_t Index = 0;
		FMasteryEffect Effect;
};

struct FMasterySelection
{
		std::vector<FMasterySkill> Skills;
		std::vector<FMasteryTree> Trees;
};

using FMasterySkills = std::map<uint32_t, std::vector<FMasterySkill>>;
using FMasterySelections = std::unordered_map<uint32_t, FMasterySelection>;

struct FMasterySlot
{
		uint32_t Index = 0;
		bool Phase = false;
		uint32_t Group = 0;
		uint32_t Tree = 0;
		uint32_t Mask = 0;
};

class FMasteryCatalog final
{
	public:
		FMasteryCatalog(std::span<const uint8_t> LayoutTable, const FValue& Rules);

		static std::array<FMasteryRequirement, 3> ReadRequirements(const FValue& Rules);

		FMasterySelections Select(const FValue& Characters) const;

		std::optional<FMasterySlot> Find(uint32_t Character, uint32_t Effect) const;

		inline const FMasterySkills& GetSkills() const { return Skills; }

	private:
		FMasterySkills Skills;
		std::unordered_map<uint64_t, FMasterySlot> Slots;
		std::unordered_map<uint32_t, std::map<uint32_t, FMasteryTree>> Trees;
};

struct FMasteryBinding
{
		size_t ResolvePhases = 0;
		size_t ActivateSlot = 0;
		size_t DeactivateSlot = 0;
		size_t ActorPhaseCall = 0;
		size_t ActorReady = 0;
		size_t ActorTableReference = 0;
		uint32_t CharacterPairOffset = 0;
		uint32_t ActorPresetOffset = 0;

		static constexpr uint32_t ActorStatusOffset = 0x120;

		static std::optional<FMasteryBinding> Resolve(std::span<const uint8_t> Code);
};

struct FMasteryActivityBinding
{
		size_t Reference = 0;
		uint32_t SentinelOffset = 0;
		uint32_t BucketsOffset = 0;
		uint32_t MaskOffset = 0;

		static std::optional<FMasteryActivityBinding> Resolve(std::span<const uint8_t> Code);
};

struct FMasteryOverviewBinding
{
		size_t SortSkills = 0;
		size_t AppendSkill = 0;
		size_t PhaseCopyReady = 0;
		size_t PhaseViewReturn = 0;

		static std::optional<FMasteryOverviewBinding> Resolve(std::span<const uint8_t> Code);
};
