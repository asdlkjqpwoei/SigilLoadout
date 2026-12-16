#pragma once

#include "Mastery.h"
#include "safetyhook.hpp"

#include <atomic>
#include <memory>
#include <mutex>

struct FAppliedActorMasteries
{
		uintptr_t Status = 0;
		uint32_t Character = 0;
		std::shared_ptr<const FMasterySelections> Source;
		std::vector<FMasterySkill> Skills;
};

class FMasteryRuntime final
{
	public:
		static FMasteryRuntime& Get();

		void Clear();
		void Configure(FMasterySelections NewSelections);
		void Prepare();
		FValue ReadNativeMasteries(const FMasteryCatalog& Catalog) const;

	protected:
		size_t ActivateMissingSkills(
			void* Status, std::span<const FMasterySkill> Skills, std::vector<FMasterySkill>* Applied) const;
		void AppendOverviewSkills(uintptr_t Overview);
		void ApplyVariantPhases(void* Status, std::span<const FMasteryTree> Trees) const;
		void Install();
		void InstallOverview(std::span<const uint8_t> Code);
		void ProjectOverviewPhases(const safetyhook::Context& Context) const;
		bool RemoveExtraSkills(void* Status,
			uint32_t Character,
			std::span<const FMasterySkill> Selected,
			std::vector<FMasterySkill>& Applied) const;
		bool Resolve(void* Tables, void* Status, bool ResolveWithoutChanges, bool InheritApplied);

		void RememberApplied(FAppliedActorMasteries Applied);
		FAppliedActorMasteries TakeApplied(uintptr_t Status, uint32_t Character, bool InheritApplied);

		static void OnActorPhases(safetyhook::Context& Context);
		static void OnActorReady(safetyhook::Context& Context);
		static void OnOverviewPhases(safetyhook::Context& Context);
		static void OnOverviewSkills(safetyhook::Context& Context);

	private:
		using FPhaseFunction = void(__fastcall*)(void* Tables, void* Status);
		using FActivateFunction = void(__fastcall*)(void* Status, uint32_t Group, uint32_t Index, uint32_t Initial);
		using FDeactivateFunction = void(__fastcall*)(void* Status, uint32_t Group, uint32_t Index);
		using FAppendOverviewSkill = void(__fastcall*)(void* Overview, uint32_t Slot);
		SafetyHookMid ActorPhasesHook;
		SafetyHookMid ActorReadyHook;
		SafetyHookMid OverviewPhasesHook;
		SafetyHookMid OverviewSkillsHook;
		FPhaseFunction ResolvePhases = nullptr;
		FAppendOverviewSkill AppendOverviewSkill = nullptr;
		uintptr_t OverviewPhaseViewReturn = 0;
		uintptr_t ActorPhaseReturn = 0;
		uintptr_t ActorTablesAddress = 0;
		uintptr_t ProgressionAddress = 0;
		FMasteryBinding ActorLayout;
		FMasteryActivityBinding ActivityLayout;
		FActivateFunction Activate = nullptr;
		FDeactivateFunction Deactivate = nullptr;
		std::atomic<std::shared_ptr<const FMasterySelections>> Selections;
		std::mutex AppliedLock;
		std::vector<FAppliedActorMasteries> AppliedActors;
		std::atomic_bool HasAppliedActors = false;
		std::atomic_bool Reported = false;
		std::atomic_bool OverviewReported = false;
};
