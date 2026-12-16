#include "Tables.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <unordered_set>

static constexpr std::array<FTableSchema, static_cast<size_t>(ETable::Count)> TableSchemas{{
	{ETable::LimitBonus, "limit_bonus_param.tbl", 84, 52, 12, EStateFile::LimitBonus, "limit_bonus"},
	{ETable::SigilStatus, "skill_status.tbl", 52, 40, 0, EStateFile::SigilEdits, {}},
	{ETable::SkillboardActions,
		"skillboard_effect_action_parts.tbl",
		136,
		72,
		32,
		EStateFile::Skillboard,
		"skillboard"},
}};

const FTableSchema& FTableSchema::ForEditor(EStateFile File)
{
	for (const FTableSchema& Schema : TableSchemas)
	{
		if (Schema.Editor == File)
		{
			return Schema;
		}
	}

	throw std::logic_error("Unknown table editor.");
}

const FTableSchema& FTableSchema::Get(ETable Table)
{
	return TableSchemas.at(static_cast<size_t>(Table));
}

std::span<const FTableSchema> FTableSchema::Supported()
{
	return TableSchemas;
}

std::string FTableSchema::ArchivePath() const
{
	return "system/table/" + std::string(Name);
}

bool FTableSchema::IsEditableKey(uint64_t Key, const FTableEditKeys& Keys) const
{
	// The sigil editor shows imported keys and levels even when its text catalog has no label.
	const uint32_t Hash = static_cast<uint32_t>(Key);
	return Hash != 0 && (Type == ETable::SigilStatus || Keys.contains(Hash));
}

bool FTableSchema::IsValueField(size_t Offset) const
{
	const size_t Slots = Type == ETable::LimitBonus ? 1 : 10;
	return Offset % sizeof(float) == 0 && Offset >= ValueOffset && Offset < ValueOffset + Slots * sizeof(float);
}

static uint64_t EditIdentity(const FValue& Edit, EStateFile File);
static bool KeepCharacter(
	const FValue& Character, std::vector<std::string> Keys, std::set<std::vector<std::string>>& Seen);
static FTableEditKeys LimitBonusKeys(const FValue& Characters, const FValue& Locales);
static FValue NewEdit(uint64_t Identity, EStateFile File);
static FTableEditKeys SkillboardKeys(const FValue& Characters);

FValue FTableEdit::ExtractImported(const FTableSchema& Schema, const FValue& Delta)
{
	FValue Result = FValue::array();

	if (Delta.is_null())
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
				Found = Edits.emplace(Key, NewEdit(Key, Schema.Editor)).first;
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

FValue FTableEdit::FilterEdits(const FTableSchema& Schema, const FValue& Edits, const FTableEditKeys& Keys)
{
	FState::ValidateEdits(Edits, Schema.Editor);
	FValue Result = FValue::array();

	for (const FValue& Edit : Edits)
	{
		if (!Schema.IsEditableKey(EditIdentity(Edit, Schema.Editor), Keys))
		{
			continue;
		}

		FValue Kept = Edit;
		FValue& Values = Kept.at("values");

		if (Schema.Type == ETable::LimitBonus && Values.size() > 1)
		{
			Values.erase(Values.begin() + 1, Values.end());
		}

		Result.push_back(std::move(Kept));
	}

	return Result;
}

FValue FTableEdit::FilterImport(const FTableSchema& Schema, const FValue& Delta, const FTableEditKeys& Keys)
{
	if (Delta.is_null())
	{
		return nullptr;
	}

	FValue Changes = FValue::array();

	for (const FValue& Row : Delta.at("changes"))
	{
		const uint64_t Key = Row.at("key").get<uint64_t>();

		if (!Schema.IsEditableKey(Key, Keys))
		{
			continue;
		}

		FValue Words = FValue::array();

		for (const FValue& Word : Row.at("words"))
		{
			if (Schema.IsValueField(Word.at(0).get<size_t>()) &&
				std::isfinite(std::bit_cast<float>(Word.at(2).get<uint32_t>())))
			{
				Words.push_back(Word);
			}
		}

		if (!Words.empty())
		{
			Changes.push_back({{"row", Row.at("row")}, {"key", Key}, {"words", std::move(Words)}});
		}
	}

	return {{"rowCount", Delta.at("rowCount")}, {"changes", std::move(Changes)}};
}

FTableEditKeys FTableEdit::LoadKeys(const FTableSchema& Schema, const FPath& Assets)
{
	if (Schema.Catalog.empty())
	{
		return {};
	}

	const FValue Catalog = FFiles::ReadDocument(Assets / FFiles::FromUtf8(std::string(Schema.Catalog) + ".yaml"));

	if (Schema.Type == ETable::LimitBonus)
	{
		return LimitBonusKeys(Catalog.at("characters"), FFiles::ReadDocument(Assets / "limit_bonus.lang.yaml"));
	}

	return SkillboardKeys(Catalog);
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

		for (size_t Slot = 0; Slot < std::min(Values.size(), OldValues.size()); ++Slot)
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
		const std::pair<std::unordered_map<uint64_t, size_t>::iterator, bool> Inserted =
			Index.emplace(Key, Result.size());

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

bool FTableEdit::MigrateLegacy(
	const FTableSchema& Schema, FValue& Document, const FValue& Workspace, const FTableEditKeys& Keys)
{
	if (Document.contains("last_import") || Workspace.empty())
	{
		return false;
	}

	const std::string_view Key = FState::FileStem(Schema.Editor);
	const FValue::const_iterator Editors = Workspace.find("edits");
	const FValue::const_iterator Tables = Workspace.find("tables");
	const bool HasEdits = Editors != Workspace.end() && Editors->contains(Key);
	const bool HasTable = Tables != Workspace.end() && Tables->contains(Schema.Name);

	if (!HasEdits && !HasTable)
	{
		return false;
	}

	FValue Imported =
		HasTable ? ExtractImported(Schema, FilterImport(Schema, Tables->at(Schema.Name), Keys)) : FValue::array();
	const FValue& Saved = HasEdits ? Editors->at(Key) : Document.at("edits");
	FValue Edits = Saved.is_null() ? FValue::array() : FilterEdits(Schema, Saved, Keys);

	if (!HasEdits)
	{
		Edits = MergeImport(Edits, FValue::array(), Imported, Schema.Editor);
	}

	Document["edits"] = std::move(Edits);
	Document["last_import"] = std::move(Imported);
	return true;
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

FTable::FTable(ETable Type, FBytes Data) : Schema(FTableSchema::Get(Type)), Data(std::move(Data))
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
				const size_t Offset = Schema.ValueOffset + Slot * sizeof(float);

				if ((Edit.Mask & (1u << Slot)) && Schema.IsValueField(Offset))
				{
					WriteWord(Match->second, Offset, std::bit_cast<uint32_t>(Edit.Values[Slot]));
				}
			}
		}
	}
}

std::vector<FTableEdit> FTable::ChangedValuesFrom(const FTable& Previous, std::span<const FTableEdit> Pending) const
{
	if (Schema.Type != Previous.Schema.Type || Rows != Previous.Rows)
	{
		throw std::runtime_error(std::string(Schema.Name) + ": live edits require matching table layouts.");
	}

	std::unordered_map<uint64_t, uint16_t> PendingMasks;

	for (const FTableEdit& Edit : Pending)
	{
		const uint64_t Key = Edit.Key | (static_cast<uint64_t>(Edit.Level) << 32);
		PendingMasks[Key] |= Edit.Mask;
	}

	std::unordered_set<uint64_t> Seen;
	Seen.reserve(Rows);
	std::vector<FTableEdit> Result;

	for (size_t Row = 0; Row < Rows; ++Row)
	{
		const uint64_t Key = RowKey(Row);

		if (Key != Previous.RowKey(Row))
		{
			throw std::runtime_error(std::string(Schema.Name) + ": live edit row identity changed.");
		}

		if (!Seen.insert(Key).second)
		{
			continue;
		}

		FTableEdit Edit;
		Edit.Key = static_cast<uint32_t>(Key);
		Edit.Level = static_cast<uint32_t>(Key >> 32);
		const std::unordered_map<uint64_t, uint16_t>::const_iterator Found = PendingMasks.find(Key);
		const uint16_t Mask = Found == PendingMasks.end() ? 0 : Found->second;

		for (size_t Slot = 0; Slot < Edit.Values.size(); ++Slot)
		{
			const size_t Offset = Schema.ValueOffset + Slot * sizeof(float);

			if (!Schema.IsValueField(Offset))
			{
				break;
			}

			const uint32_t Value = ReadWord(Row, Offset);
			const uint16_t Bit = static_cast<uint16_t>(1u << Slot);

			if ((Mask & Bit) || Value != Previous.ReadWord(Row, Offset))
			{
				Edit.Mask |= Bit;
				Edit.Values[Slot] = std::bit_cast<float>(Value);
			}
		}

		if (Edit.Mask)
		{
			Result.push_back(Edit);
		}
	}

	return Result;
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

float FTable::ReadValue(size_t Row, unsigned Value) const
{
	return std::bit_cast<float>(ReadWord(Row, Schema.ValueOffset + Value * sizeof(float)));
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

uint64_t FTable::RowKey(size_t Row) const
{
	uint64_t Result = ReadWord(Row, Schema.KeyOffset);

	if (Schema.Type == ETable::SigilStatus)
	{
		Result |= static_cast<uint64_t>(ReadWord(Row, 48)) << 32;
	}

	return Result;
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

static bool KeepCharacter(
	const FValue& Character, std::vector<std::string> Keys, std::set<std::vector<std::string>>& Seen)
{
	std::ranges::sort(Keys);
	const std::string& Id = Character.at("id").get_ref<const std::string&>();
	return Seen.emplace(std::move(Keys)).second || Id == "PL0000" || Id == "PL0100";
}

static FTableEditKeys LimitBonusKeys(const FValue& Characters, const FValue& Locales)
{
	std::set<std::vector<std::string>> Seen;
	FTableEditKeys Keys;
	const FValue Empty = FValue::object();

	for (const FValue& Character : Characters)
	{
		const FValue& Bonuses = Character.at("bonuses");
		std::vector<std::string> Params;

		for (const FValue& Bonus : Bonuses)
		{
			for (const FValue& Param : Bonus.at("params"))
			{
				Params.push_back(Param.at("key").get<std::string>());
			}
		}

		if (!KeepCharacter(Character, std::move(Params), Seen))
		{
			continue;
		}

		for (const char* Language : {"zh", "en", "ja", "ko"})
		{
			const FValue::const_iterator Locale = Locales.find(Language);
			const FValue& Names = Locale == Locales.end() ? Empty : Locale->at("bonuses");
			std::set<std::string, std::less<>> Visible;

			for (const FValue& Bonus : Bonuses)
			{
				const std::string& Key = Bonus.at("key").get_ref<const std::string&>();

				if (!Visible.insert(Names.value(Key, Key)).second)
				{
					continue;
				}

				const FValue& Values = Bonus.at("params");

				for (size_t Slot = 0; Slot < (std::min)(Values.size(), size_t{3}); ++Slot)
				{
					Keys.insert(FState::ParseHash(Values[Slot].at("key").get_ref<const std::string&>()));
				}
			}
		}
	}

	return Keys;
}

static FValue NewEdit(uint64_t Identity, EStateFile File)
{
	const size_t Slots = File == EStateFile::LimitBonus ? 1 : 10;
	FValue Edit = {{"key", FState::PrintHash(static_cast<uint32_t>(Identity))}, {"values", std::vector<FValue>(Slots)}};

	if (File == EStateFile::SigilEdits)
	{
		Edit["enabled"] = true;
		Edit["level"] = static_cast<uint32_t>(Identity >> 32);
	}

	return Edit;
}

static FTableEditKeys SkillboardKeys(const FValue& Characters)
{
	std::set<std::vector<std::string>> Seen;
	FTableEditKeys Keys;

	for (const FValue& Character : Characters)
	{
		std::vector<const FValue*> Rows;

		for (const FValue& Type : Character.at("types"))
		{
			for (const FValue& Row : Type.at("rows"))
			{
				Rows.push_back(&Row);
			}

			for (const FValue& Tier : Type.at("skills"))
			{
				for (const FValue& Row : Tier.at("rows"))
				{
					Rows.push_back(&Row);
				}
			}
		}

		std::vector<std::string> Params;

		for (const FValue* Row : Rows)
		{
			Params.push_back(Row->at("key").get<std::string>());
		}

		if (!KeepCharacter(Character, std::move(Params), Seen))
		{
			continue;
		}

		for (const FValue* Row : Rows)
		{
			Keys.insert(FState::ParseHash(Row->at("key").get_ref<const std::string&>()));

			if (const FValue::const_iterator More = Row->find("more"); More != Row->end())
			{
				for (const FValue& Param : *More)
				{
					Keys.insert(FState::ParseHash(Param.at("key").get_ref<const std::string&>()));
				}
			}
		}
	}

	return Keys;
}
