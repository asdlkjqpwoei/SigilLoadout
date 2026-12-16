#pragma once

#include "Files.h"

#include <memory>
#include <optional>

struct FZipState;

struct FZipEntry
{
		std::string Name;
		unsigned Number;
};

class FZip final
{
	public:
		explicit FZip(const FPath& Path);
		~FZip();

		bool Contains(std::string_view Name) const;
		std::vector<std::string> Entries(std::string_view Prefix) const;
		std::optional<FBytes> Read(std::string_view Name);

	protected:
		std::vector<FZipEntry>::const_iterator LowerBound(std::string_view Name) const;

	private:
		std::unique_ptr<FZipState> State;
		std::vector<FZipEntry> Index;
};
