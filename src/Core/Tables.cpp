#include "Tables.h"

#include <bit>
#include <cstring>
#include <map>

static constexpr std::array<FTableSchema, 5> TableSchemas{{
	{ETable::LimitBonus, "limit_bonus_param.tbl", 84, 52, 12, EStateFile::LimitBonus},
	{ETable::SigilStatus, "skill_status.tbl", 52, 40, 0, EStateFile::SigilEdits},
	{ETable::SkillboardActions, "skillboard_effect_action_parts.tbl", 136, 72, 32, EStateFile::Skillboard},
	{ETable::SkillboardGroup, "skillboard_group.tbl", 16, 0, 4, std::nullopt},
	{ETable::SkillboardUnlock, "skillboard_unlock.tbl", 32, 16, 0, std::nullopt},
}};

std::span<const FTableSchema> FTableSchema::Supported()
{
	return TableSchemas;
}

const FTableSchema& FTableSchema::Get(ETable Table)
{
	return TableSchemas.at(static_cast<size_t>(Table));
}

std::string FTableSchema::ArchivePath() const
{
	return "system/table/" + std::string(Name);
}

bool FTableSchema::IsValueField(size_t Offset) const
{
	return Editor && Offset >= ValueOffset && Offset < ValueOffset + 10 * sizeof(float);
}

static uint64_t EditIdentity(const FValue& Edit, EStateFile File);
static FValue NewEdit(uint64_t Identity, EStateFile File);

FValue FTableEdit::ExtractImported(const FTableSchema& Schema, const FValue& Delta)
{
	FValue Result = FValue::array();
	if (!Schema.Editor || Delta.is_null())
	{
		return Result;
	}

	std::map<uint64_t, FValue> Edits;
	for (const FValue& Row : Delta.at("changes"))
	{
		const uint64_t Key = Row.at("key").get<uint64_t>();
		for (const FValue& Word : Row.at("words"))
		{
			const size_t Offset = Word.at(0).get<size_t>();
			if (!Schema.IsValueField(Offset))
			{
				continue;
			}

			const float Value = std::bit_cast<float>(Word.at(2).get<uint32_t>());
			if (!std::isfinite(Value))
			{
				throw std::runtime_error("An imported table contains a non-finite parameter.");
			}

			const size_t Slot = (Offset - Schema.ValueOffset) / sizeof(float);
			std::map<uint64_t, FValue>::iterator Found = Edits.find(Key);
			if (Found == Edits.end())
			{
				Found = Edits.emplace(Key, NewEdit(Key, *Schema.Editor)).first;
			}

			FValue& Cell = Found->second["values"][Slot];
			if (!Cell.is_null() && Cell != Value)
			{
				throw std::runtime_error("Rows sharing an editor key have conflicting imported values.");
			}

			Cell = Value;
		}
	}

	for (std::pair<const uint64_t, FValue>& Edit : Edits)
	{
		Result.push_back(std::move(Edit.second));
	}

	return Result;
}

FValue FTableEdit::MergeImport(const FValue& Edits, const FValue& Previous, const FValue& Incoming, EStateFile File)
{
	FState::ValidateEdits(Edits, File);
	FValue Result = Edits;
	std::unordered_map<uint64_t, size_t> Index;
	for (size_t Position = 0; Position < Result.size(); ++Position)
	{
		Index[EditIdentity(Result[Position], File)] = Position;
	}

	for (const FValue& Old : Previous)
	{
		const std::unordered_map<uint64_t, size_t>::const_iterator Find = Index.find(EditIdentity(Old, File));
		if (Find == Index.end())
		{
			continue;
		}

		FValue& Values = Result[Find->second].at("values");
		const FValue& OldValues = Old.at("values");
		for (size_t Slot = 0; Slot < Values.size(); ++Slot)
		{
			if (!OldValues[Slot].is_null() && Values[Slot] == OldValues[Slot])
			{
				Values[Slot] = nullptr;
			}
		}
	}

	for (const FValue& Added : Incoming)
	{
		const uint64_t Key = EditIdentity(Added, File);
		const std::pair<std::unordered_map<uint64_t, size_t>::iterator, bool> Inserted = Index.emplace(Key, Result.size());
		if (Inserted.second)
		{
			Result.push_back(Added);
			continue;
		}

		FValue& Existing = Result[Inserted.first->second];
		if (File == EStateFile::SigilEdits)
		{
			Existing["enabled"] = true;
		}

		const FValue& NewValues = Added.at("values");
		for (size_t Slot = 0; Slot < NewValues.size(); ++Slot)
		{
			if (!NewValues[Slot].is_null())
			{
				Existing["values"][Slot] = NewValues[Slot];
			}
		}
	}

	return Result;
}

std::vector<FTableEdit> FTableEdit::Parse(const FValue& Edits, EStateFile File)
{
	FState::ValidateEdits(Edits, File);
	std::vector<FTableEdit> Result;
	Result.reserve(Edits.size());
	for (const FValue& Item : Edits)
	{
		if (!Item.value("enabled", true))
		{
			continue;
		}

		FTableEdit Edit;
		Edit.Key = FState::ParseHash(Item.at("key").get_ref<const std::string&>());
		if (File == EStateFile::SigilEdits)
		{
			Edit.Level = Item.at("level").get<uint32_t>();
		}

		const FValue& Slots = Item.at("values");
		for (size_t Index = 0; Index < Slots.size(); ++Index)
		{
			if (!Slots[Index].is_null())
			{
				Edit.Mask |= static_cast<uint16_t>(1u << Index);
				Edit.Values[Index] = Slots[Index].get<float>();
			}
		}

		if (Edit.Mask)
		{
			Result.push_back(Edit);
		}
	}

	return Result;
}

FTable::FTable(ETable Type, FBytes Data)
	: Schema(FTableSchema::Get(Type)), Data(std::move(Data))
{
	uint64_t Count = 0;
	if (this->Data.size() < sizeof(Count))
	{
		throw std::runtime_error(std::string(Schema.Name) + ": table header is missing.");
	}

	std::memcpy(&Count, this->Data.data(), sizeof(Count));
	const size_t Body = this->Data.size() - sizeof(Count);
	if (Count == 0 || Body % Schema.RowSize || Body / Schema.RowSize != Count)
	{
		throw std::runtime_error(std::string(Schema.Name) + ": row count or row size does not match.");
	}

	Rows = static_cast<size_t>(Count);
}

FValue FTable::Diff(const FTable& Changed) const
{
	if (Schema.Type != Changed.Schema.Type || Rows != Changed.Rows)
	{
		throw std::runtime_error(std::string(Schema.Name) + ": table shape differs from the installed game.");
	}

	FValue Changes = FValue::array();
	for (size_t Row = 0; Row < Rows; ++Row)
	{
		const uint64_t Key = RowKey(Row);
		if (Key != Changed.RowKey(Row))
		{
			throw std::runtime_error(std::string(Schema.Name) + ": row identity differs at " + std::to_string(Row + 1));
		}

		FValue Fields = FValue::array();
		for (size_t Offset = 0; Offset < Schema.RowSize; Offset += sizeof(uint32_t))
		{
			const uint32_t Before = ReadWord(Row, Offset);
			const uint32_t After = Changed.ReadWord(Row, Offset);
			if (Before != After)
			{
				Fields.push_back({Offset, Before, After});
			}
		}

		if (!Fields.empty())
		{
			Changes.push_back({{"row", Row}, {"key", Key}, {"words", std::move(Fields)}});
		}
	}

	return {{"rowCount", Rows}, {"changes", std::move(Changes)}};
}

void FTable::ApplyEdits(std::span<const FTableEdit> Edits)
{
	std::unordered_multimap<uint64_t, size_t> Index;
	Index.reserve(Rows);
	for (size_t Row = 0; Row < Rows; ++Row)
	{
		Index.emplace(RowKey(Row), Row);
	}

	for (const FTableEdit& Edit : Edits)
	{
		const uint64_t Key = Edit.Key | (static_cast<uint64_t>(Edit.Level) << 32);
		const std::pair<decltype(Index)::iterator, decltype(Index)::iterator> Matches = Index.equal_range(Key);
		for (decltype(Index)::iterator Match = Matches.first; Match != Matches.second; ++Match)
		{
			for (unsigned Slot = 0; Slot < Edit.Values.size(); ++Slot)
			{
				if (Edit.Mask & (1u << Slot))
				{
					WriteWord(Match->second, Schema.ValueOffset + Slot * sizeof(float), std::bit_cast<uint32_t>(Edit.Values[Slot]));
				}
			}
		}
	}
}

void FTable::ApplyImport(const FValue& Delta, bool ValuesAreEdits)
{
	if (Delta.at("rowCount").get<size_t>() != Rows)
	{
		throw std::runtime_error(std::string(Schema.Name) + ": imported rows target a different game table.");
	}

	for (const FValue& Change : Delta.at("changes"))
	{
		const size_t Row = Change.at("row").get<size_t>();
		if (Row >= Rows || Change.at("key").get<uint64_t>() != RowKey(Row))
		{
			throw std::runtime_error(std::string(Schema.Name) + ": imported row identity mismatch.");
		}

		for (const FValue& Word : Change.at("words"))
		{
			const size_t Offset = Word.at(0).get<size_t>();
			const uint32_t Old = Word.at(1).get<uint32_t>();
			const uint32_t New = Word.at(2).get<uint32_t>();
			if (Offset >= Schema.RowSize || Offset % sizeof(uint32_t) ||
				Offset == Schema.KeyOffset || (Schema.Type == ETable::SigilStatus && Offset == 48))
			{
				throw std::runtime_error(std::string(Schema.Name) + ": invalid imported field.");
			}

			const uint32_t Current = ReadWord(Row, Offset);
			if (Current != Old && Current != New)
			{
				throw std::runtime_error(std::string(Schema.Name) + ": the game changed an imported field.");
			}
		}
	}

	for (const FValue& Change : Delta.at("changes"))
	{
		const size_t Row = Change.at("row").get<size_t>();
		for (const FValue& Word : Change.at("words"))
		{
			const size_t Offset = Word.at(0).get<size_t>();
			const size_t Value = ValuesAreEdits && Schema.IsValueField(Offset) ? 1u : 2u;
			WriteWord(Row, Offset, Word.at(Value).get<uint32_t>());
		}
	}
}

float FTable::ReadValue(size_t Row, unsigned Value) const
{
	return std::bit_cast<float>(ReadWord(Row, Schema.ValueOffset + Value * sizeof(float)));
}

uint64_t FTable::RowKey(size_t Row) const
{
	uint64_t Result = ReadWord(Row, Schema.KeyOffset);
	if (Schema.Type == ETable::SigilStatus)
	{
		Result |= static_cast<uint64_t>(ReadWord(Row, 48)) << 32;
	}

	return Result;
}

uint32_t FTable::ReadWord(size_t Row, size_t Offset) const
{
	if (Row >= Rows || Offset > Schema.RowSize - sizeof(uint32_t))
	{
		throw std::out_of_range("Table word is out of range.");
	}

	uint32_t Word = 0;
	std::memcpy(&Word, Data.data() + sizeof(uint64_t) + Row * Schema.RowSize + Offset, sizeof(Word));
	return Word;
}

void FTable::WriteWord(size_t Row, size_t Offset, uint32_t Word)
{
	if (Row >= Rows || Offset > Schema.RowSize - sizeof(uint32_t))
	{
		throw std::out_of_range("Table word is out of range.");
	}

	std::memcpy(Data.data() + sizeof(uint64_t) + Row * Schema.RowSize + Offset, &Word, sizeof(Word));
}
static uint64_t EditIdentity(const FValue& Edit, EStateFile File)
{
	const uint32_t Level = File == EStateFile::SigilEdits ? Edit.at("level").get<uint32_t>() : 0;
	return FState::ParseHash(Edit.at("key").get_ref<const std::string&>()) | (static_cast<uint64_t>(Level) << 32);
}

static FValue NewEdit(uint64_t Identity, EStateFile File)
{
	FValue Edit = {{"key", FState::PrintHash(static_cast<uint32_t>(Identity))}, {"values", std::vector<FValue>(10)}};
	if (File == EStateFile::SigilEdits)
	{
		Edit["enabled"] = true;
		Edit["level"] = static_cast<uint32_t>(Identity >> 32);
	}

	return Edit;
}
