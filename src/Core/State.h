#pragma once

#include "Files.h"

enum class EStateFile
{
	Loadout,
	SigilEdits,
	LimitBonus,
	Skillboard,
	LegacyImports,
	ExtraMasteries,
	ActionEdits,
	ActionSettings,
	GameSettings,
	GlobalParamEdits,
	TrackEdits,
	Count,
};

struct FLoadoutSlot
{
		uint32_t Gem = 0;
		uint32_t MainSkill = 0;
		int MainLevel = 0;
		uint32_t SubSkill = 0;
		int SubLevel = 0;

		bool operator==(const FLoadoutSlot&) const = default;
};

struct FExclusiveToggle
{
		uint32_t Character = 0;
		uint32_t Skill = 0;

		bool operator==(const FExclusiveToggle&) const = default;
};

struct FLoadout
{
		std::vector<FLoadoutSlot> Slots;
		std::vector<FExclusiveToggle> DisabledExclusives;

		bool operator==(const FLoadout&) const = default;
};

class FState final
{
	public:
		explicit FState(FPath Directory);

		static std::string_view FileStem(EStateFile File);

		static FValue Default(EStateFile File);
		static uint32_t ParseHash(std::string_view Key);
		static FLoadout ParseLoadout(const FValue& Payload);
		static std::string PrintHash(uint32_t Key);
		static void ValidateEdits(const FValue& Edits, EStateFile File);

		void MigrateImports(const FPath& Assets) const;
		FValue Read(EStateFile File) const;
		FValue ReadEdits(EStateFile File) const;
		void Write(EStateFile File, const FValue& NewState) const;

		FPath ExistingPath(EStateFile File) const;
		FPath Path(EStateFile File) const;

		inline const FPath& GetDirectory() const { return Directory; }

	private:
		FPath Directory;
};
