#include "Files.h"
#include "FrontendBuild.h"

#include <iostream>

static void ApplyMasteryDescriptions(FValue& Text, const FValue& Characters, const FValue& Descriptions);
static void PrepareAssets(const FPath& Source, const FPath& Integration, const FPath& Output);
static void RenameCaptains(std::string_view Name, FValue& Data, const FValue& Characters);
static void WriteAsset(const FPath& Output, std::string_view Name, const FValue& Data);

int wmain(int Count, wchar_t** Arguments)
{
	if (Count != 4 && (Count != 7 || std::wstring_view(Arguments[1]) != L"ui"))
	{
		std::cerr << "Usage: PrepareAssets <upstream assets> <presentation sources> <output assets>\n"
					 "       PrepareAssets ui <frontend source> <presentation sources> <packages> <work> <output>\n";
		return 2;
	}

	try
	{
		if (Count == 7)
		{
			FFrontendBuild::Build(Arguments[2], Arguments[3], Arguments[4], Arguments[5], Arguments[6]);
		}
		else
		{
			PrepareAssets(Arguments[1], Arguments[2], Arguments[3]);
		}

		return 0;
	}
	catch (const std::exception& Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}

static void ApplyMasteryDescriptions(FValue& Text, const FValue& Characters, const FValue& Descriptions)
{
	for (const FValue& Character : Characters)
	{
		for (const FValue& Tree : Character.at("types"))
		{
			const std::string& Hash = Tree.at("hash").get_ref<const std::string&>();
			size_t Index = Tree.at("rows").size();

			for (const FValue& Tier : Tree.at("skills"))
			{
				for (const FValue& Row : Tier.at("rows"))
				{
					const FValue::const_iterator Description =
						Descriptions.find(Row.at("hash").get_ref<const std::string&>());

					if (Description != Descriptions.end())
					{
						for (FValue::const_iterator Locale = Description->begin(); Locale != Description->end();
							++Locale)
						{
							const FValue::iterator Catalog = Text.find(Locale.key());

							if (Catalog != Text.end() && Catalog->contains(Hash))
							{
								Catalog->at(Hash).at("rows")[Index] = Locale.value();
							}
						}
					}

					++Index;
				}
			}
		}
	}
}

static void PrepareAssets(const FPath& Source, const FPath& Integration, const FPath& Output)
{
	const FValue Characters = FFiles::ReadDocument(Source / "chara.json");
	FValue Localized = FFiles::ReadDocument(Integration / "GameLocales.yaml");
	const FValue MasteryDescriptions = Localized.value("skillboard.descriptions", FValue::object());
	Localized.erase("skillboard.descriptions");
	const FPath MasteryCatalog = Source / "skillboard.json";
	std::filesystem::create_directories(Output);
	std::filesystem::copy_file(Integration / "MasteryRules.yaml",
		Output / "mastery_rules.yaml",
		std::filesystem::copy_options::overwrite_existing);

	for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Source))
	{
		if (!Entry.is_regular_file() || Entry.path().extension() != ".json")
		{
			continue;
		}

		const std::string Name = FFiles::ToUtf8(Entry.path().stem());
		FValue Data = FFiles::ReadDocument(Entry.path());
		RenameCaptains(Name, Data, Characters);
		const FValue::iterator Translation = Localized.find(Name);

		if (Translation != Localized.end())
		{
			Data.update(*Translation);
			Localized.erase(Translation);
		}

		if (Name == "skillboard.lang" && !MasteryDescriptions.empty() &&
			std::filesystem::is_regular_file(MasteryCatalog))
		{
			ApplyMasteryDescriptions(Data, FFiles::ReadDocument(MasteryCatalog), MasteryDescriptions);
		}

		WriteAsset(Output, Name, Data);
	}

	for (FValue::const_iterator Translation = Localized.cbegin(); Translation != Localized.cend(); ++Translation)
	{
		WriteAsset(Output, Translation.key(), Translation.value());
	}
}

static void RenameCaptains(std::string_view Name, FValue& Data, const FValue& Characters)
{
	if (Name == "chara.lang")
	{
		Data.at("en")["PL0000"] = "Gran";
		Data.at("en")["PL0100"] = "Djeeta";
		Data.at("ja")["PL0000"] = "\u30b0\u30e9\u30f3";
		Data.at("ja")["PL0100"] = "\u30b8\u30fc\u30bf";
		Data.at("ko")["PL0000"] = "\uadf8\ub791";
		Data.at("ko")["PL0100"] = "\uc9c0\ud0c0";
		Data.at("zh")["PL0000"] = "\u53e4\u5170";
		Data.at("zh")["PL0100"] = "\u59ec\u5854";
	}

	if (Name == "sigils.chara")
	{
		const FValue& Djeeta = Characters.at("PL0100").at("hash");

		for (FValue& Character : Data)
		{
			if (Character.at("hash") == Djeeta)
			{
				Character["player"] = "PL0100";
			}
		}
	}
}

static void WriteAsset(const FPath& Output, std::string_view Name, const FValue& Data)
{
	FFiles::WriteDocument(Output / FFiles::FromUtf8(std::string(Name) + ".yaml"), Data);
}
