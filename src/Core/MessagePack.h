#pragma once

#include "Files.h"

#include <map>
#include <optional>

enum class EMessageType : uint8_t
{
	Array,
	Binary,
	Boolean,
	Extension,
	Float,
	Map,
	Nil,
	Signed,
	String,
	Unsigned,
};

struct FMessageNode
{
		EMessageType Type;
		uint8_t Tag;
		size_t Start;
		size_t Payload;
		size_t Length;
		// The first node after this subtree in the original ordering.
		size_t Next;
		size_t End;
};

struct FMessageField
{
		std::string Path;
		size_t Node;
};

class FMessagePack final
{
	public:
		explicit FMessagePack(FBytes Bytes);

		std::vector<FMessageField> Fields(bool IncludeEmpty = false) const;
		std::optional<size_t> FindKey(size_t Index, std::string_view Name) const;
		bool Matches(const FMessagePack& Other) const;
		bool Matches(size_t Index, const FMessagePack& Other, size_t OtherIndex) const;
		FBytes ReplaceScalars(const std::map<size_t, std::string>& Replacements) const;
		std::string Text(size_t Index) const;

		inline const FMessageNode& GetNode(size_t Index) const { return Nodes.at(Index); }

	protected:
		void AddFields(size_t Index, std::string Path, bool IncludeEmpty, std::vector<FMessageField>& Output) const;
		void AddNode(size_t& Position, unsigned Depth);
		void EncodeScalar(size_t Index, std::string_view Value, FBytes& Output) const;
		uint64_t ReadNumber(size_t Position, size_t Width) const;

	private:
		FBytes Bytes;
		std::vector<FMessageNode> Nodes;
};
