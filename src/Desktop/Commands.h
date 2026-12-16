#pragma once

#include "ActionTables.h"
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
		const FValue& LanguageAsset(std::string_view Name, std::string_view Language);
		FValue LoadBuffs();
		FValue LoadEdits(EStateFile File);
		FValue LoadStartup(std::string_view DefaultLanguage);
		FValue LoadStatusCatalog(std::string_view Language);
		void SaveEdits(EStateFile File, const FValue& List);

		FValue CallAction(std::string_view Method, const FValue& Arguments);
		FValue NormalizeMasteries(const FValue& Characters);

		FValue ImportBinaryTable(const FTableSchema& Schema, const FPath& Path);
		void PrepareState();
		const FTableEditKeys& TableEditKeys(const FTableSchema& Schema);

	private:
		FPath AssetDirectory;
		FPath CacheDirectory;
		FState State;
		FGameData Game;
		FActionTables Actions;
		std::map<std::string, FValue, std::less<>> Catalogs;
		std::map<ETable, FTableEditKeys> EditorKeys;
		bool StatePrepared = false;
};
