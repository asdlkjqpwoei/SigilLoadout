#include "ActionTrackData.h"

#include <algorithm>
#include <array>
#include <charconv>

struct FFlagColumn
{
		const char* Attribute;
		const char* Key;
};

static constexpr std::array<std::string_view, 4> TrackKinds{"flags", "attack", "effect", "speed"};
static constexpr std::array<FFlagColumn, 8> FlagColumns{{
	{"LayerFlag", "layerFlag"},
	{"StartTime", "startTime"},
	{"EndTime", "endTime"},
	{"Config", "config"},
	{"Flag0", "flag0"},
	{"Flag1", "flag1"},
	{"SysFlag", "sysFlag"},
	{"FreeArg", "freeArg"},
}};

static void AddAttribute(FBxmNode& Node, const std::string& Attribute, std::string Value);
static void AddColumns(FBxmNode& Node, const FValue& Columns, const FValue& Values);
static void ApplyMark(FValue& Row, int64_t Original, bool Removed);
static bool IsDigit(char Value);
static bool IsHexDigit(char Value);
static bool IsNameStart(char Value);
static bool IsNameTail(char Value);
static bool IsSubTrack(std::string_view Sub);
static FValue MarkedRow(const FValue& Mark, const FValue& Original, const char* Key);
static FValue ReadAttributes(const FBxmNode& Node, FValue& Columns);
static FValue ReadRow(const FBxmNode& Node, FValue& Columns, FValue& ChildColumns);
static const FBxmNode& ReadTrack(const FBxmNode& Source);
static std::string_view Trim(std::string_view Value);
static void ValidateName(std::string_view Name);

FActionTrackId FActionTrackId::Parse(std::string_view Motion, std::string_view Sub, std::string_view Kind)
{
	if (!IsMotion(Motion) || !IsSubTrack(Sub) || KindOrder(Kind) < 0)
	{
		throw std::runtime_error("Invalid animation, subtrack or track type.");
	}

	return {std::string(Motion), std::string(Sub), std::string(Kind)};
}

std::optional<FActionTrackId> FActionTrackId::FromFilename(std::string_view Character, std::string_view Name)
{
	if (!Name.starts_with(Character) || Name.size() <= Character.size() || Name[Character.size()] != '_' ||
		(!Name.ends_with(".bxm") && !Name.ends_with(".xml")))
	{
		return {};
	}

	Name.remove_prefix(Character.size() + 1);
	Name.remove_suffix(4);
	const size_t Separator = Name.find('_');
	const size_t KindStart = Name.find("_seq_edit_");

	if (Separator == std::string_view::npos || KindStart == std::string_view::npos || KindStart <= Separator)
	{
		return {};
	}

	const std::string_view Motion = Name.substr(0, Separator);
	const std::string_view Sub = Name.substr(Separator + 1, KindStart - Separator - 1);
	const std::string_view Kind = Name.substr(KindStart + std::string_view("_seq_edit_").size());

	if (!IsMotion(Motion) || !IsSubTrack(Sub) || KindOrder(Kind) < 0)
	{
		return {};
	}

	return FActionTrackId{std::string(Motion), std::string(Sub), std::string(Kind)};
}

bool FActionTrackId::IsMotion(std::string_view Motion)
{
	return Motion.size() == 4 && std::ranges::all_of(Motion, IsHexDigit);
}

int FActionTrackId::KindOrder(std::string_view Kind)
{
	const std::array<std::string_view, 4>::const_iterator Match = std::ranges::find(TrackKinds, Kind);
	return Match == TrackKinds.end() ? -1 : static_cast<int>(Match - TrackKinds.begin());
}

std::string FActionTrackId::BaseName(std::string_view Character) const
{
	return std::string(Character) + '_' + Motion + '_' + Sub + "_seq_edit_" + Kind;
}

FActionTrackEdit FActionTrackEdit::Read(const FValue& Value)
{
	const FActionTrackId Id = FActionTrackId::Parse(Value.at("motion").get_ref<const std::string&>(),
		Value.at("sub").get_ref<const std::string&>(),
		Value.at("kind").get_ref<const std::string&>());
	FValue Marks = Value.value("rows", FValue());

	if (!Marks.is_null() && !Marks.is_array())
	{
		throw std::runtime_error("Invalid animation row marks.");
	}

	return {Value.at("char").get<std::string>(), Id, Value.at("xml").get<std::string>(), std::move(Marks)};
}

FValue FActionTrackEdit::Write() const
{
	FValue Data = {
		{"char", Character}, {"motion", Track.Motion}, {"sub", Track.Sub}, {"kind", Track.Kind}, {"xml", Xml}};

	if (!Marks.empty())
	{
		Data["rows"] = Marks;
	}

	return Data;
}

FBxmNode FActionTrackData::Build(const FActionTrackId& Track, const FValue& Table, const FValue& Rows)
{
	std::string Tag = Track.Kind + "Track";
	Tag.front() = static_cast<char>(Tag.front() - 'a' + 'A');
	FBxmNode Body{std::move(Tag), {}, {{"SeqNum", std::to_string(Rows.size())}}, {}};

	for (const FValue& Row : Rows)
	{
		FBxmNode Sequence{"Seq", {}, {}, {}};
		const FValue& Values = Row.at("values");

		if (!Values.is_object() && !Values.is_null())
		{
			throw std::runtime_error("Expected an object of track values.");
		}

		if (Track.Kind == "flags")
		{
			for (const FFlagColumn& Column : FlagColumns)
			{
				AddAttribute(Sequence,
					Column.Attribute,
					Values.is_null() ? std::string() : Values.value(Column.Key, std::string()));
			}
		}
		else
		{
			AddColumns(Sequence, Table.at("columns"), Values);

			for (const FValue& Child : Row.value("children", FValue()))
			{
				FBxmNode Element{Child.at("tag").get<std::string>(), {}, {}, {}};
				ValidateName(Element.Name);
				AddColumns(Element, Table.at("childColumns"), Child.at("values"));
				Sequence.Children.push_back(std::move(Element));
			}
		}

		Body.Children.push_back(std::move(Sequence));
	}

	return {"SeqRoot", {}, {}, {std::move(Body)}};
}

FValue FActionTrackData::Flags(const FBxmNode& Source)
{
	const FBxmNode& Track = ReadTrack(Source);

	if (Track.Name != "FlagsTrack")
	{
		throw std::runtime_error("Expected a FlagsTrack element.");
	}

	FValue Rows = FValue::array();

	for (const FBxmNode& Child : Track.Children)
	{
		if (Child.Name != "Seq")
		{
			throw std::runtime_error("Expected a Seq element in the flags track.");
		}

		FValue Values = FValue::object();

		for (const FFlagColumn& Column : FlagColumns)
		{
			Values[Column.Key] = Child.Attribute(Column.Attribute);
		}

		Rows.push_back({{"values", std::move(Values)}, {"children", nullptr}});
	}

	return Rows;
}

FValue FActionTrackData::Table(const FBxmNode& Source, std::string_view Sub)
{
	const FBxmNode& Track = ReadTrack(Source);
	std::string Kind = Track.Name.substr(0, Track.Name.size() - 5);

	if (!Kind.empty() && Kind.front() >= 'A' && Kind.front() <= 'Z')
	{
		Kind.front() = static_cast<char>(Kind.front() - 'A' + 'a');
	}

	if (FActionTrackId::KindOrder(Kind) < 0)
	{
		throw std::runtime_error("Unknown animation track type: " + Track.Name);
	}

	FValue Columns;
	FValue ChildColumns;
	FValue Rows = FValue::array();

	for (const FBxmNode& Row : Track.Children)
	{
		Rows.push_back(ReadRow(Row, Columns, ChildColumns));
	}

	return {{"sub", Sub},
		{"kind", std::move(Kind)},
		{"seqNum", Track.Attribute("SeqNum")},
		{"columns", std::move(Columns)},
		{"childColumns", std::move(ChildColumns)},
		{"rows", std::move(Rows)}};
}

FActionTrackEdit FActionTrackData::Edit(
	std::string_view Character, const FActionTrackId& Track, const FValue& Table, const FValue& Rows)
{
	if (!Rows.is_array() && !Rows.is_null())
	{
		throw std::runtime_error("Expected a list of animation rows.");
	}

	FValue Present = FValue::array();
	FValue Marks = FValue::array();

	for (const FValue& Row : Rows)
	{
		const FValue Orig = Row.value("orig", FValue());
		const bool Removed = Row.value("removed", false);
		FValue Mark = {{"orig", Orig.is_null() ? -1 : Orig.get<int64_t>()}, {"removed", Removed}};

		if (Removed)
		{
			Mark[Track.Kind == "flags" ? "flag" : "track"] = Row;
		}
		else
		{
			Present.push_back(Row);
		}

		Marks.push_back(std::move(Mark));
	}

	const FBxmNode Source = Build(Track, Table, Present);
	return {std::string(Character), Track, FBxm::WriteXml(Source), std::move(Marks)};
}

FValue FActionTrackData::RestoreRows(FValue Current, const FValue& Original, const FValue& Marks, bool Flags)
{
	size_t Present = 0;

	for (const FValue& Mark : Marks)
	{
		if (!Mark.value("removed", false))
		{
			++Present;
		}
	}

	const char* Key = Flags ? "flag" : "track";

	if (Present != Current.size() || Marks.empty())
	{
		for (size_t Index = 0; Index < Current.size(); ++Index)
		{
			ApplyMark(Current[Index], static_cast<int64_t>(Index), false);
		}

		for (const FValue& Mark : Marks)
		{
			const int64_t Index = Mark.value("orig", int64_t(0));

			if (Mark.value("removed", false) && Index >= 0 && static_cast<size_t>(Index) < Original.size())
			{
				Current.push_back(MarkedRow(Mark, Original, Key));
			}
		}

		return Current;
	}

	FValue Restored = FValue::array();
	size_t Index = 0;

	for (const FValue& Mark : Marks)
	{
		if (Mark.value("removed", false))
		{
			Restored.push_back(MarkedRow(Mark, Original, Key));
		}
		else
		{
			FValue Row = std::move(Current[Index++]);
			ApplyMark(Row, Mark.value("orig", int64_t(0)), false);
			Restored.push_back(std::move(Row));
		}
	}

	return Restored;
}

static void AddAttribute(FBxmNode& Node, const std::string& Attribute, std::string Value)
{
	const bool Time = Attribute == "StartTime" || Attribute == "EndTime";

	if (Time)
	{
		const std::string_view Trimmed = Trim(Value);
		std::string_view Number = Trimmed;

		if (Number.starts_with('+'))
		{
			Number.remove_prefix(1);
		}

		if (Number.empty())
		{
			throw std::runtime_error("Missing animation time in " + Attribute);
		}

		double Parsed;
		const std::from_chars_result Result = std::from_chars(Number.data(), Number.data() + Number.size(), Parsed);

		if (Result.ec != std::errc() || Result.ptr != Number.data() + Number.size())
		{
			throw std::runtime_error("Invalid animation time in " + Attribute + ": " + Value);
		}

		Value = Trimmed;
	}

	if (!Value.empty())
	{
		ValidateName(Attribute);
		Node.Attributes.push_back({Attribute, std::move(Value)});
	}
}

static void AddColumns(FBxmNode& Node, const FValue& Columns, const FValue& Values)
{
	if (Values.is_null())
	{
		return;
	}

	for (const FValue& Column : Columns)
	{
		const std::string& Attribute = Column.get_ref<const std::string&>();
		const std::string Value = Values.value(Attribute, std::string());

		if (!Value.empty())
		{
			AddAttribute(Node, Attribute, Value);
		}
	}
}

static void ApplyMark(FValue& Row, int64_t Original, bool Removed)
{
	Row.erase("orig");
	Row.erase("removed");

	if (Original >= 0)
	{
		Row["orig"] = Original;
	}

	if (Removed)
	{
		Row["removed"] = true;
	}
}

static bool IsDigit(char Value)
{
	return Value >= '0' && Value <= '9';
}

static bool IsHexDigit(char Value)
{
	return IsDigit(Value) || (Value >= 'a' && Value <= 'f');
}

static bool IsNameStart(char Value)
{
	return (Value >= 'a' && Value <= 'z') || (Value >= 'A' && Value <= 'Z') || Value == '_';
}

static bool IsNameTail(char Value)
{
	return IsNameStart(Value) || IsDigit(Value) || Value == '-' || Value == '.';
}

static bool IsSubTrack(std::string_view Sub)
{
	return !Sub.empty() && Sub.size() <= 3 && std::ranges::all_of(Sub, IsDigit);
}

static FValue MarkedRow(const FValue& Mark, const FValue& Original, const char* Key)
{
	const int64_t Index = Mark.value("orig", int64_t(0));
	FValue Row = Mark.value(Key, FValue());

	if (Row.is_null() && Index >= 0 && static_cast<size_t>(Index) < Original.size())
	{
		Row = Original[static_cast<size_t>(Index)];
	}

	if (Row.is_null())
	{
		Row = {{"values", FValue::object()}, {"children", nullptr}};
	}

	ApplyMark(Row, Index, true);
	return Row;
}

static FValue ReadAttributes(const FBxmNode& Node, FValue& Columns)
{
	FValue Values = FValue::object();

	for (const FBxmAttribute& Attribute : Node.Attributes)
	{
		Values[Attribute.Name] = Attribute.Value;

		if (std::find(Columns.begin(), Columns.end(), FValue(Attribute.Name)) == Columns.end())
		{
			Columns.push_back(Attribute.Name);
		}
	}

	return Values;
}

static FValue ReadRow(const FBxmNode& Node, FValue& Columns, FValue& ChildColumns)
{
	if (Node.Name != "Seq")
	{
		throw std::runtime_error("Expected a Seq element in the animation track.");
	}

	FValue Children;

	for (const FBxmNode& Child : Node.Children)
	{
		Children.push_back({{"tag", Child.Name}, {"values", ReadAttributes(Child, ChildColumns)}});
	}

	return {{"values", ReadAttributes(Node, Columns)}, {"children", std::move(Children)}};
}

static const FBxmNode& ReadTrack(const FBxmNode& Source)
{
	if (Source.Name != "SeqRoot" || Source.Children.size() != 1 || !Source.Children.front().Name.ends_with("Track"))
	{
		throw std::runtime_error("Expected one animation track inside SeqRoot.");
	}

	return Source.Children.front();
}

static std::string_view Trim(std::string_view Value)
{
	const size_t First = Value.find_first_not_of(" \t\r\n");
	return First == std::string_view::npos ? std::string_view()
										   : Value.substr(First, Value.find_last_not_of(" \t\r\n") - First + 1);
}

static void ValidateName(std::string_view Name)
{
	if (Name.empty() || !IsNameStart(Name.front()) || !std::ranges::all_of(Name, IsNameTail))
	{
		throw std::runtime_error("Invalid track XML name: " + std::string(Name));
	}
}
