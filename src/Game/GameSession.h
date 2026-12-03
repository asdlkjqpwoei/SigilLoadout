#pragma once

#include "Mastery.h"
#include "Tables.h"

#include <Windows.h>
#include <array>
#include <optional>
#include <thread>

using FReadGameFile = const uint8_t* (__cdecl*)(const char* Name, uint32_t* Size);
using FReleaseGameFile = void (__cdecl*)(const uint8_t* Bytes);
using FStoreGameFile = int (__cdecl*)(const char* Name, const uint8_t* Bytes, uint32_t Size);
using FCommitGameFiles = int (__cdecl*)();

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
	FValue LastImport;
	FValue LastEdits;
	std::vector<FTableEdit> PendingValues;
	std::vector<FTableEdit> PriorValues;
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
	void ApplyLoadout();
	void ApplyMasteries();
	void PrepareMasteries();
	void RefreshAll();
	void RefreshMasteryActivity();
	void RefreshSettings();
	void ReloadTable(ETable Table, const FValue& Workspace);
	void Run(std::stop_token Stop);

	void PollHotkey();
	static void WorkerMain(std::stop_token Stop, FGameSession* Session);

private:
	FPath ModDirectory;
	FState State;
	FGameFileAccess Files;
	std::array<FTableState, 5> Tables;
	std::array<std::pair<FPath, std::filesystem::file_time_type>, 7> Observed{};
	std::optional<FMasteryCatalog> MasteryCatalog;
	FValue PublishedMasteries;
	int VirtualKey = VK_F1;
	bool KeyDown = false;
	bool IndexDirty = false;
	std::jthread Worker;
};
