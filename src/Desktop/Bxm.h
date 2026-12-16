#pragma once

#include "Files.h"

struct FBxmAttribute
{
		std::string Name;
		std::string Value;

		bool operator==(const FBxmAttribute&) const = default;
};

struct FBxmNode
{
		std::string Name;
		std::string Text;
		std::vector<FBxmAttribute> Attributes;
		std::vector<FBxmNode> Children;

		bool operator==(const FBxmNode&) const = default;

		std::string_view Attribute(std::string_view Key) const;
};

class FBxm final
{
	public:
		static FBxmNode Decode(std::span<const uint8_t> Bytes);
		static FBytes Encode(const FBxmNode& Root);

		static FBxmNode ParseXml(std::string_view Xml);
		static std::string WriteXml(const FBxmNode& Root);
};
