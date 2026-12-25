#include "MessagePack.h"

#include <bit>
#include <charconv>
#include <cmath>

static void AppendNumber(FBytes& Output, uint64_t Number, size_t Width);
static void EncodeString(std::string_view Value, uint8_t OriginalTag, FBytes& Output);
static std::string FormatBinaryText(const FMessageNode& Node, const FBytes& Bytes);
static std::string JoinFieldPath(std::string_view Path, std::string_view Name);

FMessagePack::FMessagePack(FBytes Bytes) : Bytes(std::move(Bytes))
{
	size_t Position = 0;
	AddNode(Position, 0);

	if (Position != this->Bytes.size())
	{
		throw std::runtime_error("Unexpected trailing bytes in the MessagePack table.");
	}
}

std::vector<FMessageField> FMessagePack::Fields(bool IncludeEmpty) const
{
	std::vector<FMessageField> Result;
	AddFields(0, {}, IncludeEmpty, Result);
	return Result;
}

std::optional<size_t> FMessagePack::FindKey(size_t Index, std::string_view Name) const
{
	const FMessageNode& Map = GetNode(Index);

	if (Map.Type == EMessageType::Map)
	{
		for (size_t Key = Index + 1; Key < Map.Next;)
		{
			const size_t Field = GetNode(Key).Next;

			if (Text(Key) == Name)
			{
				return Field;
			}

			Key = GetNode(Field).Next;
		}
	}

	return {};
}

bool FMessagePack::Matches(const FMessagePack& Other) const
{
	return Matches(0, Other, 0);
}

bool FMessagePack::Matches(size_t Index, const FMessagePack& Other, size_t OtherIndex) const
{
	const size_t End = GetNode(Index).Next;

	if (End - Index != Other.GetNode(OtherIndex).Next - OtherIndex)
	{
		return false;
	}

	for (; Index < End; ++Index, ++OtherIndex)
	{
		const FMessageNode& Left = Nodes[Index];
		const FMessageNode& Right = Other.Nodes[OtherIndex];

		if (Left.Type != Right.Type || Left.Next - Index != Right.Next - OtherIndex ||
			Text(Index) != Other.Text(OtherIndex))
		{
			return false;
		}

		if (Left.Type == EMessageType::Float &&
			(Left.Length != Right.Length ||
				ReadNumber(Left.Payload, Left.Length) != Other.ReadNumber(Right.Payload, Right.Length)))
		{
			return false;
		}
	}

	return true;
}

FBytes FMessagePack::ReplaceScalars(const std::map<size_t, std::string>& Replacements) const
{
	// Splice replacements into the original bytes to preserve duplicate keys and wire widths.
	FBytes Result;
	Result.reserve(Bytes.size());
	size_t Position = 0;

	for (const std::pair<const size_t, std::string>& Replacement : Replacements)
	{
		const FMessageNode& Node = GetNode(Replacement.first);

		if (Node.Start < Position)
		{
			throw std::runtime_error("MessagePack edits overlap.");
		}

		Result.insert(Result.end(), Bytes.data() + Position, Bytes.data() + Node.Start);
		EncodeScalar(Replacement.first, Replacement.second, Result);
		Position = Node.End;
	}

	Result.insert(Result.end(), Bytes.data() + Position, Bytes.data() + Bytes.size());
	return Result;
}

std::string FMessagePack::Text(size_t Index) const
{
	const FMessageNode& Node = GetNode(Index);
	switch (Node.Type)
	{
		case EMessageType::Array:
		{
			return "[]";
		}
		case EMessageType::Binary:
		{
			return FormatBinaryText(Node, Bytes);
		}
		case EMessageType::Extension:
		{
			return FormatBinaryText(Node, Bytes);
		}
		case EMessageType::Boolean:
		{
			return Node.Tag == 0xc3 ? "true" : "false";
		}
		case EMessageType::Float:
		{
			const uint64_t Bits = ReadNumber(Node.Payload, Node.Length);
			const double Number =
				Node.Length == 4 ? std::bit_cast<float>(static_cast<uint32_t>(Bits)) : std::bit_cast<double>(Bits);

			if (std::isnan(Number))
			{
				return "NaN";
			}

			if (std::isinf(Number))
			{
				return Number < 0 ? "-Inf" : "+Inf";
			}

			char Buffer[64]{};
			const std::to_chars_result Format = Node.Length == 4
				? std::to_chars(Buffer, Buffer + sizeof(Buffer), std::bit_cast<float>(static_cast<uint32_t>(Bits)))
				: std::to_chars(Buffer, Buffer + sizeof(Buffer), std::bit_cast<double>(Bits));
			return std::string(Buffer, Format.ptr);
		}
		case EMessageType::Map:
		{
			return "{}";
		}
		case EMessageType::Nil:
		{
			return "null";
		}
		case EMessageType::Signed:
		{
			if (Node.Length == 0)
			{
				return std::to_string(static_cast<int8_t>(Node.Tag));
			}

			const uint64_t Bits = ReadNumber(Node.Payload, Node.Length);
			const unsigned Shift = static_cast<unsigned>((8 - Node.Length) * 8);
			return std::to_string(std::bit_cast<int64_t>(Bits << Shift) >> Shift);
		}
		case EMessageType::String:
		{
			return std::string(reinterpret_cast<const char*>(Bytes.data() + Node.Payload), Node.Length);
		}
		case EMessageType::Unsigned:
		{
			return std::to_string(Node.Length == 0 ? Node.Tag : ReadNumber(Node.Payload, Node.Length));
		}
	}

	throw std::runtime_error("Unsupported MessagePack field type.");
}

void FMessagePack::AddFields(
	size_t Index, std::string Path, bool IncludeEmpty, std::vector<FMessageField>& Output) const
{
	const FMessageNode& Node = GetNode(Index);

	if (Node.Type != EMessageType::Array && Node.Type != EMessageType::Map)
	{
		Output.push_back({std::move(Path), Index});
		return;
	}

	if (Node.Next == Index + 1 && IncludeEmpty)
	{
		Output.push_back({std::move(Path), Index});
		return;
	}

	std::map<std::string, size_t, std::less<>> Seen;
	size_t Element = 0;

	for (size_t Child = Index + 1; Child < Node.Next; Child = GetNode(Child).Next)
	{
		std::string Key;

		if (Node.Type == EMessageType::Map)
		{
			Key = Text(Child);
			const size_t Count = Seen[Key]++;

			if (Count != 0)
			{
				Key += '#' + std::to_string(Count);
			}

			Child = GetNode(Child).Next;
		}
		else
		{
			Key = std::to_string(Element++);
		}

		AddFields(Child, JoinFieldPath(Path, Key), IncludeEmpty, Output);
	}
}

void FMessagePack::AddNode(size_t& Position, unsigned Depth)
{
	if (Depth > 96 || Position >= Bytes.size() || Nodes.size() >= 1000000)
	{
		throw std::runtime_error("The MessagePack table is truncated or exceeds the supported size.");
	}

	const size_t Start = Position++;
	const uint8_t Tag = Bytes[Start];
	EMessageType Type = EMessageType::Nil;
	size_t Length = 0;
	size_t LengthWidth = 0;

	if (Tag < 0x80)
	{
		Type = EMessageType::Unsigned;
	}
	else if (Tag >= 0xe0)
	{
		Type = EMessageType::Signed;
	}
	else if (Tag < 0xc0)
	{
		Type = Tag >= 0xa0 ? EMessageType::String : (Tag >= 0x90 ? EMessageType::Array : EMessageType::Map);
		Length = Tag & (Type == EMessageType::String ? 31u : 15u);
	}
	else
	{
		switch (Tag)
		{
			case 0xc0:
			{
				break;
			}
			case 0xc2:
			{
				Type = EMessageType::Boolean;
				break;
			}
			case 0xc3:
			{
				Type = EMessageType::Boolean;
				break;
			}
			case 0xc4:
			{
				Type = EMessageType::Binary;
				LengthWidth = 1;
				break;
			}
			case 0xc5:
			{
				Type = EMessageType::Binary;
				LengthWidth = 2;
				break;
			}
			case 0xc6:
			{
				Type = EMessageType::Binary;
				LengthWidth = 4;
				break;
			}
			case 0xc7:
			{
				Type = EMessageType::Extension;
				LengthWidth = 1;
				break;
			}
			case 0xc8:
			{
				Type = EMessageType::Extension;
				LengthWidth = 2;
				break;
			}
			case 0xc9:
			{
				Type = EMessageType::Extension;
				LengthWidth = 4;
				break;
			}
			case 0xca:
			{
				Type = EMessageType::Float;
				Length = 4;
				break;
			}
			case 0xcb:
			{
				Type = EMessageType::Float;
				Length = 8;
				break;
			}
			case 0xcc:
			{
				Type = EMessageType::Unsigned;
				Length = 1;
				break;
			}
			case 0xcd:
			{
				Type = EMessageType::Unsigned;
				Length = 2;
				break;
			}
			case 0xce:
			{
				Type = EMessageType::Unsigned;
				Length = 4;
				break;
			}
			case 0xcf:
			{
				Type = EMessageType::Unsigned;
				Length = 8;
				break;
			}
			case 0xd0:
			{
				Type = EMessageType::Signed;
				Length = 1;
				break;
			}
			case 0xd1:
			{
				Type = EMessageType::Signed;
				Length = 2;
				break;
			}
			case 0xd2:
			{
				Type = EMessageType::Signed;
				Length = 4;
				break;
			}
			case 0xd3:
			{
				Type = EMessageType::Signed;
				Length = 8;
				break;
			}
			case 0xd4:
			{
				Type = EMessageType::Extension;
				Length = 2;
				break;
			}
			case 0xd5:
			{
				Type = EMessageType::Extension;
				Length = 3;
				break;
			}
			case 0xd6:
			{
				Type = EMessageType::Extension;
				Length = 5;
				break;
			}
			case 0xd7:
			{
				Type = EMessageType::Extension;
				Length = 9;
				break;
			}
			case 0xd8:
			{
				Type = EMessageType::Extension;
				Length = 17;
				break;
			}
			case 0xd9:
			{
				Type = EMessageType::String;
				LengthWidth = 1;
				break;
			}
			case 0xda:
			{
				Type = EMessageType::String;
				LengthWidth = 2;
				break;
			}
			case 0xdb:
			{
				Type = EMessageType::String;
				LengthWidth = 4;
				break;
			}
			case 0xdc:
			{
				Type = EMessageType::Array;
				LengthWidth = 2;
				break;
			}
			case 0xdd:
			{
				Type = EMessageType::Array;
				LengthWidth = 4;
				break;
			}
			case 0xde:
			{
				Type = EMessageType::Map;
				LengthWidth = 2;
				break;
			}
			case 0xdf:
			{
				Type = EMessageType::Map;
				LengthWidth = 4;
				break;
			}
			default:
			{
				throw std::runtime_error("Unsupported MessagePack value prefix.");
			}
		}
	}

	if (LengthWidth != 0)
	{
		Length = static_cast<size_t>(ReadNumber(Position, LengthWidth));

		if (Type == EMessageType::Extension)
		{
			++Length;
		}

		Position += LengthWidth;
	}

	const size_t Index = Nodes.size();
	Nodes.push_back({Type, Tag, Start, Position, Length, 0, 0});

	if (Type == EMessageType::Array || Type == EMessageType::Map)
	{
		const size_t Count = Length * (Type == EMessageType::Map ? 2 : 1);

		if (Count > Bytes.size() - Position)
		{
			throw std::runtime_error("A MessagePack collection exceeds the table length.");
		}

		for (size_t Child = 0; Child < Count; ++Child)
		{
			AddNode(Position, Depth + 1);
		}
	}
	else
	{
		if (Length > Bytes.size() - Position)
		{
			throw std::runtime_error("A MessagePack value exceeds the table length.");
		}

		Position += Length;
	}

	Nodes[Index].Next = Nodes.size();
	Nodes[Index].End = Position;
}

void FMessagePack::EncodeScalar(size_t Index, std::string_view Value, FBytes& Output) const
{
	const FMessageNode& Node = GetNode(Index);

	if (Node.Type == EMessageType::Array)
	{
		const FValue Items = FValue::parse(Value);

		if (!Items.is_array() || Items.size() > UINT32_MAX)
		{
			throw std::runtime_error("An action array must contain a list of strings.");
		}

		if (Node.Tag < 0xdc && Items.size() <= 15)
		{
			Output.push_back(static_cast<uint8_t>(0x90u | Items.size()));
		}
		else if (Node.Tag <= 0xdc && Items.size() <= UINT16_MAX)
		{
			Output.push_back(0xdc);
			AppendNumber(Output, Items.size(), 2);
		}
		else
		{
			Output.push_back(0xdd);
			AppendNumber(Output, Items.size(), 4);
		}

		size_t Child = Index + 1;

		for (const FValue& Item : Items)
		{
			uint8_t Tag = 0xa0;

			if (Child < Node.Next)
			{
				const FMessageNode& Previous = GetNode(Child);

				if (Previous.Type == EMessageType::String)
				{
					Tag = Previous.Tag;
				}

				Child = Previous.Next;
			}

			EncodeString(Item.get_ref<const std::string&>(), Tag, Output);
		}

		return;
	}

	if (Node.Type == EMessageType::Boolean)
	{
		const size_t First = Value.find_first_not_of(" \t\r\n");
		const std::string_view Clean = First == std::string_view::npos
			? std::string_view()
			: Value.substr(First, Value.find_last_not_of(" \t\r\n") - First + 1);

		if (Clean != "true" && Clean != "false")
		{
			throw std::runtime_error("A boolean field must be true or false.");
		}

		Output.push_back(Clean == "true" ? 0xc3 : 0xc2);
		return;
	}

	if (Node.Type != EMessageType::String)
	{
		throw std::runtime_error("This MessagePack field cannot be edited as a string.");
	}

	EncodeString(Value, Node.Tag, Output);
}

uint64_t FMessagePack::ReadNumber(size_t Position, size_t Width) const
{
	if (Position > Bytes.size() || Width > Bytes.size() - Position)
	{
		throw std::runtime_error("A MessagePack number exceeds the table length.");
	}

	uint64_t Result = 0;

	for (size_t Offset = 0; Offset < Width; ++Offset)
	{
		Result = (Result << 8) | Bytes[Position + Offset];
	}

	return Result;
}

static void AppendNumber(FBytes& Output, uint64_t Number, size_t Width)
{
	while (Width != 0)
	{
		--Width;
		Output.push_back(static_cast<uint8_t>(Number >> (8 * Width)));
	}
}

static void EncodeString(std::string_view Value, uint8_t OriginalTag, FBytes& Output)
{
	if (Value.size() > UINT32_MAX)
	{
		throw std::runtime_error("A MessagePack string exceeds the maximum size.");
	}

	if (OriginalTag < 0xd9 && Value.size() <= 31)
	{
		Output.push_back(static_cast<uint8_t>(0xa0u | Value.size()));
	}
	else if (OriginalTag <= 0xd9 && Value.size() <= UINT8_MAX)
	{
		Output.push_back(0xd9);
		AppendNumber(Output, Value.size(), 1);
	}
	else if (OriginalTag <= 0xda && Value.size() <= UINT16_MAX)
	{
		Output.push_back(0xda);
		AppendNumber(Output, Value.size(), 2);
	}
	else
	{
		Output.push_back(0xdb);
		AppendNumber(Output, Value.size(), 4);
	}

	Output.insert(Output.end(), Value.begin(), Value.end());
}

static std::string FormatBinaryText(const FMessageNode& Node, const FBytes& Bytes)
{
	static constexpr char Hex[] = "0123456789abcdef";
	std::string Result = "0x";
	Result.reserve(Node.Length * 2 + 4);

	if (Node.Type == EMessageType::Extension)
	{
		Result.push_back(Hex[Node.Tag >> 4]);
		Result.push_back(Hex[Node.Tag & 15]);
	}

	for (size_t Offset = 0; Offset < Node.Length; ++Offset)
	{
		const uint8_t Byte = Bytes[Node.Payload + Offset];
		Result.push_back(Hex[Byte >> 4]);
		Result.push_back(Hex[Byte & 15]);
	}

	return Result;
}

static std::string JoinFieldPath(std::string_view Path, std::string_view Name)
{
	std::string Result(Path);

	if (!Path.empty())
	{
		Result += '.';
	}

	Result += Name;
	return Result;
}
