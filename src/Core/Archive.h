#pragma once

#include "Files.h"

class FArchive final
{
public:
	explicit FArchive(FPath GameDirectory);

	FBytes Read(std::string_view GamePath) const;

private:
	FPath Directory;
	FBytes Index;
	size_t Hashes = 0;
	size_t Files = 0;
	size_t Chunks = 0;
	size_t FileCount = 0;
	size_t ChunkCount = 0;
};
