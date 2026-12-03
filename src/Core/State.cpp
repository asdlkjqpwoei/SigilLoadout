#include "State.h"

#include <Windows.h>
#include <charconv>
#include <format>

static std::string_view FileStem(EStateFile File);

FState::FState(FPath Directory, FPath Legacy)
	: Directory(std::move(Directory)), Legacy(std::move(Legacy))
{
}

FPath FState::DefaultDirectory()
{
	const DWORD Size = GetEnvironmentVariableW(L"GBFR_SIGIL_DATA_DIR", nullptr, 0);
	if (Size)
	{
		std::wstring Override(Size, L'\0');
		const DWORD Written = GetEnvironmentVariableW(L"GBFR_SIGIL_DATA_DIR", Override.data(), Size);
		if (Written && Written < Size)
		{
			Override.resize(Written);
			const FPath Directory(Override);
			if (Directory.is_absolute())
			{
				return Directory;
			}
		}
	}

	return FFiles::LocalData() / L"GBFRSigilLoadoutWinUI";
}

FPath FState::LegacyDirectory()
{
	return FFiles::LocalData() / L"GBFRSigilLoadout";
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

std::string FState::PrintHash(uint32_t Key)
{
	return std::format("{:08X}", Key);
}

FValue FState::Default(EStateFile File)
{
	switch (File)
	{
	case EStateFile::Loadout:
		return {{"lang", ""}, {"slots", FValue::array()}};
	case EStateFile::SigilEdits:
	case EStateFile::LimitBonus:
	case EStateFile::Skillboard:
		return {{"edits", FValue::array()}};
	case EStateFile::Settings:
		return {{"hotkey", 112}};
	case EStateFile::Imports:
		return {{"version", 2}, {"tables", FValue::object()}, {"actions", FValue::object()}, {"edits", FValue::object()}};
	case EStateFile::ExtraMasteries:
		return {{"characters", FValue::object()}};
	}

	throw std::logic_error("Unknown state file.");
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

void FState::ValidateEdits(const FValue& Edits, EStateFile File)
{
	if (!Edits.is_array())
	{
		throw std::runtime_error("Expected an edits array.");
	}

	for (const FValue& Edit : Edits)
	{
		ParseHash(Edit.at("key").get_ref<const std::string&>());
		if (File == EStateFile::SigilEdits && (!Edit.at("level").is_number_integer() || Edit.at("level").get<int>() < 0))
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

FValue FState::Read(EStateFile File) const
{
	const FPath Source = ExistingPath(File);
	if (Source.empty())
	{
		return Default(File);
	}

	FValue Value = FFiles::ReadDocument(Source);
	if (!Value.is_object())
	{
		throw std::runtime_error(FFiles::ToUtf8(Source) + ": expected a mapping.");
	}

	return Value;
}

FValue FState::ReadEdits(EStateFile File, const FValue& Workspace) const
{
	const std::string_view Key = FileStem(File);
	const FValue::const_iterator Editors = Workspace.find("edits");
	if (Editors != Workspace.end() && Editors->contains(Key))
	{
		return Editors->at(Key);
	}

	FValue LegacyEdits = Read(File).value("edits", FValue::array());
	return LegacyEdits.is_null() ? FValue::array() : LegacyEdits;
}

void FState::Write(EStateFile File, const FValue& NewState) const
{
	if (File == EStateFile::Imports)
	{
		FFiles::WriteFlowDocument(Path(File), NewState);
	}
	else
	{
		FFiles::WriteDocument(Path(File), NewState);
	}
}

void FState::WriteEdits(EStateFile File, const FValue& Edits, FValue& Workspace) const
{
	ValidateEdits(Edits, File);
	Workspace["edits"][FileStem(File)] = Edits;
	Workspace["version"] = 2;
}

FPath FState::ExistingPath(EStateFile File) const
{
	const FPath Current = Path(File);
	if (std::filesystem::exists(Current))
	{
		return Current;
	}

	if (!Legacy.empty() && File <= EStateFile::Skillboard)
	{
		const FPath Old = Legacy / (std::string(FileStem(File)) + ".json");
		if (std::filesystem::exists(Old))
		{
			return Old;
		}
	}

	return {};
}

FPath FState::Path(EStateFile File) const
{
	return Directory / (std::string(FileStem(File)) + ".yaml");
}

static std::string_view FileStem(EStateFile File)
{
	switch (File)
	{
	case EStateFile::Loadout:
		return "loadout";
	case EStateFile::SigilEdits:
		return "sigiledits";
	case EStateFile::LimitBonus:
		return "limit_bonus";
	case EStateFile::Skillboard:
		return "skillboard";
	case EStateFile::Settings:
		return "settings";
	case EStateFile::Imports:
		return "imported_tables";
	case EStateFile::ExtraMasteries:
		return "extra_masteries";
	}

	throw std::logic_error("Unknown state file.");
}
