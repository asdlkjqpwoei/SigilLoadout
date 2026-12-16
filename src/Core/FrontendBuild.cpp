#include "FrontendBuild.h"

#include <quickjs.h>

#include <algorithm>
#include <iostream>
#include <memory>

class FFrontendScript final
{
	public:
		FFrontendScript();

		void Configure(const FValue& Paths);
		void Evaluate(std::string_view Code, std::string_view Name);
		void Load(const FPath& Script);
		void WaitForBuild();

	protected:
		void Define(const char* Name, JSCFunction* Function, int Count);

	private:
		std::unique_ptr<JSRuntime, decltype(&JS_FreeRuntime)> Runtime;
		std::unique_ptr<JSContext, decltype(&JS_FreeContext)> Context;
};

static JSValue CopyFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue FileExists(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue ListFiles(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue ResolvePath(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue ReadFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue WriteFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);
static JSValue ReportWarning(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments);

static void CheckArguments(int Count, int Required);
static std::string FormatError(JSContext* Context, JSValueConst Error);
static FPath PathArgument(JSContext* Context, JSValueConst Value);
static std::string PathText(const FPath& Path);
static std::string ReadText(const FPath& Path);
static std::string StringArgument(JSContext* Context, JSValueConst Value);
static void ThrowScriptError(JSContext* Context);

void FFrontendBuild::Build(
	const FPath& Source, const FPath& Integration, const FPath& Packages, const FPath& Workspace, const FPath& Output)
{
	std::filesystem::create_directories(Workspace);
	std::filesystem::create_directories(Output);
	const FValue Index = FFiles::ReadDocument(Packages / "packages.json");
	FFrontendScript Script;
	Script.Configure({{"source", PathText(Source)},
		{"integration", PathText(Integration)},
		{"packages", PathText(Packages)},
		{"workspace", PathText(Workspace)},
		{"output", PathText(Output)},
		{"index", Index}});
	Script.Load(
		Packages / FFiles::FromUtf8(Index.at("typescript").get_ref<const std::string&>()) / "lib/typescript.js");
	Script.Load(
		Packages / FFiles::FromUtf8(Index.at("rollup").get_ref<const std::string&>()) / "dist/rollup.browser.js");
	Script.Load(Packages / FFiles::FromUtf8(Index.at("terser").get_ref<const std::string&>()) / "dist/bundle.min.js");
	Script.Load(Integration / "Prepare.mjs");
	Script.Load(Integration / "BuildFrontend.js");
	Script.WaitForBuild();
}

FFrontendScript::FFrontendScript() : Runtime(JS_NewRuntime(), JS_FreeRuntime), Context(nullptr, JS_FreeContext)
{
	if (!Runtime)
	{
		throw std::runtime_error("Cannot create the frontend compiler runtime.");
	}

	// Leave headroom below PrepareAssets' 32 MiB stack reserve for native calls in Debug builds.
	JS_SetMaxStackSize(Runtime.get(), 24u << 20);
	Context.reset(JS_NewContext(Runtime.get()));

	if (!Context)
	{
		throw std::runtime_error("Cannot create the frontend compiler context.");
	}

	Define("copyBuildFile", CopyFile, 2);
	Define("buildFileExists", FileExists, 1);
	Define("listBuildFiles", ListFiles, 1);
	Define("resolveBuildPath", ResolvePath, 2);
	Define("readBuildFile", ReadFile, 1);
	Define("writeBuildFile", WriteFile, 2);
	Define("reportBuildWarning", ReportWarning, 1);
}

void FFrontendScript::Configure(const FValue& Paths)
{
	Evaluate("const build = " + Paths.dump(-1, ' ', true) + ";", "frontend paths");
}

void FFrontendScript::Evaluate(std::string_view Code, std::string_view Name)
{
	const std::string Source(Code);
	const std::string Filename(Name);
	JSValue Result = JS_Eval(Context.get(), Source.c_str(), Source.size(), Filename.c_str(), JS_EVAL_TYPE_GLOBAL);

	if (JS_IsException(Result))
	{
		ThrowScriptError(Context.get());
	}

	JS_FreeValue(Context.get(), Result);
}

void FFrontendScript::Load(const FPath& Script)
{
	Evaluate(ReadText(Script), PathText(Script));
}

void FFrontendScript::WaitForBuild()
{
	JSContext* State = Context.get();
	JSValue Promise =
		JS_Eval(State, "buildFrontend()", sizeof("buildFrontend()") - 1, "frontend build", JS_EVAL_TYPE_GLOBAL);

	if (JS_IsException(Promise))
	{
		ThrowScriptError(State);
	}

	while (JS_PromiseState(State, Promise) == JS_PROMISE_PENDING)
	{
		JSContext* Job = nullptr;
		const int Status = JS_ExecutePendingJob(Runtime.get(), &Job);

		if (Status <= 0)
		{
			JS_FreeValue(State, Promise);

			if (Status < 0)
			{
				ThrowScriptError(Job);
			}

			throw std::runtime_error("The frontend compiler did not finish its work.");
		}
	}

	const bool Passed = JS_PromiseState(State, Promise) == JS_PROMISE_FULFILLED;

	if (!Passed)
	{
		JSValue Error = JS_PromiseResult(State, Promise);
		const std::string Message = FormatError(State, Error);
		JS_FreeValue(State, Error);
		JS_FreeValue(State, Promise);
		throw std::runtime_error(Message);
	}

	JS_FreeValue(State, Promise);
}

void FFrontendScript::Define(const char* Name, JSCFunction* Function, int Count)
{
	JSContext* State = Context.get();
	JSValue Global = JS_GetGlobalObject(State);
	JS_SetPropertyStr(State, Global, Name, JS_NewCFunction(State, Function, Name, Count));
	JS_FreeValue(State, Global);
}

static JSValue CopyFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 2);
		const FPath Output = PathArgument(Context, Arguments[1]);
		std::filesystem::create_directories(Output.parent_path());
		std::filesystem::copy_file(
			PathArgument(Context, Arguments[0]), Output, std::filesystem::copy_options::overwrite_existing);
		return JS_UNDEFINED;
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue FileExists(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 1);
		return JS_NewBool(Context, std::filesystem::is_regular_file(PathArgument(Context, Arguments[0])));
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue ListFiles(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 1);
		std::vector<std::string> Files;

		for (const std::filesystem::directory_entry& Entry :
			std::filesystem::recursive_directory_iterator(PathArgument(Context, Arguments[0])))
		{
			if (Entry.is_regular_file())
			{
				Files.push_back(PathText(Entry.path()));
			}
		}

		std::ranges::sort(Files);
		JSValue List = JS_NewArray(Context);

		for (uint32_t Index = 0; Index < Files.size(); ++Index)
		{
			JS_SetPropertyUint32(Context, List, Index, JS_NewString(Context, Files[Index].c_str()));
		}

		return List;
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue ResolvePath(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 2);
		const FPath Path = PathArgument(Context, Arguments[0]) / PathArgument(Context, Arguments[1]);
		return JS_NewString(Context, PathText(Path.lexically_normal()).c_str());
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue ReadFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 1);
		const std::string Text = ReadText(PathArgument(Context, Arguments[0]));
		return JS_NewStringLen(Context, Text.data(), Text.size());
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue WriteFile(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 2);
		const std::string Text = StringArgument(Context, Arguments[1]);
		FFiles::WriteBytes(PathArgument(Context, Arguments[0]),
			std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(Text.data()), Text.size()));
		return JS_UNDEFINED;
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static JSValue ReportWarning(JSContext* Context, JSValueConst, int Count, JSValueConst* Arguments)
{
	try
	{
		CheckArguments(Count, 1);
		std::cerr << StringArgument(Context, Arguments[0]) << '\n';
		return JS_UNDEFINED;
	}
	catch (const std::exception& Error)
	{
		return JS_ThrowInternalError(Context, "%s", Error.what());
	}
}

static void CheckArguments(int Count, int Required)
{
	if (Count != Required)
	{
		throw std::runtime_error("Invalid frontend compiler arguments.");
	}
}

static std::string FormatError(JSContext* Context, JSValueConst Error)
{
	std::string Message = StringArgument(Context, Error);
	JSValue Stack = JS_GetPropertyStr(Context, Error, "stack");

	if (JS_IsString(Stack))
	{
		Message += "\n" + StringArgument(Context, Stack);
	}

	JS_FreeValue(Context, Stack);
	return Message;
}

static FPath PathArgument(JSContext* Context, JSValueConst Value)
{
	return FFiles::FromUtf8(StringArgument(Context, Value));
}

static std::string PathText(const FPath& Path)
{
	const std::u8string Text = std::filesystem::absolute(Path).generic_u8string();
	return std::string(Text.begin(), Text.end());
}

static std::string ReadText(const FPath& Path)
{
	const FBytes Bytes = FFiles::ReadBytes(Path);
	return std::string(Bytes.begin(), Bytes.end());
}

static std::string StringArgument(JSContext* Context, JSValueConst Value)
{
	size_t Size = 0;
	const char* Text = JS_ToCStringLen(Context, &Size, Value);

	if (!Text)
	{
		throw std::runtime_error("Cannot read a frontend compiler string.");
	}

	const std::string Result(Text, Size);
	JS_FreeCString(Context, Text);
	return Result;
}

static void ThrowScriptError(JSContext* Context)
{
	JSValue Error = JS_GetException(Context);
	const std::string Message = FormatError(Context, Error);
	JS_FreeValue(Context, Error);
	throw std::runtime_error(Message);
}
