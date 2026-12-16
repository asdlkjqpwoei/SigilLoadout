#include "Commands.h"
#include "Tests.h"

#include <Windows.h>
#include <iostream>

static void TestTracks(const FPath& Directory);
static void WriteText(const FPath& Path, std::string_view Content);

int RunActionTrackTests()
{
	const FPath Directory =
		std::filesystem::temp_directory_path() / ("SigilLoadoutTracks-" + std::to_string(GetCurrentProcessId()));
	try
	{
		Require(std::filesystem::create_directory(Directory), "The track test needs a fresh temporary directory.");
		TestTracks(Directory);
		std::filesystem::remove_all(Directory);
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}

static void TestTracks(const FPath& Directory)
{
	const FPath Extracted = Directory / "original";
	const FPath Mod = Directory / "mod";
	const FPath Character = Extracted / "system/player/data/pl9999/pl9999_action.msg";
	const FPath FlagsDirectory = Extracted / "pl/pl9999";
	const FPath FlagsPath = FlagsDirectory / "pl9999_ffff_0_seq_edit_flags.xml";
	const FPath EffectPath = FlagsDirectory / "pl9999_ffff_0_seq_edit_effect.xml";
	const FPath Deploy = Mod / "GBFR/data/pl/pl9999";
	const FPath EffectOutput = Deploy / "pl9999_ffff_0_seq_edit_effect.bxm";
	const FPath FlagOutput = Deploy / "pl9999_ffff_0_seq_edit_flags.bxm";
	const std::string_view Flags =
		"<SeqRoot><FlagsTrack SeqNum=\"1\"><Seq StartTime=\"0\" EndTime=\"1\" Flag1=\"16\" />"
		"</FlagsTrack></SeqRoot>\r\n";
	const std::string_view Effects =
		"<SeqRoot><EffectTrack SeqNum=\"2\"><Seq StartTime=\"0\" EndTime=\"1\">"
		"<Ailment00 Param=\"original\" /></Seq><Seq StartTime=\"2\" EndTime=\"3\" /></EffectTrack></SeqRoot>\r\n";
	WriteText(FlagsPath, Flags);
	WriteText(EffectPath, Effects);
	WriteText(FlagsDirectory / "pl9999_fffe_0_seq_edit_flags.xml", Flags);
	FFiles::WriteBytes(Character,
		FBytes{0x81,
			0x00,
			0x82,
			0xa3,
			'i',
			'd',
			'_',
			0xa1,
			'1',
			0xac,
			's',
			'a',
			'v',
			'e',
			'M',
			'o',
			't',
			'I',
			'd',
			'0',
			'1',
			'_',
			0xa4,
			'f',
			'f',
			'f',
			'e'});
	const FValue Action = {{"path", FFiles::ToUtf8(Character)}, {"flagsDir", FFiles::ToUtf8(FlagsDirectory)}};
	const FValue Tracks = {{"edits",
		FValue::array({{
			{"char", "pl9999"},
			{"motion", "ffff"},
			{"sub", "0"},
			{"kind", "effect"},
			{"xml", Effects},
			{"rows", FValue::array({{{"orig", 1}, {"removed", false}}, {{"orig", 0}, {"removed", false}}})},
		}})}};
	WriteText(Mod / "actions.json", Action.dump() + "\r\n");
	WriteText(Mod / "track_edits.json", Tracks.dump() + "\r\n");

	FCommands Commands(Mod, FState(Mod));
	const FValue Original = Commands.Execute("actionsservice.LoadTrackOriginal", {"ffff", "0", "effect"});
	FValue Edited = Commands.Execute("actionsservice.LoadTrack", {"ffff", "0", "effect"});
	Require(Edited.at("rows")[0].at("orig") == 1, "The original JSON row marks were not loaded.");
	Require(Commands.Execute("actionsservice.ListTracks", {"ffff"}).size() == 2, "The tracks were not discovered.");
	const FValue Hidden = Commands.Execute("actionsservice.ListHiddenMotions", FValue::array());
	Require(Hidden.size() == 1 && Hidden[0].at("motion") == "ffff" && Hidden[0].at("group") == "skill" &&
			Hidden[0].at("duplicateOf") == "fffe" && Hidden[0].at("duplicateReferenced") == true,
		"The hidden animation did not preserve its reference and flag classification.");

	Edited["rows"][0]["children"][0]["values"]["Param"] = "kept & edited";
	Edited["rows"][0]["removed"] = true;
	Commands.Execute("actionsservice.SaveTracks", {"ffff", FValue::array({Edited})});
	const FBxmNode Deployed = FBxm::Decode(FFiles::ReadBytes(EffectOutput));
	Require(Deployed.Children[0].Children.size() == 1, "A soft-deleted track row was deployed.");
	const FValue Restored = Commands.Execute("actionsservice.LoadTrack", {"ffff", "0", "effect"});
	Require(Restored.at("rows")[0].at("removed") == true &&
			Restored.at("rows")[0].at("children")[0].at("values").at("Param") == "kept & edited",
		"The removed row did not retain its edited values.");

	const FValue OriginalFlags = Commands.Execute("actionsservice.LoadFlagsOriginal", {"ffff", "0"});
	FValue FlagRows = Commands.Execute("actionsservice.LoadFlags", {"ffff", "0"});
	FlagRows[0]["values"]["flag1"] = "32";
	Commands.Execute("actionsservice.SaveFlags", {"ffff", "0", FlagRows});
	Require(FBxm::Decode(FFiles::ReadBytes(FlagOutput)).Children[0].Children[0].Attribute("Flag1") == "32",
		"The edited flag was not deployed to BXM.");

	const FBytes Saved = FFiles::ReadBytes(EffectOutput);
	std::filesystem::remove(EffectOutput);
	Commands.Execute("actionsservice.DeployMissingTracks", {"ffff"});
	Require(FFiles::ReadBytes(EffectOutput) == Saved, "DeployMissingTracks failed to restore a missing file.");
	const std::filesystem::file_time_type Stamp = std::filesystem::last_write_time(FlagOutput);
	Commands.Execute("actionsservice.DeployMissingTracks", {"ffff"});
	Require(std::filesystem::last_write_time(FlagOutput) == Stamp,
		"A complete track was rewritten by DeployMissingTracks.");

	std::filesystem::remove(FlagOutput);
	Commands.Execute("actionsservice.Deploy", FValue::array());
	Require(std::filesystem::is_regular_file(FlagOutput), "Deploy did not restore the current character's edits.");
	Commands.Execute("actionsservice.SaveFlags", {"ffff", "0", OriginalFlags});
	Commands.Execute("actionsservice.SaveTracks", {"ffff", FValue::array({Original})});
	Require(!std::filesystem::exists(FlagOutput) && !std::filesystem::exists(EffectOutput),
		"Restoring stock values did not remove the generated overrides.");
	Require(
		FFiles::ReadDocument(Mod / "track_edits.yaml").at("edits").empty(), "The restored rows were kept as edits.");
}

static void WriteText(const FPath& Path, std::string_view Content)
{
	FFiles::WriteBytes(
		Path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(Content.data()), Content.size()));
}
