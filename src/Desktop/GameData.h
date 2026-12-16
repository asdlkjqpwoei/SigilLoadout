#pragma once

#include "Archive.h"
#include "State.h"

#include <optional>

class FGameData final
{
	public:
		FGameData(FPath ModDirectory, const FState& State);

		static FPath DetectGameDirectory();
		FPath GameDirectory() const;
		void SetGameDirectory(FPath Directory);

		std::optional<FBytes> FindAsset(std::string_view Name);
		const FArchive* OpenArchive();
		FBytes ReadAsset(std::string_view Name);

		FValue InspectMotion(std::string_view Character, std::string_view Motion);
		double MotionScale(std::string_view Character, std::string_view Motion);
		FValue ScaleMotion(std::string_view Character, std::string_view Motion, double Factor);

	protected:
		FPath OverridePath(std::string_view Name) const;

	private:
		FPath ModDirectory;
		const FState& State;
		FPath ArchiveDirectory;
		std::filesystem::file_time_type ArchiveTime{};
		uintmax_t ArchiveSize = 0;
		std::optional<FArchive> Archive;
};
