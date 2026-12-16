#pragma once

#include "Files.h"

#include <memory>
#include <optional>

struct FArchiveChunkCache;

class FArchive final
{
	public:
		explicit FArchive(FPath GameDirectory);

		bool Contains(std::string_view GamePath) const;
		std::optional<FBytes> Find(std::string_view GamePath) const;
		FBytes Read(std::string_view GamePath) const;

	protected:
		std::optional<size_t> FindFileOffset(std::string_view NormalizedPath) const;

	private:
		FPath Directory;
		FBytes Index;
		std::shared_ptr<FArchiveChunkCache> Cache;
		size_t Hashes = 0;
		size_t Files = 0;
		size_t Chunks = 0;
		size_t FileCount = 0;
		size_t ChunkCount = 0;
};
