#include "MasteryActivity.h"

#include <Windows.h>
#include <optional>

static std::optional<uint64_t> CreationTime(HANDLE Process);
static bool IsLive(uint32_t ProcessId, uint64_t Started);

void FMasteryActivity::Publish(const FPath& StateDirectory, const FValue& Characters)
{
	const std::optional<uint64_t> Started = CreationTime(GetCurrentProcess());
	if (!Started)
	{
		throw std::runtime_error("Cannot identify the game session.");
	}

	FFiles::WriteFlowDocument(StateDirectory / "native_masteries.yaml", {
		{"pid", GetCurrentProcessId()}, {"started", *Started}, {"characters", Characters}
	});
}

FValue FMasteryActivity::Read(const FPath& StateDirectory)
{
	try
	{
		const FPath Path = StateDirectory / "native_masteries.yaml";
		if (!std::filesystem::is_regular_file(Path))
		{
			return FValue::object();
		}

		const FValue Report = FFiles::ReadDocument(Path);
		const FValue& Characters = Report.at("characters");
		if (Characters.is_object() && IsLive(Report.at("pid").get<uint32_t>(), Report.at("started").get<uint64_t>()))
		{
			return Characters;
		}
	}
	catch (const std::exception&)
	{
	}

	return FValue::object();
}

static std::optional<uint64_t> CreationTime(HANDLE Process)
{
	FILETIME Creation{}, Exit{}, Kernel{}, User{};
	if (!GetProcessTimes(Process, &Creation, &Exit, &Kernel, &User))
	{
		return std::nullopt;
	}

	return (static_cast<uint64_t>(Creation.dwHighDateTime) << 32) | Creation.dwLowDateTime;
}

static bool IsLive(uint32_t ProcessId, uint64_t Started)
{
	const HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, ProcessId);
	if (!Process)
	{
		return false;
	}

	const bool Live = WaitForSingleObject(Process, 0) == WAIT_TIMEOUT && CreationTime(Process) == Started;
	CloseHandle(Process);
	return Live;
}
