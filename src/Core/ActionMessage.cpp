#include "ActionMessage.h"

#include <algorithm>
#include <cctype>
#include <set>

std::string FActionMessage::ActionEntry(std::string_view Character)
{
	if (!CharacterCode(Character))
	{
		throw std::runtime_error("Invalid character code.");
	}

	const std::string Code(Character);
	return std::string(CharacterPrefix()) + Code + '/' + Code + "_action.msg";
}

std::string FActionMessage::ArchivePath(std::string Filename)
{
	for (char& Character : Filename)
	{
		Character = static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));
	}

	if (!Filename.ends_with(".msg"))
	{
		return {};
	}

	if (Filename.starts_with("pl") && Filename.size() == 17 && Filename.ends_with("_action.msg") &&
		Filename.find_first_not_of("0123456789abcdef", 2) == 6)
	{
		return ActionEntry(std::string_view(Filename).substr(0, 6));
	}

	return GlobalTableName(Filename);
}

bool FActionMessage::CharacterCode(std::string_view Code)
{
	return Code.size() == 6 &&
		Code.substr(0, 2).find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string_view::npos &&
		Code.find_first_not_of("0123456789abcdef", 2) == std::string_view::npos;
}

std::string FActionMessage::GlobalTableName(std::string_view Table)
{
	if (!Table.ends_with(".msg") || Table.find_first_of("/\\:") != std::string_view::npos ||
		Table.find("..") != std::string_view::npos)
	{
		throw std::runtime_error("Invalid global parameter table name.");
	}

	return std::string(GlobalsPrefix()) + std::string(Table);
}

std::string FActionMessage::ActionField(const FMessagePack& Table, size_t Field)
{
	const FMessageNode& Node = Table.GetNode(Field);

	if (Node.Type != EMessageType::Array)
	{
		return Table.Text(Field);
	}

	FValue Items = FValue::array();

	for (size_t Child = Field + 1; Child < Node.Next; Child = Table.GetNode(Child).Next)
	{
		Items.push_back(Table.Text(Child));
	}

	return Items.dump();
}

FActionMessageEdits FActionMessage::BuildCharacter(
	std::string_view Character, const FMessagePack& Original, const FValue& Edits, bool DropStale)
{
	const std::vector<FCharacterAction> Records = ReadActions(Original);
	const std::set<std::string, std::less<>> Columns =
		Records.empty() ? std::set<std::string, std::less<>>() : CharacterColumns(Original, Records.front().Node);
	const FActionChanges Changes = CharacterChanges(Character, Edits);
	FValue Kept = FValue::array();

	for (const FValue& Edit : Edits)
	{
		if (Edit.at("char").get_ref<const std::string&>() != Character && !Edit.at("value").is_null())
		{
			Kept.push_back(Edit);
		}
	}

	std::map<size_t, std::string> Replacements;

	for (const FActionChanges::value_type& Change : Changes)
	{
		const std::string& Id = Change.first.first;
		const std::string& Field = Change.first.second;

		if (!Columns.contains(Field))
		{
			continue;
		}

		const std::vector<FCharacterAction>::const_iterator Record =
			std::ranges::find(Records, Id, &FCharacterAction::Id);
		const std::optional<size_t> Node =
			Record == Records.end() ? std::nullopt : Original.FindKey(Record->Node, Field);

		if (!Node)
		{
			if (DropStale)
			{
				continue;
			}

			throw std::runtime_error("Unknown action field: " + Id + "." + Field);
		}

		if (!IsActionValue(Original, *Node))
		{
			continue;
		}

		if (ActionField(Original, *Node) != Change.second)
		{
			Replacements.emplace(*Node, Change.second);
			Kept.push_back({{"char", Character}, {"id", Id}, {"field", Field}, {"value", Change.second}});
		}
	}

	return {std::move(Kept), Replacements.empty() ? FBytes() : Original.ReplaceScalars(Replacements)};
}

FActionMessageEdits FActionMessage::BuildGlobal(std::string_view Table,
	const FMessagePack& Original,
	const FValue& Previous,
	FGlobalChanges Changes,
	bool DropStale)
{
	FValue Kept = FValue::array();

	for (const FValue& Edit : Previous)
	{
		if (Edit.at("table").get_ref<const std::string&>() != Table)
		{
			Kept.push_back(Edit);
		}
	}

	std::map<size_t, std::string> Replacements;

	for (const FMessageField& Field : Original.Fields())
	{
		const std::map<std::string, std::string, std::less<>>::iterator Change = Changes.find(Field.Path);

		if (Change == Changes.end())
		{
			continue;
		}

		if (IsGlobalValue(Original.GetNode(Field.Node).Type) && Change->second != Original.Text(Field.Node))
		{
			Replacements.emplace(Field.Node, Change->second);
			Kept.push_back({{"table", Table}, {"path", Field.Path}, {"value", Change->second}});
		}

		Changes.erase(Change);
	}

	if (!Changes.empty() && !DropStale)
	{
		throw std::runtime_error("Unknown global parameter field: " + Changes.begin()->first);
	}

	return {std::move(Kept), Replacements.empty() ? FBytes() : Original.ReplaceScalars(Replacements)};
}

FActionChanges FActionMessage::CharacterChanges(std::string_view Character, const FValue& Edits)
{
	FActionChanges Result;

	for (const FValue& Edit : Edits)
	{
		if (Edit.at("char").get_ref<const std::string&>() == Character && !Edit.at("value").is_null())
		{
			Result[{Edit.at("id").get<std::string>(), Edit.at("field").get<std::string>()}] =
				Edit.at("value").get<std::string>();
		}
	}

	return Result;
}

std::set<std::string, std::less<>> FActionMessage::CharacterColumns(const FMessagePack& Table, size_t FirstRecord)
{
	std::set<std::string, std::less<>> Columns;

	for (size_t Key = FirstRecord + 1; Key < Table.GetNode(FirstRecord).Next;)
	{
		const size_t Value = Table.GetNode(Key).Next;
		std::string Name = Table.Text(Key);

		if (Name != "id_" && Name != "actionName_" && Name != "abilityTag_")
		{
			Columns.emplace(std::move(Name));
		}

		Key = Table.GetNode(Value).Next;
	}

	return Columns;
}

FGlobalChanges FActionMessage::GlobalEdits(std::string_view Table, const FValue& Edits)
{
	FGlobalChanges Result;

	for (const FValue& Edit : Edits)
	{
		if (Edit.at("table").get_ref<const std::string&>() == Table && !Edit.at("value").is_null())
		{
			Result[Edit.at("path").get<std::string>()] = Edit.at("value").get<std::string>();
		}
	}

	return Result;
}

bool FActionMessage::IsActionValue(const FMessagePack& Table, size_t Node)
{
	const FMessageNode& Value = Table.GetNode(Node);

	if (Value.Type != EMessageType::Array)
	{
		return IsGlobalValue(Value.Type);
	}

	for (size_t Item = Node + 1; Item < Value.Next; Item = Table.GetNode(Item).Next)
	{
		if (Table.GetNode(Item).Type != EMessageType::String)
		{
			return false;
		}
	}

	return true;
}

bool FActionMessage::IsGlobalValue(EMessageType Type)
{
	return Type == EMessageType::Boolean || Type == EMessageType::String;
}

std::vector<FCharacterAction> FActionMessage::ReadActions(const FMessagePack& Table)
{
	const FMessageNode& Root = Table.GetNode(0);

	if (Root.Type != EMessageType::Map)
	{
		throw std::runtime_error("The root of the action table must be a map.");
	}

	std::vector<FCharacterAction> Result;
	std::set<std::string, std::less<>> Seen;

	for (size_t Key = 1; Key < Root.Next;)
	{
		const size_t Record = Table.GetNode(Key).Next;

		if (const std::optional<size_t> Field = Table.FindKey(Record, "id_"))
		{
			std::string Id = Table.Text(*Field);

			if (Seen.insert(Id).second)
			{
				Result.push_back({std::move(Id), Record});
			}
		}

		Key = Table.GetNode(Record).Next;
	}

	return Result;
}
