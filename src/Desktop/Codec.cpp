#include "Codec.h"

#include <array>
#include <system_error>

static void Close(HANDLE& Value) noexcept;
static void RequireWin32(BOOL Success, const char* Operation);

FCodec::FCodec(FPath Executable)
	: Executable(std::move(Executable))
{
}

FCodec::~FCodec()
{
	Stop();
}

FValue FCodec::Call(std::string_view Method, const FValue& Arguments)
{
	if (!IsRunning())
	{
		Start();
	}

	try
	{
		SendMessage({{"method", Method}, {"args", Arguments}});
		const FValue Reply = FValue::parse(ReadMessage());
		if (Reply.contains("error"))
		{
			throw std::runtime_error(Reply.at("error").get<std::string>());
		}

		return Reply.at("data");
	}
	catch (const std::system_error&)
	{
		Stop();
		throw;
	}
}

void FCodec::Start()
{
	if (IsRunning())
	{
		return;
	}

	SECURITY_ATTRIBUTES Inheritable{sizeof(Inheritable), nullptr, TRUE};
	HANDLE ChildInput = nullptr;
	HANDLE ChildOutput = nullptr;
	HANDLE ChildLog = nullptr;
	try
	{
		RequireWin32(CreatePipe(&ChildInput, &WritePipe, &Inheritable, 0), "Cannot create action input pipe");
		RequireWin32(CreatePipe(&ReadPipe, &ChildOutput, &Inheritable, 0), "Cannot create action output pipe");
		RequireWin32(SetHandleInformation(WritePipe, HANDLE_FLAG_INHERIT, 0), "Cannot configure action input pipe");
		RequireWin32(SetHandleInformation(ReadPipe, HANDLE_FLAG_INHERIT, 0), "Cannot configure action output pipe");

		ChildLog = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable, OPEN_EXISTING, 0, nullptr);
		RequireWin32(ChildLog != INVALID_HANDLE_VALUE, "Cannot open action diagnostic stream");

		Job = CreateJobObjectW(nullptr, nullptr);
		RequireWin32(Job != nullptr, "Cannot create an action process job");
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
		Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		RequireWin32(SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)), "Cannot set action process limits");

		STARTUPINFOW Startup{};
		Startup.cb = sizeof(Startup);
		Startup.dwFlags = STARTF_USESTDHANDLES;
		Startup.hStdInput = ChildInput;
		Startup.hStdOutput = ChildOutput;
		Startup.hStdError = ChildLog;

		PROCESS_INFORMATION Child{};
		std::wstring Command = L"\"" + Executable.wstring() + L"\"";
		RequireWin32(CreateProcessW(Executable.c_str(), Command.data(), nullptr, nullptr, TRUE,
			CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, Executable.parent_path().c_str(), &Startup, &Child),
			"Cannot start SigilActionCodec");
		Process = Child.hProcess;
		const BOOL Assigned = AssignProcessToJobObject(Job, Process);
		if (!Assigned)
		{
			TerminateProcess(Process, 1);
		}

		const DWORD Resumed = Assigned ? ResumeThread(Child.hThread) : static_cast<DWORD>(-1);
		CloseHandle(Child.hThread);
		RequireWin32(Resumed != static_cast<DWORD>(-1), "Cannot start the action process job");
	}
	catch (...)
	{
		Close(ChildInput);
		Close(ChildOutput);
		Close(ChildLog);
		Stop();
		throw;
	}

	Close(ChildInput);
	Close(ChildOutput);
	Close(ChildLog);
}

void FCodec::Stop() noexcept
{
	Close(WritePipe);
	if (Process && WaitForSingleObject(Process, 300) == WAIT_TIMEOUT)
	{
		Close(Job);
	}

	Close(ReadPipe);
	Close(Process);
	Close(Job);
	Received.clear();
}

std::string FCodec::ReadMessage()
{
	std::array<char, 16384> Buffer{};
	size_t End = Received.find('\n');
	while (End == std::string::npos)
	{
		DWORD Size = 0;
		RequireWin32(ReadFile(ReadPipe, Buffer.data(), static_cast<DWORD>(Buffer.size()), &Size, nullptr) && Size,
			"SigilActionCodec closed its output pipe");
		if (Received.size() + Size > 32u * 1024u * 1024u)
		{
			Stop();
			throw std::runtime_error("Action response exceeds the configured size limit.");
		}

		const size_t Start = Received.size();
		Received.append(Buffer.data(), Size);
		End = Received.find('\n', Start);
	}

	std::string Reply = Received.substr(0, End);
	Received.erase(0, End + 1);
	return Reply;
}

void FCodec::SendMessage(const FValue& Request)
{
	const std::string Data = Request.dump() + "\n";
	size_t Offset = 0;
	while (Offset < Data.size())
	{
		DWORD Written = 0;
		const DWORD Remaining = static_cast<DWORD>(std::min<size_t>(Data.size() - Offset, 1u << 20));
		RequireWin32(WriteFile(WritePipe, Data.data() + Offset, Remaining, &Written, nullptr) && Written, "Cannot send action request");
		Offset += Written;
	}
}

static void Close(HANDLE& Value) noexcept
{
	if (Value && Value != INVALID_HANDLE_VALUE)
	{
		CloseHandle(Value);
	}

	Value = nullptr;
}

static void RequireWin32(BOOL Success, const char* Operation)
{
	if (!Success)
	{
		throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), Operation);
	}
}
