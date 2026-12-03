#pragma once

#include "Codec.h"
#include "Tables.h"

#include <map>

class FCommands final
{
public:
	FCommands(FPath ModDirectory, FState State);

	FValue Execute(std::string_view Method, const FValue& Arguments);
	FValue ImportTable(const FPath& Path);

protected:
	const FValue& Asset(std::string_view Name);
	FValue LanguageAsset(std::string_view Name, const FValue& Arguments);
	FValue LoadEdits(EStateFile File);
	void SaveEdits(EStateFile File, const FValue& List);

	FValue CallAction(std::string_view Method, const FValue& Arguments);
	FValue GetImportSummary();
	FValue NormalizeMasteries(const FValue& Characters);

private:
	FPath AssetDirectory;
	FState State;
	FCodec Codec;
	std::map<std::string, FValue, std::less<>> Catalogs;
};
