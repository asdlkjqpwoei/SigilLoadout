#include "Bxm.h"

#include <Windows.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <xmllite.h>

#include <algorithm>
#include <map>
#include <optional>
#include <system_error>

struct FBxmElement
{
	uint16_t ChildCount;
	uint16_t FirstChild;
	uint16_t AttributeCount;
	uint16_t FirstAttribute;
};

class FBxmReader final
{
	public:
		explicit FBxmReader(std::span<const uint8_t> Bytes);

		FBxmNode Read(size_t Index, unsigned Depth);

	protected:
		std::string ReadString(uint16_t Offset) const;

	private:
		std::span<const uint8_t> Strings;
		std::vector<FBxmElement> Elements;
		std::vector<FBxmAttribute> Pairs;
		std::vector<bool> Visited;
};

class FBxmWriter final
{
	public:
		FBytes Encode(const FBxmNode& Root);

	protected:
		void AddChildren(const FBxmNode& Node, size_t Index, unsigned Depth);
		void AddElement(const FBxmNode& Node);
		uint16_t AddString(const std::string& Text);

	private:
		std::vector<FBxmElement> Elements;
		std::vector<FBxmAttribute> Pairs;
		std::map<std::string, uint16_t, std::less<>> Offsets;
		FBytes Strings;
};

static constexpr uint32_t BxmMagic = 0x42584d00;
static constexpr uint32_t XmlMagic = 0x584d4c00;
static constexpr uint16_t EmptyString = 0xffff;
static constexpr unsigned MaxDepth = 64;

static void AppendBigEndian(FBytes& Bytes, uint32_t Value, unsigned Width);
static void AppendEscaped(std::string& Xml, std::string_view Value);
static void AppendNode(std::string& Xml, const FBxmNode& Node, size_t Depth);
static bool IsWhiteSpace(char Character);
static void RequireXml(HRESULT Result);
static FBxmNode ReadXmlNode(IXmlReader& Reader);
static std::string ReadXmlString(
	IXmlReader& Reader, HRESULT (STDMETHODCALLTYPE IXmlReader::*Read)(const WCHAR**, UINT*));
static uint32_t ReadBigEndian(std::span<const uint8_t> Bytes, size_t Offset, unsigned Width);
static uint16_t ReadWord(std::span<const uint8_t> Bytes, size_t Offset);

std::string_view FBxmNode::Attribute(std::string_view Key) const
{
	const std::vector<FBxmAttribute>::const_iterator Attribute =
		std::ranges::find(Attributes, Key, &FBxmAttribute::Name);
	return Attribute == Attributes.end() ? std::string_view() : std::string_view(Attribute->Value);
}

FBxmNode FBxm::Decode(std::span<const uint8_t> Bytes)
{
	return FBxmReader(Bytes).Read(0, 0);
}

FBytes FBxm::Encode(const FBxmNode& Root)
{
	return FBxmWriter().Encode(Root);
}

FBxmNode FBxm::ParseXml(std::string_view Xml)
{
	if (Xml.empty() || Xml.size() > (16u << 20))
	{
		throw std::runtime_error("Invalid track XML size.");
	}

	Microsoft::WRL::ComPtr<IStream> Stream;
	Stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(Xml.data()), static_cast<UINT>(Xml.size())));

	if (!Stream)
	{
		throw std::runtime_error("Cannot open track XML.");
	}

	Microsoft::WRL::ComPtr<IXmlReader> Reader;
	RequireXml(CreateXmlReader(IID_PPV_ARGS(Reader.GetAddressOf()), nullptr));
	RequireXml(Reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
	RequireXml(Reader->SetProperty(XmlReaderProperty_MaxElementDepth, MaxDepth));
	RequireXml(Reader->SetInput(Stream.Get()));
	std::optional<FBxmNode> Root;
	std::vector<FBxmNode*> Stack;
	XmlNodeType Type;
	HRESULT Result;
	while ((Result = Reader->Read(&Type)) == S_OK)
	{
		if (Type == XmlNodeType_Element)
		{
			FBxmNode Element = ReadXmlNode(*Reader.Get());
			FBxmNode* Added;

			if (Stack.empty())
			{
				if (Root)
				{
					throw std::runtime_error("Track XML contains multiple roots.");
				}

				Added = &Root.emplace(std::move(Element));
			}
			else
			{
				Added = &Stack.back()->Children.emplace_back(std::move(Element));
			}

			if (!Reader->IsEmptyElement())
			{
				Stack.push_back(Added);
			}
		}
		else if (Type == XmlNodeType_EndElement)
		{
			Stack.pop_back();
		}
		else if ((Type == XmlNodeType_Text || Type == XmlNodeType_CDATA) && !Stack.empty())
		{
			std::string Value = ReadXmlString(*Reader.Get(), &IXmlReader::GetValue);

			if (!std::ranges::all_of(Value, IsWhiteSpace))
			{
				Stack.back()->Text = std::move(Value);
			}
		}
	}

	RequireXml(Result);

	if (!Root || !Stack.empty())
	{
		throw std::runtime_error("Track XML does not contain a complete document.");
	}

	return std::move(*Root);
}

std::string FBxm::WriteXml(const FBxmNode& Root)
{
	std::string Xml;
	AppendNode(Xml, Root, 0);
	return Xml;
}

FBxmReader::FBxmReader(std::span<const uint8_t> Bytes)
{
	if (Bytes.size() < 16)
	{
		throw std::runtime_error("Truncated BXM header.");
	}

	const uint32_t Magic = ReadBigEndian(Bytes, 0, 4);
	const size_t ElementCount = ReadWord(Bytes, 8);
	const size_t PairCount = ReadWord(Bytes, 10);
	const size_t PairStart = 16 + ElementCount * 8;
	const size_t StringStart = PairStart + PairCount * 4;
	const size_t StringSize = ReadBigEndian(Bytes, 12, 4);

	if ((Magic != BxmMagic && Magic != XmlMagic) || !ElementCount || !PairCount || StringStart > Bytes.size() ||
		StringSize > Bytes.size() - StringStart)
	{
		throw std::runtime_error("Invalid BXM header.");
	}

	Strings = Bytes.subspan(StringStart, StringSize);
	Elements.reserve(ElementCount);
	Pairs.reserve(PairCount);
	Visited.resize(ElementCount);

	for (size_t Offset = 16; Offset < PairStart; Offset += 8)
	{
		Elements.push_back({ReadWord(Bytes, Offset),
			ReadWord(Bytes, Offset + 2),
			ReadWord(Bytes, Offset + 4),
			ReadWord(Bytes, Offset + 6)});
	}

	for (size_t Offset = PairStart; Offset < StringStart; Offset += 4)
	{
		Pairs.push_back({ReadString(ReadWord(Bytes, Offset)), ReadString(ReadWord(Bytes, Offset + 2))});
	}
}

FBxmNode FBxmReader::Read(size_t Index, unsigned Depth)
{
	if (Index >= Elements.size() || Visited[Index] || Depth > MaxDepth)
	{
		throw std::runtime_error("Invalid BXM element tree.");
	}

	Visited[Index] = true;
	const FBxmElement& Entry = Elements[Index];
	const size_t AttributeEnd = static_cast<size_t>(Entry.FirstAttribute) + 1 + Entry.AttributeCount;
	const size_t ChildEnd = static_cast<size_t>(Entry.FirstChild) + Entry.ChildCount;

	if (AttributeEnd > Pairs.size() || (Entry.ChildCount && ChildEnd > Elements.size()))
	{
		throw std::runtime_error("A BXM element references data outside its table.");
	}

	const FBxmAttribute& Main = Pairs[Entry.FirstAttribute];
	FBxmNode Result{Main.Name, Main.Value, {}, {}};
	Result.Attributes.assign(Pairs.begin() + Entry.FirstAttribute + 1, Pairs.begin() + AttributeEnd);
	Result.Children.reserve(Entry.ChildCount);

	for (size_t Child = Entry.FirstChild; Child < ChildEnd; ++Child)
	{
		Result.Children.push_back(Read(Child, Depth + 1));
	}

	return Result;
}

std::string FBxmReader::ReadString(uint16_t Offset) const
{
	if (Offset == EmptyString)
	{
		return {};
	}

	if (Offset >= Strings.size())
	{
		throw std::runtime_error("Invalid BXM string offset.");
	}

	const std::span<const uint8_t> Text = Strings.subspan(Offset);
	const std::span<const uint8_t>::iterator End = std::ranges::find(Text, uint8_t(0));

	if (End == Text.end())
	{
		throw std::runtime_error("Unterminated BXM string.");
	}

	return std::string(reinterpret_cast<const char*>(Text.data()), End - Text.begin());
}

FBytes FBxmWriter::Encode(const FBxmNode& Root)
{
	AddElement(Root);
	AddChildren(Root, 0, 0);
	FBytes PairBytes;
	PairBytes.reserve(Pairs.size() * 4);

	for (const FBxmAttribute& Pair : Pairs)
	{
		AppendBigEndian(PairBytes, AddString(Pair.Name), 2);
		AppendBigEndian(PairBytes, Pair.Value.empty() ? EmptyString : AddString(Pair.Value), 2);
	}

	FBytes Bytes;
	Bytes.reserve(16 + Elements.size() * 8 + PairBytes.size() + Strings.size());
	AppendBigEndian(Bytes, BxmMagic, 4);
	AppendBigEndian(Bytes, 0, 4);
	AppendBigEndian(Bytes, static_cast<uint32_t>(Elements.size()), 2);
	AppendBigEndian(Bytes, static_cast<uint32_t>(Pairs.size()), 2);
	AppendBigEndian(Bytes, static_cast<uint32_t>(Strings.size()), 4);

	for (const FBxmElement& Element : Elements)
	{
		AppendBigEndian(Bytes, Element.ChildCount, 2);
		AppendBigEndian(Bytes, Element.FirstChild, 2);
		AppendBigEndian(Bytes, Element.AttributeCount, 2);
		AppendBigEndian(Bytes, Element.FirstAttribute, 2);
	}

	Bytes.insert(Bytes.end(), PairBytes.begin(), PairBytes.end());
	Bytes.insert(Bytes.end(), Strings.begin(), Strings.end());
	return Bytes;
}

void FBxmWriter::AddChildren(const FBxmNode& Node, size_t Index, unsigned Depth)
{
	if (Depth > MaxDepth)
	{
		throw std::runtime_error("BXM nesting limit exceeded.");
	}

	const size_t First = Elements.size();
	Elements[Index].FirstChild = static_cast<uint16_t>(First);

	for (const FBxmNode& Child : Node.Children)
	{
		AddElement(Child);
	}

	for (size_t Child = 0; Child < Node.Children.size(); ++Child)
	{
		AddChildren(Node.Children[Child], First + Child, Depth + 1);
	}
}

void FBxmWriter::AddElement(const FBxmNode& Node)
{
	if (Elements.size() == EmptyString || Node.Children.size() > EmptyString ||
		Node.Attributes.size() >= EmptyString - Pairs.size())
	{
		throw std::runtime_error("BXM element or attribute table is too large.");
	}

	Elements.push_back({static_cast<uint16_t>(Node.Children.size()),
		0,
		static_cast<uint16_t>(Node.Attributes.size()),
		static_cast<uint16_t>(Pairs.size())});
	Pairs.push_back({Node.Name, Node.Text});
	Pairs.insert(Pairs.end(), Node.Attributes.begin(), Node.Attributes.end());
}

uint16_t FBxmWriter::AddString(const std::string& Text)
{
	if (const std::map<std::string, uint16_t, std::less<>>::const_iterator Existing = Offsets.find(Text);
		Existing != Offsets.end())
	{
		return Existing->second;
	}

	if (Strings.size() >= EmptyString || Text.size() >= EmptyString || Text.find('\0') != std::string::npos)
	{
		throw std::runtime_error("Invalid or oversized BXM string table.");
	}

	const uint16_t Offset = static_cast<uint16_t>(Strings.size());
	Offsets.emplace(Text, Offset);
	Strings.insert(Strings.end(), Text.begin(), Text.end());
	Strings.push_back(0);
	return Offset;
}

static void AppendBigEndian(FBytes& Bytes, uint32_t Value, unsigned Width)
{
	for (unsigned Remaining = Width; Remaining > 0; --Remaining)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> ((Remaining - 1) * 8)));
	}
}

static void AppendEscaped(std::string& Xml, std::string_view Value)
{
	for (char Character : Value)
	{
		switch (Character)
		{
			case '&':
			{
				Xml += "&amp;";
				break;
			}
			case '<':
			{
				Xml += "&lt;";
				break;
			}
			case '>':
			{
				Xml += "&gt;";
				break;
			}
			case '"':
			{
				Xml += "&quot;";
				break;
			}
			case '\t':
			{
				Xml += "&#9;";
				break;
			}
			case '\n':
			{
				Xml += "&#10;";
				break;
			}
			case '\r':
			{
				Xml += "&#13;";
				break;
			}
			default:
			{
				Xml.push_back(Character);
				break;
			}
		}
	}
}

static void AppendNode(std::string& Xml, const FBxmNode& Node, size_t Depth)
{
	Xml.append(Depth, '\t');
	Xml += '<' + Node.Name;

	for (const FBxmAttribute& Attribute : Node.Attributes)
	{
		Xml += ' ' + Attribute.Name + "=\"";
		AppendEscaped(Xml, Attribute.Value);
		Xml += '"';
	}

	if (Node.Children.empty() && Node.Text.empty())
	{
		Xml += " />\r\n";
		return;
	}

	Xml += '>';
	AppendEscaped(Xml, Node.Text);

	if (!Node.Children.empty())
	{
		Xml += "\r\n";

		for (const FBxmNode& Child : Node.Children)
		{
			AppendNode(Xml, Child, Depth + 1);
		}

		Xml.append(Depth, '\t');
	}

	Xml += "</" + Node.Name + ">\r\n";
}

static bool IsWhiteSpace(char Character)
{
	return Character == ' ' || Character == '\t' || Character == '\r' || Character == '\n';
}

static void RequireXml(HRESULT Result)
{
	if (FAILED(Result))
	{
		throw std::system_error(Result, std::system_category(), "Cannot parse track XML");
	}
}

static FBxmNode ReadXmlNode(IXmlReader& Reader)
{
	FBxmNode Node{ReadXmlString(Reader, &IXmlReader::GetLocalName), {}, {}, {}};
	HRESULT Attribute = Reader.MoveToFirstAttribute();
	while (Attribute == S_OK)
	{
		Node.Attributes.push_back(
			{ReadXmlString(Reader, &IXmlReader::GetLocalName), ReadXmlString(Reader, &IXmlReader::GetValue)});
		Attribute = Reader.MoveToNextAttribute();
	}

	RequireXml(Attribute);
	RequireXml(Reader.MoveToElement());
	return Node;
}

static std::string ReadXmlString(
	IXmlReader& Reader, HRESULT (STDMETHODCALLTYPE IXmlReader::*Read)(const WCHAR**, UINT*))
{
	const WCHAR* Data;
	UINT Length;
	RequireXml((Reader.*Read)(&Data, &Length));

	if (!Length)
	{
		return {};
	}

	const int Count = static_cast<int>(Length);
	const int Bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Data, Count, nullptr, 0, nullptr, nullptr);

	if (!Bytes)
	{
		throw std::runtime_error("Invalid Unicode in track XML.");
	}

	std::string Text(Bytes, '\0');
	WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Data, Count, Text.data(), Bytes, nullptr, nullptr);
	return Text;
}

static uint32_t ReadBigEndian(std::span<const uint8_t> Bytes, size_t Offset, unsigned Width)
{
	uint32_t Value = 0;

	for (unsigned Index = 0; Index < Width; ++Index)
	{
		Value = (Value << 8) | Bytes[Offset + Index];
	}

	return Value;
}

static uint16_t ReadWord(std::span<const uint8_t> Bytes, size_t Offset)
{
	return static_cast<uint16_t>(ReadBigEndian(Bytes, Offset, 2));
}
