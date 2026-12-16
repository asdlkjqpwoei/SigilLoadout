#pragma once

#include "State.h"

#include <array>
#include <set>
#include <span>
#include <unordered_map>

enum class ETable
{
	LimitBonus,
	SigilStatus,
	SkillboardActions,
	Count,
};

using FTableEditKeys = std::set<uint32_t>;

struct FTableSchema
{
		ETable Type;
		std::string_view Name;
		size_t RowSize;
		size_t KeyOffset;
		size_t ValueOffset;
		EStateFile Editor;
		std::string_view Catalog;

		static const FTableSchema& ForEditor(EStateFile File);
		static const FTableSchema& Get(ETable Table);
		static std::span<const FTableSchema> Supported();

		std::string ArchivePath() const;
		bool IsEditableKey(uint64_t Key, const FTableEditKeys& Keys) const;
		bool IsValueField(size_t Offset) const;
};

struct FTableEdit
{
		uint32_t Key = 0;
		uint32_t Level = 0;
		uint16_t Mask = 0;
		std::array<float, 10> Values{};

		static FValue ExtractImported(const FTableSchema& Schema, const FValue& Delta);
		static FValue FilterEdits(const FTableSchema& Schema, const FValue& Edits, const FTableEditKeys& Keys);
		static FValue FilterImport(const FTableSchema& Schema, const FValue& Delta, const FTableEditKeys& Keys);
		static FTableEditKeys LoadKeys(const FTableSchema& Schema, const FPath& Assets);
		static FValue MergeImport(const FValue& Edits, const FValue& Previous, const FValue& Incoming, EStateFile File);
		static bool MigrateLegacy(
			const FTableSchema& Schema, FValue& Document, const FValue& Workspace, const FTableEditKeys& Keys);

		static std::vector<FTableEdit> Parse(const FValue& Edits, EStateFile File);
};

class FTable final
{
	public:
		FTable(ETable Type, FBytes Data);

		void ApplyEdits(std::span<const FTableEdit> Edits);
		std::vector<FTableEdit> ChangedValuesFrom(
			const FTable& Previous, std::span<const FTableEdit> Pending = {}) const;
		FValue Diff(const FTable& Changed) const;

		float ReadValue(size_t Row, unsigned Value) const;
		uint32_t ReadWord(size_t Row, size_t Offset) const;
		uint64_t RowKey(size_t Row) const;
		void WriteWord(size_t Row, size_t Offset, uint32_t Word);

		inline const FBytes& GetBytes() const { return Data; }

		inline size_t GetRows() const { return Rows; }

		inline const FTableSchema& GetSchema() const { return Schema; }

	private:
		FTableSchema Schema;
		FBytes Data;
		size_t Rows = 0;
};
