#pragma once

#include "MessagePack.h"

#include <set>

struct FCharacterAction
{
		std::string Id;
		size_t Node;
};

using FActionChanges = std::map<std::pair<std::string, std::string>, std::string>;
using FGlobalChanges = std::map<std::string, std::string, std::less<>>;

struct FActionMessageEdits
{
		FValue Edits;
		FBytes Output;
};

class FActionMessage final
{
	public:
		static std::string ActionEntry(std::string_view Character);
		static std::string ArchivePath(std::string Filename);
		static bool CharacterCode(std::string_view Code);
		static std::string GlobalTableName(std::string_view Table);

		static std::string ActionField(const FMessagePack& Table, size_t Field);
		static FActionMessageEdits BuildCharacter(
			std::string_view Character, const FMessagePack& Original, const FValue& Edits, bool DropStale);
		static FActionMessageEdits BuildGlobal(std::string_view Table,
			const FMessagePack& Original,
			const FValue& Previous,
			FGlobalChanges Changes,
			bool DropStale);
		static FActionChanges CharacterChanges(std::string_view Character, const FValue& Edits);
		static std::set<std::string, std::less<>> CharacterColumns(const FMessagePack& Table, size_t FirstRecord);
		static FGlobalChanges GlobalEdits(std::string_view Table, const FValue& Edits);
		static bool IsActionValue(const FMessagePack& Table, size_t Node);
		static bool IsGlobalValue(EMessageType Type);
		static std::vector<FCharacterAction> ReadActions(const FMessagePack& Table);

		static constexpr std::string_view CharacterPrefix() { return "system/player/data/"; }

		static constexpr std::string_view GlobalsPrefix() { return "system/player/"; }
};
