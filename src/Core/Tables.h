#pragma once

#include "State.h"

#include <array>
#include <optional>
#include <span>
#include <unordered_map>

enum class ETable
{
	LimitBonus,
	SigilStatus,
	SkillboardActions,
	SkillboardGroup,
	SkillboardUnlock,
};

struct FTableSchema
{
	ETable Type;
	std::string_view Name;
	size_t RowSize;
	size_t KeyOffset;
	size_t ValueOffset;
	std::optional<EStateFile> Editor;

	static std::span<const FTableSchema> Supported();
	static const FTableSchema& Get(ETable Table);

	std::string ArchivePath() const;
	bool IsValueField(size_t Offset) const;
};

struct FTableEdit
{
	uint32_t Key = 0;
	uint32_t Level = 0;
	uint16_t Mask = 0;
	std::array<float, 10> Values{};

	static FValue ExtractImported(const FTableSchema& Schema, const FValue& Delta);
	static FValue MergeImport(const FValue& Edits, const FValue& Previous, const FValue& Incoming, EStateFile File);

	static std::vector<FTableEdit> Parse(const FValue& Edits, EStateFile File);
};

class FTable final
{
public:
	FTable(ETable Type, FBytes Data);

	FValue Diff(const FTable& Changed) const;
	void ApplyEdits(std::span<const FTableEdit> Edits);
	void ApplyImport(const FValue& Delta, bool ValuesAreEdits = false);

	float ReadValue(size_t Row, unsigned Value) const;
	uint64_t RowKey(size_t Row) const;

	inline const FBytes& GetBytes() const { return Data; }
	inline size_t GetRows() const { return Rows; }
	inline const FTableSchema& GetSchema() const { return Schema; }

	uint32_t ReadWord(size_t Row, size_t Offset) const;
	void WriteWord(size_t Row, size_t Offset, uint32_t Word);

private:
	FTableSchema Schema;
	FBytes Data;
	size_t Rows = 0;
};
