#pragma once

#include "Mastery.h"
#include "Tables.h"

#include <array>
#include <chrono>
#include <optional>
#include <thread>

using FReadGameFile = const uint8_t*(__cdecl*)(const char* Name, uint32_t* Size);
using FReleaseGameFile = void(__cdecl*)(const uint8_t* Bytes);
using FStoreGameFile = int(__cdecl*)(const char* Name, const uint8_t* Bytes, uint32_t Size);
using FCommitGameFiles = int(__cdecl*)();

struct FGameFileAccess
{
		FReadGameFile Read = nullptr;
		FReleaseGameFile Release = nullptr;
		FStoreGameFile Store = nullptr;
		FCommitGameFiles Commit = nullptr;

		FBytes ReadEffective(const std::string& Name) const;
		void Register(const std::string& Name, const FBytes& Bytes) const;
};

struct FTableState
{
		FBytes Baseline;
		FBytes Desired;
		FValue LastEdits;
		std::vector<FTableEdit> PendingValues;
		std::vector<FTableEdit> PriorValues;
		std::optional<FTableEditKeys> EditorKeys;
		bool Registered = false;
		bool Pending = false;
};

class FGameSession final
{
	public:
		FGameSession(FPath ModDirectory, FGameFileAccess Files);
		~FGameSession();

		void Start();

	protected:
		void ApplyHotTables();
		bool ApplyLoadout();
		bool ApplyMasteries();
		void PrepareMasteries();
		void RefreshAll(bool Startup = false);
		void RefreshMasteryActivity();
		void RegisterActionMessages(EStateFile File);
		void ReloadTable(const FTableSchema& Schema, const FValue& LegacyImports);
		void Run(std::stop_token Stop);
		static void WorkerMain(std::stop_token Stop, FGameSession* Session);

	private:
		static constexpr size_t StateFileCount = static_cast<size_t>(EStateFile::Count);

		FPath ModDirectory;
		FState State;
		FGameFileAccess Files;
		std::array<FTableState, static_cast<size_t>(ETable::Count)> Tables;
		std::array<std::pair<FPath, std::filesystem::file_time_type>, StateFileCount> Observed{};
		std::array<bool, StateFileCount> PendingFiles{};
		std::chrono::steady_clock::time_point ApplyEditsAfter{};
		std::chrono::steady_clock::time_point EditBatchStarted{};
		std::optional<FMasteryCatalog> MasteryCatalog;
		FLoadout AppliedLoadout;
		FValue AppliedMasteries = FValue::object();
		FValue PublishedMasteries;
		bool IndexDirty = false;
		std::jthread Worker;
};
