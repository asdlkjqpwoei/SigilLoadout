#include "State.h"

#include "Tables.h"

#include <Windows.h>
#include <charconv>
#include <format>
#include <memory>

static bool IsBinaryEditor(EStateFile File);
static FValue ReadStateDocument(EStateFile File, const FPath& Path);

FState::FState(FPath Directory) : Directory(std::move(Directory))
{
}

std::string_view FState::FileStem(EStateFile File)
{
	switch (File)
	{
		case EStateFile::Loadout:
		{
			return "loadout";
		}
		case EStateFile::SigilEdits:
		{
			return "sigiledits";
		}
		case EStateFile::LimitBonus:
		{
			return "limit_bonus";
		}
		case EStateFile::Skillboard:
		{
			return "skillboard";
		}
		case EStateFile::LegacyImports:
		{
			return "imported_tables";
		}
		case EStateFile::ExtraMasteries:
		{
			return "extra_masteries";
		}
		case EStateFile::ActionEdits:
		{
			return "action_edits";
		}
		case EStateFile::ActionSettings:
		{
			return "actions";
		}
		case EStateFile::GameSettings:
		{
			return "game";
		}
		case EStateFile::GlobalParamEdits:
		{
			return "globalparam_edits";
		}
		case EStateFile::TrackEdits:
		{
			return "track_edits";
		}
		case EStateFile::Count:
		{
			break;
		}
	}

	throw std::logic_error("Unknown state file.");
}

FValue FState::Default(EStateFile File)
{
	switch (File)
	{
		case EStateFile::Loadout:
		{
			return {{"lang", ""}, {"slots", FValue::array()}};
		}
		case EStateFile::SigilEdits:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::LimitBonus:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::Skillboard:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::ActionEdits:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::GlobalParamEdits:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::TrackEdits:
		{
			return {{"edits", FValue::array()}};
		}
		case EStateFile::ActionSettings:
		{
			return FValue::object();
		}
		case EStateFile::GameSettings:
		{
			return FValue::object();
		}
		case EStateFile::LegacyImports:
		{
			return FValue::object();
		}
		case EStateFile::ExtraMasteries:
		{
			return {{"characters", FValue::object()}};
		}
		case EStateFile::Count:
		{
			break;
		}
	}

	throw std::logic_error("Unknown state file.");
}

uint32_t FState::ParseHash(std::string_view Key)
{
	uint32_t Number = 0;
	const std::from_chars_result Result = std::from_chars(Key.data(), Key.data() + Key.size(), Number, 16);

	if (Key.size() != 8 || Result.ec != std::errc() || Result.ptr != Key.data() + Key.size() || Number == 0)
	{
		throw std::runtime_error("Invalid eight-digit game key: " + std::string(Key));
	}

	return Number;
}

FLoadout FState::ParseLoadout(const FValue& Payload)
{
	const FValue& Slots = Payload.at("slots");

	if (!Slots.is_array())
	{
		throw std::runtime_error("Loadout needs a slots array.");
	}

	FLoadout Loadout;

	for (const FValue& Entry : Slots)
	{
		const FValue& Items = Entry.at("items");

		if (!Items.is_array() || Items.empty() || Items.size() > 2)
		{
			throw std::runtime_error("Each slot needs one or two items.");
		}

		const FValue& Main = Items[0];
		FLoadoutSlot Slot;
		Slot.Gem = ParseHash(Main.at("gem").get_ref<const std::string&>());
		Slot.MainSkill = ParseHash(Main.at("hash").get_ref<const std::string&>());
		Slot.MainLevel = Main.at("level").get<int>();

		if (Items.size() == 2)
		{
			Slot.SubSkill = ParseHash(Items[1].at("hash").get_ref<const std::string&>());
			Slot.SubLevel = Items[1].at("level").get<int>();
		}

		if (!Main.at("level").is_number_integer() || (Items.size() == 2 && !Items[1].at("level").is_number_integer()) ||
			Slot.MainLevel < 1 || Slot.MainLevel > 255 || Slot.SubLevel < 0 || Slot.SubLevel > 255)
		{
			throw std::runtime_error("Slot levels are outside the supported range.");
		}

		if (Entry.value("enabled", true))
		{
			Loadout.Slots.push_back(Slot);
		}
	}

	if (Loadout.Slots.size() > 16)
	{
		throw std::runtime_error("The loadout supports up to sixteen enabled slots.");
	}

	const FValue Exclusive = Payload.value("exclusive", FValue::object());

	for (FValue::const_iterator Character = Exclusive.begin(); Character != Exclusive.end(); ++Character)
	{
		const uint32_t CharacterId = ParseHash(Character.key());
		const FValue& Skills = Character.value();

		for (FValue::const_iterator Skill = Skills.begin(); Skill != Skills.end(); ++Skill)
		{
			if (!Skill.value().get<bool>())
			{
				Loadout.DisabledExclusives.push_back({CharacterId, ParseHash(Skill.key())});
			}
		}
	}

	return Loadout;
}

std::string FState::PrintHash(uint32_t Key)
{
	return std::format("{:08X}", Key);
}

void FState::ValidateEdits(const FValue& Edits, EStateFile File)
{
	if (!Edits.is_array())
	{
		throw std::runtime_error("Expected an edits array.");
	}

	for (const FValue& Edit : Edits)
	{
		ParseHash(Edit.at("key").get_ref<const std::string&>());

		if (File == EStateFile::SigilEdits &&
			(!Edit.at("level").is_number_integer() || Edit.at("level").get<int>() < 0))
		{
			throw std::runtime_error("Invalid sigil edit level.");
		}

		const FValue& Values = Edit.at("values");

		if (!Values.is_array() || Values.size() > 10)
		{
			throw std::runtime_error("An edit can contain at most ten parameter values.");
		}

		for (const FValue& Value : Values)
		{
			if (!Value.is_null() && (!Value.is_number() || !std::isfinite(Value.get<float>())))
			{
				throw std::runtime_error("Each parameter must be a finite number or null.");
			}
		}
	}
}

void FState::MigrateImports(const FPath& Assets) const
{
	if (ExistingPath(EStateFile::LegacyImports).empty())
	{
		return;
	}

	const FPath LockPath = FFiles::CacheDirectory(Directory) / "legacy_imports.lock";
	std::filesystem::create_directories(LockPath.parent_path());
	const HANDLE Raw = CreateFileW(LockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (Raw == INVALID_HANDLE_VALUE)
	{
		throw std::runtime_error("Cannot open the legacy import lock: " + FFiles::ToUtf8(LockPath));
	}

	const std::unique_ptr<void, decltype(&CloseHandle)> File(Raw, CloseHandle);
	OVERLAPPED Lock{};

	if (!LockFileEx(File.get(), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &Lock))
	{
		throw std::runtime_error("Cannot lock legacy imports: " + FFiles::ToUtf8(LockPath));
	}

	const FPath Source = ExistingPath(EStateFile::LegacyImports);

	if (Source.empty())
	{
		return;
	}

	const FValue Workspace = ReadStateDocument(EStateFile::LegacyImports, Source);

	if (Workspace.empty())
	{
		std::filesystem::remove(Source);
		return;
	}

	for (const FTableSchema& Schema : FTableSchema::Supported())
	{
		FValue Document = Read(Schema.Editor);

		if (FTableEdit::MigrateLegacy(Schema, Document, Workspace, FTableEdit::LoadKeys(Schema, Assets)))
		{
			Write(Schema.Editor, Document);
		}
	}

	std::filesystem::remove(Source);
}

FValue FState::Read(EStateFile File) const
{
	const FPath Source = ExistingPath(File);
	return Source.empty() ? Default(File) : ReadStateDocument(File, Source);
}

FValue FState::ReadEdits(EStateFile File) const
{
	FValue Edits = Read(File).value("edits", FValue::array());

	if (Edits.is_null())
	{
		return FValue::array();
	}

	if (!Edits.is_array())
	{
		throw std::runtime_error("Invalid edits document: " + FFiles::ToUtf8(Path(File)));
	}

	return Edits;
}

void FState::Write(EStateFile File, const FValue& NewState) const
{
	FFiles::WriteDocument(Path(File), NewState);
}

FPath FState::ExistingPath(EStateFile File) const
{
	FPath Current = Path(File);

	if (std::filesystem::exists(Current))
	{
		return Current;
	}

	Current.replace_extension(".json");
	return std::filesystem::exists(Current) ? Current : FPath();
}

FPath FState::Path(EStateFile File) const
{
	return Directory / (std::string(FileStem(File)) + ".yaml");
}

static bool IsBinaryEditor(EStateFile File)
{
	return File >= EStateFile::SigilEdits && File <= EStateFile::Skillboard;
}

static FValue ReadStateDocument(EStateFile File, const FPath& Path)
{
	FValue Value = FFiles::ReadDocument(Path);

	if (!Value.is_object())
	{
		throw std::runtime_error(FFiles::ToUtf8(Path) + ": expected a mapping.");
	}

	if (IsBinaryEditor(File) && Value["edits"].is_null())
	{
		Value["edits"] = FValue::array();
	}

	return Value;
}
