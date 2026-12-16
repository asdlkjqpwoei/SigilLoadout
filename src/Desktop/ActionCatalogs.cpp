#include "ActionTables.h"
#include "Commands.h"

#include <set>

struct FFsmAsset
{
		std::string Entry;
		FPath Extracted;
};

static std::string ElementString(const FMessagePack& Table, size_t Node);
static FFsmAsset FsmAsset(std::string_view Character, std::string_view Name, const FPath& Directory);
static bool ValidFsmPart(std::string_view Text);

FValue FActionTables::ListFsm()
{
	const FValue Config = ActionConfig();
	const FPath Input = FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>());
	const FPath Folder = FFiles::FromUtf8(Config.at("fsmDir").get_ref<const std::string&>());
	const std::string Character = FFiles::ToUtf8(Input.parent_path().filename());
	const std::string Prefix = "system/fsm/" + Character + '/' + Character + '_';
	const std::string FilePrefix = Character + '_';
	constexpr std::string_view Suffix = "_fsm_ingame.msg";
	std::set<std::string, std::less<>> Names;

	if (FZip* Archive = StockArchive())
	{
		for (const std::string& Entry : Archive->Entries(Prefix))
		{
			const std::string_view Name = std::string_view(Entry).substr(Prefix.size());

			if (Name.ends_with(Suffix))
			{
				Names.emplace(Name.substr(0, Name.size() - Suffix.size()));
			}
		}
	}
	else
	{
		for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Folder))
		{
			const std::string Filename = FFiles::ToUtf8(Entry.path().filename());

			if (Entry.is_regular_file() && Filename.starts_with(FilePrefix))
			{
				const std::string_view Name = std::string_view(Filename).substr(FilePrefix.size());

				if (Name.ends_with(Suffix))
				{
					Names.emplace(Name.substr(0, Name.size() - Suffix.size()));
				}
			}
		}
	}

	const std::string Parameter = "parameter/" + Character + '/' + Character + "_parameter.msg";
	const FPath Extracted = Input.parent_path().parent_path().parent_path() / FFiles::FromUtf8(Parameter);
	const FArchive* Installed = Game.OpenArchive();

	if (std::optional<FBytes> Bytes = FindOriginal("system/player/" + Parameter, Extracted, Installed))
	{
		for (const std::string& Name : SharedFsm(FMessagePack(std::move(*Bytes)), Character, Folder, Installed))
		{
			Names.insert(Name);
		}
	}

	return Names;
}

FValue FActionTables::LoadFsm(std::string_view Name)
{
	const FValue Config = ActionConfig();
	const FPath Input = FFiles::FromUtf8(Config.at("path").get_ref<const std::string&>());
	const FPath Folder = FFiles::FromUtf8(Config.at("fsmDir").get_ref<const std::string&>());
	const FFsmAsset Asset = FsmAsset(FFiles::ToUtf8(Input.parent_path().filename()), Name, Folder);
	const FMessagePack Table(ReadOriginal(Asset.Entry, Asset.Extracted));
	FValue Rows = FValue::array();

	for (const FMessageField& Field : Table.Fields(true))
	{
		Rows.push_back({{"key", Field.Path}, {"original", Table.Text(Field.Node)}, {"value", nullptr}});
	}

	return Rows;
}

std::vector<std::string> FActionTables::SharedFsm(
	const FMessagePack& Table, std::string_view Character, const FPath& Directory, const FArchive* Installed)
{
	const FMessageNode& Root = Table.GetNode(0);

	if (Root.Type != EMessageType::Map)
	{
		return {};
	}

	for (size_t Key = 1; Key < Root.Next;)
	{
		const size_t Value = Table.GetNode(Key).Next;
		Key = Table.GetNode(Value).Next;
		const std::optional<size_t> Fsm = Table.FindKey(Value, "fsmParam_");

		if (!Fsm)
		{
			continue;
		}

		const std::optional<size_t> Folders = Table.FindKey(*Fsm, "folderName_");
		const std::optional<size_t> Names = Table.FindKey(*Fsm, "fsmName_");

		if (!Folders || !Names || Table.GetNode(*Folders).Type != EMessageType::Array ||
			Table.GetNode(*Names).Type != EMessageType::Array)
		{
			return {};
		}

		std::set<std::string, std::less<>> Seen;
		std::vector<std::string> Result;
		size_t Folder = *Folders + 1;
		size_t Name = *Names + 1;
		while (Folder < Table.GetNode(*Folders).Next && Name < Table.GetNode(*Names).Next)
		{
			const std::string FolderName = ElementString(Table, Folder);
			const std::string EntryName = ElementString(Table, Name);
			Folder = Table.GetNode(Folder).Next;
			Name = Table.GetNode(Name).Next;

			if (FolderName == Character || !ValidFsmPart(FolderName) || !ValidFsmPart(EntryName))
			{
				continue;
			}

			const std::string Reference = FolderName + '/' + EntryName;

			if (Seen.insert(Reference).second)
			{
				const FFsmAsset Asset = FsmAsset(Character, Reference, Directory);

				if (HasOriginal(Asset.Entry, Asset.Extracted, Installed))
				{
					Result.push_back(Reference);
				}
			}
		}

		return Result;
	}

	return {};
}

FValue FCommands::LoadBuffs()
{
	const FValue& Languages = Asset("buff.lang");
	FValue Rows = FValue::array();
	std::map<std::string, size_t, std::less<>> Positions;

	for (const FValue& Entry : Asset("buff"))
	{
		for (FValue::const_iterator Buff = Entry.cbegin(); Buff != Entry.cend(); ++Buff)
		{
			FValue Values = FValue::array();
			FValue Labels = FValue::array();

			for (const FValue& Parameter : Buff->at("params"))
			{
				Values.push_back(Parameter.at(0));
				Labels.push_back(Parameter.at(1));
			}

			const std::pair<std::map<std::string, size_t, std::less<>>::iterator, bool> Slot =
				Positions.try_emplace(Buff.key(), Rows.size());

			if (Slot.second)
			{
				FValue Names = FValue::object();

				for (FValue::const_iterator Language = Languages.cbegin(); Language != Languages.cend(); ++Language)
				{
					const std::string Name = Language->value(Buff.key(), std::string());

					if (!Name.empty())
					{
						Names[Language.key()] = Name;
					}
				}

				Rows.push_back({{"hash", Buff.key()},
					{"labels", std::move(Labels)},
					{"values", Values},
					{"byChar", FValue::object()},
					{"names", std::move(Names)}});
			}

			const std::string Character = Buff->value("char", std::string());
			FValue& ByCharacter = Rows.at(Slot.first->second).at("byChar");

			if (!Character.empty() && !ByCharacter.contains(Character))
			{
				ByCharacter[Character] = std::move(Values);
			}
		}
	}

	return Rows;
}

FValue FCommands::LoadStatusCatalog(std::string_view Language)
{
	const FValue& Status = Asset("status");
	const FValue& Labels = LanguageAsset("status.lang", Language);
	FValue Categories = FValue::array();
	std::map<std::string, size_t, std::less<>> Positions;

	for (const FValue& Category : Status.at("categories"))
	{
		const std::string& Key = Category.at("key").get_ref<const std::string&>();
		Positions.emplace(Key, Categories.size());
		Categories.push_back({{"key", Key}, {"label", Labels.at("categories").at(Key)}, {"types", nullptr}});
	}

	for (const FValue& Type : Status.at("types"))
	{
		const std::string& Key = Type.at("key").get_ref<const std::string&>();
		const size_t Category = Positions.at(Type.at("category").get_ref<const std::string&>());
		Categories.at(Category).at("types").push_back({{"key", Key}, {"label", Labels.at("types").at(Key)}});
	}

	return {{"categories", Categories}};
}

static std::string ElementString(const FMessagePack& Table, size_t Node)
{
	const std::optional<size_t> Value = Table.FindKey(Node, "Element");
	return Value ? Table.Text(*Value) : std::string();
}

static FFsmAsset FsmAsset(std::string_view Character, std::string_view Name, const FPath& Directory)
{
	const size_t Slash = Name.find('/');
	const std::string_view Folder = Slash == std::string_view::npos ? Character : Name.substr(0, Slash);
	const std::string_view Stem = Slash == std::string_view::npos ? Name : Name.substr(Slash + 1);

	if (!ValidFsmPart(Folder) || !ValidFsmPart(Stem))
	{
		throw std::runtime_error("Invalid FSM name.");
	}

	const std::string Filename = std::string(Folder) + '_' + std::string(Stem) + "_fsm_ingame.msg";
	const FPath Parent =
		Slash == std::string_view::npos ? Directory : Directory.parent_path() / FFiles::FromUtf8(Folder);
	return {"system/fsm/" + std::string(Folder) + '/' + Filename, Parent / FFiles::FromUtf8(Filename)};
}

static bool ValidFsmPart(std::string_view Text)
{
	return !Text.empty() && Text.find_first_of("/\\:") == std::string_view::npos &&
		Text.find("..") == std::string_view::npos;
}
