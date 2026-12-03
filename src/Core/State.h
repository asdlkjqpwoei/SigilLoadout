#pragma once

#include "Files.h"

enum class EStateFile
{
	Loadout,
	SigilEdits,
	LimitBonus,
	Skillboard,
	Settings,
	Imports,
	ExtraMasteries,
};

struct FLoadoutSlot
{
	uint32_t Gem = 0;
	uint32_t MainSkill = 0;
	int MainLevel = 0;
	uint32_t SubSkill = 0;
	int SubLevel = 0;
};

struct FExclusiveToggle
{
	uint32_t Character = 0;
	uint32_t Skill = 0;
};

struct FLoadout
{
	std::vector<FLoadoutSlot> Slots;
	std::vector<FExclusiveToggle> DisabledExclusives;
};

class FState final
{
public:
	explicit FState(FPath Directory = DefaultDirectory(), FPath Legacy = LegacyDirectory());

	static FPath DefaultDirectory();
	static FPath LegacyDirectory();
	static uint32_t ParseHash(std::string_view Key);
	static std::string PrintHash(uint32_t Key);

	static FValue Default(EStateFile File);
	static FLoadout ParseLoadout(const FValue& Payload);
	static void ValidateEdits(const FValue& Edits, EStateFile File);

	FValue Read(EStateFile File) const;
	FValue ReadEdits(EStateFile File, const FValue& Workspace) const;
	void Write(EStateFile File, const FValue& NewState) const;
	void WriteEdits(EStateFile File, const FValue& Edits, FValue& Workspace) const;

	FPath ExistingPath(EStateFile File) const;
	FPath Path(EStateFile File) const;

	inline const FPath& GetDirectory() const { return Directory; }

private:
	FPath Directory;
	FPath Legacy;
};
