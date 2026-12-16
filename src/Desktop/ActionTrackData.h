#pragma once

#include "Bxm.h"

#include <compare>
#include <optional>

struct FActionTrackId
{
		std::string Motion;
		std::string Sub;
		std::string Kind;

		std::strong_ordering operator<=>(const FActionTrackId&) const = default;

		static FActionTrackId Parse(std::string_view Motion, std::string_view Sub, std::string_view Kind);
		static std::optional<FActionTrackId> FromFilename(std::string_view Character, std::string_view Name);
		static bool IsMotion(std::string_view Motion);
		static int KindOrder(std::string_view Kind);

		std::string BaseName(std::string_view Character) const;
};

struct FActionTrackEdit
{
		std::string Character;
		FActionTrackId Track;
		std::string Xml;
		FValue Marks;

		static FActionTrackEdit Read(const FValue& Value);

		FValue Write() const;
};

class FActionTrackData final
{
	public:
		static FBxmNode Build(const FActionTrackId& Track, const FValue& Table, const FValue& Rows);
		static FValue Flags(const FBxmNode& Source);
		static FValue Table(const FBxmNode& Source, std::string_view Sub);

		static FActionTrackEdit Edit(
			std::string_view Character, const FActionTrackId& Track, const FValue& Table, const FValue& Rows);
		static FValue RestoreRows(FValue Current, const FValue& Original, const FValue& Marks, bool Flags);
};
