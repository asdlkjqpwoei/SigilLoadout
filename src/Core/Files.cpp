#include "Files.h"

#include <Windows.h>
#include <ShlObj.h>
#include <array>
#include <system_error>
#include <yaml-cpp/yaml.h>

static FValue DecodeYaml(const YAML::Node& Node, unsigned Depth);
static void EmitYaml(YAML::Emitter& Emitter, const FValue& Value);
static void ThrowFileError(const FPath& Path, const char* Message, DWORD Code);
static void WriteText(const FPath& Path, std::string_view Text);

FPath FFiles::Executable()
{
	std::vector<wchar_t> Buffer(32768);
	const DWORD Size = GetModuleFileNameW(nullptr, Buffer.data(), static_cast<DWORD>(Buffer.size()));
	if (!Size || Size >= Buffer.size())
	{
		throw std::runtime_error("Cannot resolve the executable path.");
	}

	return FPath(std::wstring_view(Buffer.data(), Size));
}

FPath FFiles::FromUtf8(std::string_view Value)
{
	return FPath(std::u8string_view(reinterpret_cast<const char8_t*>(Value.data()), Value.size()));
}

FPath FFiles::LocalData()
{
	PWSTR Directory = nullptr;
	if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &Directory)))
	{
		throw std::runtime_error("Cannot locate LocalAppData.");
	}

	const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> Owner(Directory, CoTaskMemFree);
	return FPath(Owner.get());
}

std::string FFiles::ToUtf8(const FPath& Value)
{
	const std::u8string Bytes = Value.generic_u8string();
	return std::string(reinterpret_cast<const char*>(Bytes.data()), Bytes.size());
}

FValue FFiles::ParseDocument(std::string_view Input)
{
	if (Input.starts_with("\xEF\xBB\xBF"))
	{
		Input.remove_prefix(3);
	}

	const size_t Start = Input.find_first_not_of(" \r\n\t");
	if (Start != std::string_view::npos && (Input[Start] == '{' || Input[Start] == '['))
	{
		FValue Flow = FValue::parse(Input, nullptr, false);
		if (!Flow.is_discarded())
		{
			return Flow;
		}
	}

	return DecodeYaml(YAML::Load(std::string(Input)), 0);
}

FBytes FFiles::ReadBytes(const FPath& Path, size_t Limit)
{
	const HANDLE Raw = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (Raw == INVALID_HANDLE_VALUE)
	{
		ThrowFileError(Path, "Cannot open", GetLastError());
	}

	const std::unique_ptr<void, decltype(&CloseHandle)> File(Raw, CloseHandle);
	LARGE_INTEGER Length{};
	if (!GetFileSizeEx(File.get(), &Length) || Length.QuadPart < 0 || static_cast<uint64_t>(Length.QuadPart) > Limit)
	{
		throw std::runtime_error("File size exceeds the read limit: " + ToUtf8(Path));
	}

	FBytes Bytes(static_cast<size_t>(Length.QuadPart));
	size_t Offset = 0;
	while (Offset < Bytes.size())
	{
		DWORD Read = 0;
		const DWORD Requested = static_cast<DWORD>(std::min<size_t>(Bytes.size() - Offset, 1u << 30));
		if (!ReadFile(File.get(), Bytes.data() + Offset, Requested, &Read, nullptr) || !Read)
		{
			throw std::runtime_error("Short read from " + ToUtf8(Path));
		}

		Offset += Read;
	}

	return Bytes;
}

FValue FFiles::ReadDocument(const FPath& Path)
{
	try
	{
		const FBytes Bytes = ReadBytes(Path);
		return ParseDocument(std::string_view(reinterpret_cast<const char*>(Bytes.data()), Bytes.size()));
	}
	catch (const std::exception& Error)
	{
		throw std::runtime_error(ToUtf8(Path) + ": " + Error.what());
	}
}

void FFiles::WriteBytes(const FPath& Path, std::span<const uint8_t> Bytes)
{
	if (!Path.parent_path().empty())
	{
		std::filesystem::create_directories(Path.parent_path());
	}

	const FPath Temporary = Path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) +
		L"." + std::to_wstring(GetCurrentThreadId()) + L".tmp";
	const HANDLE File = CreateFileW(Temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		ThrowFileError(Temporary, "Cannot open temporary file", GetLastError());
	}

	size_t Offset = 0;
	DWORD Error = ERROR_SUCCESS;
	while (Offset < Bytes.size())
	{
		const DWORD Size = static_cast<DWORD>(std::min<size_t>(Bytes.size() - Offset, 1u << 30));
		DWORD Written = 0;
		if (!WriteFile(File, Bytes.data() + Offset, Size, &Written, nullptr) || Written != Size)
		{
			Error = Written == Size ? GetLastError() : ERROR_WRITE_FAULT;
			break;
		}

		Offset += Written;
	}

	if (Error == ERROR_SUCCESS && !FlushFileBuffers(File))
	{
		Error = GetLastError();
	}

	CloseHandle(File);
	if (Error == ERROR_SUCCESS && !MoveFileExW(Temporary.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		Error = GetLastError();
	}

	if (Error != ERROR_SUCCESS)
	{
		DeleteFileW(Temporary.c_str());
		ThrowFileError(Path, "Cannot replace file", Error);
	}
}

void FFiles::WriteDocument(const FPath& Path, const FValue& Document)
{
	YAML::Emitter Emitter;
	Emitter.SetOutputCharset(YAML::EscapeNonAscii);
	EmitYaml(Emitter, Document);
	if (!Emitter.good())
	{
		throw std::runtime_error(Emitter.GetLastError());
	}

	WriteText(Path, std::string_view(Emitter.c_str(), Emitter.size()));
}

void FFiles::WriteFlowDocument(const FPath& Path, const FValue& Document)
{
	WriteText(Path, Document.dump(2, ' ', true));
}

static FValue DecodeYaml(const YAML::Node& Node, unsigned Depth)
{
	if (Depth > 64)
	{
		throw std::runtime_error("YAML nesting limit exceeded.");
	}

	if (Node.IsMap())
	{
		FValue Object = FValue::object();
		for (const std::pair<YAML::Node, YAML::Node>& Member : Node)
		{
			const std::string Key = Member.first.as<std::string>();
			if (Object.contains(Key))
			{
				throw std::runtime_error("Duplicate YAML key: " + Key);
			}

			Object[Key] = DecodeYaml(Member.second, Depth + 1);
		}

		return Object;
	}

	if (Node.IsSequence())
	{
		FValue Array = FValue::array();
		for (const YAML::Node& Item : Node)
		{
			Array.push_back(DecodeYaml(Item, Depth + 1));
		}

		return Array;
	}

	if (!Node.IsScalar())
	{
		return nullptr;
	}

	const std::string& Scalar = Node.Scalar();
	if (Node.Tag() != "!" && Node.Tag() != "tag:yaml.org,2002:str")
	{
		const FValue Parsed = FValue::parse(Scalar, nullptr, false);
		if (Parsed.is_boolean() || Parsed.is_number())
		{
			return Parsed;
		}
	}

	return Scalar;
}

static void EmitYaml(YAML::Emitter& Emitter, const FValue& Value)
{
	if (Value.is_object())
	{
		Emitter << YAML::BeginMap;
		for (FValue::const_iterator Item = Value.begin(); Item != Value.end(); ++Item)
		{
			Emitter << YAML::Key << Item.key() << YAML::Value;
			EmitYaml(Emitter, Item.value());
		}

		Emitter << YAML::EndMap;
		return;
	}

	if (Value.is_array())
	{
		bool IsRow = !Value.empty();
		for (const FValue& Item : Value)
		{
			IsRow = IsRow && Item.is_primitive();
		}

		if (IsRow)
		{
			Emitter << YAML::Flow;
		}

		Emitter << YAML::BeginSeq;
		for (const FValue& Item : Value)
		{
			EmitYaml(Emitter, Item);
		}

		Emitter << YAML::EndSeq;
		return;
	}

	if (Value.is_string())
	{
		Emitter << YAML::DoubleQuoted << Value.get_ref<const std::string&>();
	}
	else if (Value.is_number_unsigned())
	{
		Emitter << Value.get<uint64_t>();
	}
	else if (Value.is_number_integer())
	{
		Emitter << Value.get<int64_t>();
	}
	else if (Value.is_number_float())
	{
		Emitter << Value.get<double>();
	}
	else if (Value.is_boolean())
	{
		Emitter << Value.get<bool>();
	}
	else
	{
		Emitter << YAML::Null;
	}
}

static void ThrowFileError(const FPath& Path, const char* Message, DWORD Code)
{
	throw std::system_error(static_cast<int>(Code), std::system_category(), Message + std::string(": ") + FFiles::ToUtf8(Path));
}
static void WriteText(const FPath& Path, std::string_view Text)
{
	std::string Output;
	Output.reserve(Text.size() + 128);
	for (char Character : Text)
	{
		if (Character == '\n')
		{
			Output.push_back('\r');
		}

		Output.push_back(Character);
	}

	Output.append("\r\n");
	FFiles::WriteBytes(Path, std::span(reinterpret_cast<const uint8_t*>(Output.data()), Output.size()));
}
