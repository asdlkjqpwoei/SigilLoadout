#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <vector>

using FValue = nlohmann::ordered_json;
using FPath = std::filesystem::path;
using FBytes = std::vector<uint8_t>;

class FFiles final
{
public:
	static FPath Executable();
	static FPath FromUtf8(std::string_view Value);
	static FPath LocalData();
	static std::string ToUtf8(const FPath& Value);

	static FValue ParseDocument(std::string_view Input);
	static FBytes ReadBytes(const FPath& Path, size_t Limit = 64 * 1024 * 1024);
	static FValue ReadDocument(const FPath& Path);
	static void WriteBytes(const FPath& Path, std::span<const uint8_t> Bytes);
	static void WriteDocument(const FPath& Path, const FValue& Document);
	static void WriteFlowDocument(const FPath& Path, const FValue& Document);
};
