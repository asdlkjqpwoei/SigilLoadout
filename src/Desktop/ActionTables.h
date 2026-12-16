#pragma once

#include "ActionMessage.h"
#include "ActionTrackData.h"
#include "GameData.h"
#include "Zip.h"

struct FActionTrackSource
{
		std::string Character;
		FPath Extracted;
		const FArchive* Installed;
};

class FActionTables final
{
	public:
		FActionTables(FGameData& Game, FPath ModDirectory, const FState& State);

		void Deploy();
		void DeployMissingTracks(std::string_view Motion);

		bool ImportGlobal(std::string_view Table, const FPath& Input);
		FValue ListGlobals();
		FValue LoadGlobal(std::string_view Table);
		void SaveGlobal(std::string_view Table, const FValue& Fields);

		std::string ActionIds() const;
		FValue ListCharacters();
		void SelectCharacter(std::string_view Character);
		std::string SelectedActionPath() const;
		void SetActionIds(std::string Text) const;

		bool ImportCharacter(std::string_view Character, const FPath& Input);
		FValue LoadCharacter(const FValue& Names);
		FValue LoadWorkspace(const FValue& Names);
		void SaveCharacter(const FValue& Rows);

		FValue ListFsm();
		FValue LoadFsm(std::string_view Name);

		FValue ListHiddenMotions();
		FValue ListTracks(std::string_view Motion);
		FValue LoadFlags(const FActionTrackId& Track, bool Original);
		FValue LoadTrack(const FActionTrackId& Track, bool Original);
		void SaveFlags(const FActionTrackId& Track, const FValue& Rows);
		void SaveTracks(std::string_view Motion, const FValue& Tables);

	protected:
		void DeployCharacter();
		void DeployGlobals();
		void WriteGlobalChanges(std::string_view Table,
			const FMessagePack& Original,
			const FValue& Previous,
			FGlobalChanges Changes,
			bool DropStale) const;

		FPath ExtractedPlayerDirectory() const;
		std::optional<FBytes> FindOriginal(std::string_view Name, const FPath& Extracted, const FArchive* Installed);
		bool HasOriginal(std::string_view Name, const FPath& Extracted, const FArchive* Installed);
		FMessagePack LoadOriginalGlobal(std::string_view Table);
		FBytes ReadOriginal(std::string_view Name, const FPath& Extracted = {});
		FZip* StockArchive();

		FValue ActionConfig() const;
		FValue CharacterConfig(const FValue& Config, std::string_view Character) const;
		void SaveActionConfig(const FValue& Config) const;
		static std::string SelectedCharacter(const FValue& Config);

		FValue LoadCharacterRows(const FValue& Config, const FValue& Names);
		FMessagePack LoadOriginalCharacter(std::string_view Character);
		std::optional<FMessagePack> ReadLegacyCharacter(std::string_view Name);
		void WriteCharacter(std::string_view Character,
			const FMessagePack& Original,
			const FValue& Edits,
			bool DropStale = false) const;

		std::map<std::string, size_t, std::less<>> MotionReferences(
			std::string_view Character, const FValue& Edits, bool IncludeOriginal);

		std::vector<std::string> SharedFsm(
			const FMessagePack& Table, std::string_view Character, const FPath& Directory, const FArchive* Installed);

		void CommitTracks(const FActionTrackSource& Source,
			const std::vector<FActionTrackEdit>& Edits,
			std::string_view Motion,
			bool MissingOnly);
		FActionTrackSource OpenTrackSource();
		std::optional<FBxmNode> OriginalTrack(const FActionTrackSource& Source, const FActionTrackId& Track);
		std::vector<FActionTrackEdit> ReadTrackEdits() const;
		FValue ReadTrackView(const FActionTrackId& Track, bool Original, bool Flags);
		FPath TrackOutput(const FActionTrackSource& Source, const FActionTrackId& Track) const;

	private:
		FGameData& Game;
		FPath ModDirectory;
		const FState& State;
		std::optional<FZip> Stock;
};
