#include "Commands.h"

#include <Windows.h>
#include <CommCtrl.h>
#include <ShObjIdl.h>
#include <dwmapi.h>
#include <mddbootstrap.h>
#include <microsoft.ui.xaml.window.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.Web.WebView2.Core.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>

static constexpr wchar_t ToolWindowProperty[] = L"GBFR.SigilLoadout.WinUI.Window";
static constexpr wchar_t AssetHost[] = L"sigilloadout.local";
static constexpr wchar_t HomePage[] = L"https://sigilloadout.local/index.html";
static constexpr UINT ResponseMessage = WM_APP + 47;
static constexpr UINT_PTR ToolSubclass = 1;
static constexpr UINT_PTR StartupTimer = 2;
static constexpr UINT_PTR ResponseTimer = 3;
static constexpr UINT StartupTimeout = 30000;
static constexpr UINT ResponsePollInterval = 500;
static constexpr size_t MaxCommandBytes = 16u * 1024u * 1024u;
static constexpr size_t MaxQueuedBytes = 32u * 1024u * 1024u;
static constexpr size_t MaxOutstandingCommands = 128;
static constexpr int ToolOuterWidth = 916;
static constexpr int ToolOuterHeight = 839;

static FPath PickPath(HWND Window, bool Table, std::string_view Language);
static void ShowError(HWND Window, std::wstring_view Message);
static void StartApplication(const winrt::Microsoft::UI::Xaml::ApplicationInitializationCallbackParams& Parameters);
static BOOL CALLBACK FindToolWindow(HWND Window, LPARAM Result);
static void BringForward(HWND Window);
static int FrameWidth(HWND Window, const RECT& Bounds);
static std::optional<RECT> WorkArea(HWND Window);

struct FDesktopRequest
{
		FValue Command;
		size_t Bytes;
};

struct FDesktopResponse
{
		winrt::hstring Payload;
		winrt::hstring SaveError;
};

static FValue ReadCommand(std::string_view Wire, FValue& Id)
{
	if (Wire.size() > MaxCommandBytes)
	{
		// Bridge.ts sends the numeric ID first. Only inspect that field on oversized input.
		const size_t End = Wire.substr(0, 128).find(',');

		if (End != std::string_view::npos)
		{
			const FValue Header = FValue::parse(std::string(Wire.substr(0, End)) + "}", nullptr, false);

			if (Header.contains("id") && Header.at("id").is_number_unsigned())
			{
				Id = Header.at("id");
			}
		}

		throw std::runtime_error("Desktop command is too large.");
	}

	FValue Request = FValue::parse(Wire);
	Id = Request.at("id");
	return Request;
}

static int FrameWidth(HWND Window, const RECT& Bounds)
{
	RECT Client{};

	if (!GetClientRect(Window, &Client))
	{
		return 0;
	}

	return std::max(0, static_cast<int>((Bounds.right - Bounds.left) - (Client.right - Client.left)));
}

static std::optional<RECT> WorkArea(HWND Window)
{
	MONITORINFO Info{};
	Info.cbSize = sizeof(Info);

	if (!GetMonitorInfoW(MonitorFromWindow(Window, MONITOR_DEFAULTTONEAREST), &Info))
	{
		return {};
	}

	return Info.rcWork;
}

class FDesktop final
{
	public:
		explicit FDesktop(FPath ModDirectory);
		~FDesktop();

		void OnClosed(const winrt::Windows::Foundation::IInspectable& Sender,
			const winrt::Microsoft::UI::Xaml::WindowEventArgs& Arguments);
		void OnInitialized(const winrt::Microsoft::UI::Xaml::Controls::WebView2& Sender,
			const winrt::Microsoft::UI::Xaml::Controls::CoreWebView2InitializedEventArgs& Arguments);
		void OnLoaded(const winrt::Windows::Foundation::IInspectable& Sender,
			const winrt::Microsoft::UI::Xaml::RoutedEventArgs& Arguments);
		void OnMessage(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2& Sender,
			const winrt::Microsoft::Web::WebView2::Core::CoreWebView2WebMessageReceivedEventArgs& Arguments);
		void OnNavigate(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2& Sender,
			const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NavigationStartingEventArgs& Arguments);
		void OnNavigationCompleted(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2& Sender,
			const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NavigationCompletedEventArgs& Arguments);
		void OnNewWindow(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2& Sender,
			const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NewWindowRequestedEventArgs& Arguments);
		void OnStartupFinished(
			const winrt::Windows::Foundation::IAsyncAction& Sender, winrt::Windows::Foundation::AsyncStatus Status);
		static LRESULT CALLBACK WindowProcedure(
			HWND Window, UINT Message, WPARAM WParam, LPARAM LParam, UINT_PTR Id, DWORD_PTR Context);

		void Start();

	protected:
		void FailStartup(std::wstring_view Message);
		void Present();

		void FitToolbar(const FValue& Arguments);
		int MinimumWidth(int Dpi, int Frame) const;
		void ResizeForToolbar();
		void UpdateSizeLimits(MINMAXINFO& Limits) const;

		void DrainResponses();
		void PostResponse(const winrt::hstring& Message);
		void QueueCommand(FValue Request, size_t Bytes);
		void RunCommands(std::stop_token Stop);
		void StopWorker();
		static void WorkerMain(std::stop_token Stop, FDesktop* Desktop);

	private:
		FPath ModDirectory;
		FCommands Commands;
		winrt::Microsoft::UI::Xaml::Window Window{nullptr};
		winrt::Microsoft::UI::Xaml::Controls::WebView2 View{nullptr};
		winrt::Microsoft::Web::WebView2::Core::CoreWebView2 Browser{nullptr};
		winrt::Windows::Foundation::IAsyncAction Startup{nullptr};
		HWND Handle = nullptr;
		bool bStarting = true;
		bool bSizingWindow = false;
		int ToolbarViewport = 0;
		int ToolbarWidth = 0;
		int PreferredWidth = ToolOuterWidth;
		int LastOuterWidth = 0;
		int LastDpi = 0;
		std::mutex Lock;
		std::condition_variable Ready;
		std::deque<FDesktopRequest> Requests;
		std::deque<FDesktopResponse> Responses;
		size_t Outstanding = 0;
		size_t RequestBytes = 0;
		size_t ResponseBytes = 0;
		bool bResponsePosted = false;
		std::jthread Worker;
};

struct FWinUIApplication : winrt::Microsoft::UI::Xaml::ApplicationT<FWinUIApplication>
{
		void OnLaunched(const winrt::Microsoft::UI::Xaml::LaunchActivatedEventArgs& Arguments);

	private:
		std::unique_ptr<FDesktop> Desktop;
};

FDesktop::FDesktop(FPath ModDirectory)
	: ModDirectory(std::move(ModDirectory)), Commands(this->ModDirectory, FState(this->ModDirectory))
{
}

FDesktop::~FDesktop()
{
	StopWorker();
}

void FDesktop::OnClosed(
	const winrt::Windows::Foundation::IInspectable&, const winrt::Microsoft::UI::Xaml::WindowEventArgs&)
{
	bStarting = false;
	KillTimer(Handle, StartupTimer);
	KillTimer(Handle, ResponseTimer);
	RemovePropW(Handle, ToolWindowProperty);

	if (View)
	{
		View.Close();
		View = nullptr;
	}

	StopWorker();
	Browser = nullptr;
	winrt::Microsoft::UI::Xaml::Application::Current().Exit();
}

void FDesktop::OnInitialized(const winrt::Microsoft::UI::Xaml::Controls::WebView2& Sender,
	const winrt::Microsoft::UI::Xaml::Controls::CoreWebView2InitializedEventArgs& Arguments)
{
	try
	{
		winrt::check_hresult(Arguments.Exception());
		Browser = Sender.CoreWebView2();
		Browser.SetVirtualHostNameToFolderMapping(AssetHost,
			(ModDirectory / "ui").c_str(),
			winrt::Microsoft::Web::WebView2::Core::CoreWebView2HostResourceAccessKind::DenyCors);
		Browser.WebMessageReceived({this, &FDesktop::OnMessage});
		Browser.NavigationStarting({this, &FDesktop::OnNavigate});
		Browser.NavigationCompleted({this, &FDesktop::OnNavigationCompleted});
		Browser.NewWindowRequested({this, &FDesktop::OnNewWindow});
		Browser.Settings().AreDefaultContextMenusEnabled(true);
		Browser.Settings().IsZoomControlEnabled(false);
		Browser.Navigate(HomePage);
	}
	catch (const winrt::hresult_error& Error)
	{
		FailStartup(Error.message());
	}
}

void FDesktop::OnLoaded(
	const winrt::Windows::Foundation::IInspectable&, const winrt::Microsoft::UI::Xaml::RoutedEventArgs&)
{
	if (Startup || !bStarting)
	{
		return;
	}

	try
	{
		Startup = View.EnsureCoreWebView2Async();
		Startup.Completed({this, &FDesktop::OnStartupFinished});
	}
	catch (const winrt::hresult_error& Error)
	{
		FailStartup(Error.message());
	}
}

void FDesktop::OnMessage(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2&,
	const winrt::Microsoft::Web::WebView2::Core::CoreWebView2WebMessageReceivedEventArgs& Arguments)
{
	if (std::wstring_view(Arguments.Source()) != HomePage)
	{
		return;
	}

	FValue Id;
	try
	{
		const std::string Wire = winrt::to_string(Arguments.WebMessageAsJson());
		FValue Request = ReadCommand(Wire, Id);
		const std::string& Method = Request.at("method").get_ref<const std::string&>();

		if (Method == "startup.Present")
		{
			Present();
			PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));
			return;
		}

		if (Method == "shellservice.FitToolbar")
		{
			FitToolbar(Request.at("args"));
			PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));
			return;
		}

		if (Method == "shellservice.MinimiseApp" || Method == "shellservice.SetTrayExitLabel")
		{
			PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));

			if (Method == "shellservice.MinimiseApp")
			{
				ShowWindow(Handle, SW_MINIMIZE);
			}

			return;
		}

		if (Method == "gameservice.PickGameExe" || Method == "extras.ImportTable")
		{
			const FValue& CommandArguments = Request.at("args");
			const std::string_view Language = CommandArguments.empty()
				? std::string_view("en")
				: std::string_view(CommandArguments.at(0).get_ref<const std::string&>());
			const FPath Path = PickPath(Handle, Method == "extras.ImportTable", Language);

			if (Path.empty())
			{
				PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));
				return;
			}

			Request["picked"] = FFiles::ToUtf8(Path);
		}

		QueueCommand(std::move(Request), Wire.size());
	}
	catch (const winrt::hresult_error& Error)
	{
		PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"error", winrt::to_string(Error.message())}}).dump()));
	}
	catch (const std::exception& Error)
	{
		PostResponse(winrt::to_hstring(FValue({{"id", Id}, {"error", Error.what()}}).dump()));
	}
}

void FDesktop::OnNavigate(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2&,
	const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NavigationStartingEventArgs& Arguments)
{
	if (std::wstring_view(Arguments.Uri()) != HomePage)
	{
		Arguments.Cancel(true);
	}
}

void FDesktop::OnNavigationCompleted(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2&,
	const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NavigationCompletedEventArgs& Arguments)
{
	if (!Arguments.IsSuccess())
	{
		FailStartup(L"Cannot load the Sigil Loadout interface. WebView2 status " +
			std::to_wstring(static_cast<int>(Arguments.WebErrorStatus())));
	}
}

void FDesktop::OnNewWindow(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2&,
	const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NewWindowRequestedEventArgs& Arguments)
{
	Arguments.Handled(true);
}

void FDesktop::OnStartupFinished(
	const winrt::Windows::Foundation::IAsyncAction& Sender, winrt::Windows::Foundation::AsyncStatus Status)
{
	if (Status == winrt::Windows::Foundation::AsyncStatus::Error)
	{
		FailStartup(L"WebView2 startup failed. HRESULT " + std::to_wstring(static_cast<int32_t>(Sender.ErrorCode())));
	}
}

LRESULT CALLBACK FDesktop::WindowProcedure(
	HWND Window, UINT Message, WPARAM WParam, LPARAM LParam, UINT_PTR Id, DWORD_PTR Context)
{
	FDesktop& Desktop = *reinterpret_cast<FDesktop*>(Context);

	if (Message == ResponseMessage || (Message == WM_TIMER && WParam == ResponseTimer))
	{
		Desktop.DrainResponses();
		return 0;
	}

	if (Message == WM_TIMER && WParam == StartupTimer)
	{
		Desktop.FailStartup(L"The Sigil Loadout interface did not finish starting.");
		return 0;
	}

	if (Message == WM_GETMINMAXINFO)
	{
		const LRESULT Result = DefSubclassProc(Window, Message, WParam, LParam);
		Desktop.UpdateSizeLimits(*reinterpret_cast<MINMAXINFO*>(LParam));
		return Result;
	}

	if (Message == WM_ENTERSIZEMOVE)
	{
		Desktop.bSizingWindow = true;
	}

	if (Message == WM_EXITSIZEMOVE)
	{
		Desktop.bSizingWindow = false;
		Desktop.ResizeForToolbar();
	}

	if (Message == WM_NCDESTROY)
	{
		RemoveWindowSubclass(Window, &FDesktop::WindowProcedure, Id);
	}

	return DefSubclassProc(Window, Message, WParam, LParam);
}

void FDesktop::Start()
{
	Window = winrt::Microsoft::UI::Xaml::Window();
	Window.Title(L"GBFR Sigil Loadout");
	winrt::check_hresult(Window.as<IWindowNative>()->get_WindowHandle(&Handle));
	SetPropW(Handle, ToolWindowProperty, reinterpret_cast<HANDLE>(1));
	SetWindowSubclass(Handle, &FDesktop::WindowProcedure, ToolSubclass, reinterpret_cast<DWORD_PTR>(this));
	const BOOL Dark = TRUE;
	DwmSetWindowAttribute(Handle, DWMWA_USE_IMMERSIVE_DARK_MODE, &Dark, sizeof(Dark));
	// Cloaking lets XAML and WebView2 lay out the window before it can be seen.
	const BOOL Cloak = TRUE;
	winrt::check_hresult(DwmSetWindowAttribute(Handle, DWMWA_CLOAK, &Cloak, sizeof(Cloak)));
	const int Dpi = static_cast<int>(GetDpiForWindow(Handle));
	Window.AppWindow().Resize({MulDiv(ToolOuterWidth, Dpi, 96), MulDiv(ToolOuterHeight, Dpi, 96)});

	const HICON Icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));

	if (Icon)
	{
		SendMessageW(Handle, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(Icon));
		SendMessageW(Handle, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(Icon));
	}

	Worker = std::jthread(&FDesktop::WorkerMain, this);
	View = winrt::Microsoft::UI::Xaml::Controls::WebView2();
	View.DefaultBackgroundColor({0xFF, 0x0A, 0x0A, 0x0A});
	View.CoreWebView2Initialized({this, &FDesktop::OnInitialized});
	View.Loaded({this, &FDesktop::OnLoaded});
	Window.Content(View);
	Window.Closed({this, &FDesktop::OnClosed});
	winrt::check_bool(SetTimer(Handle, StartupTimer, StartupTimeout, nullptr) != 0);
	Window.AppWindow().Show(false);
}

void FDesktop::FailStartup(std::wstring_view Message)
{
	if (!bStarting)
	{
		return;
	}

	bStarting = false;
	KillTimer(Handle, StartupTimer);
	ShowError(nullptr, Message);
	Window.Close();
}

void FDesktop::Present()
{
	if (!bStarting)
	{
		return;
	}

	const BOOL Cloak = FALSE;
	winrt::check_hresult(DwmSetWindowAttribute(Handle, DWMWA_CLOAK, &Cloak, sizeof(Cloak)));
	bStarting = false;
	KillTimer(Handle, StartupTimer);
	Window.Activate();
}

void FDesktop::FitToolbar(const FValue& Arguments)
{
	const int Width = Arguments.at(0).get<int>();
	const int Viewport = Arguments.at(1).get<int>();

	if (Width <= 0 || Width > 32768 || Viewport <= 0 || Viewport > 32768)
	{
		throw std::runtime_error("Invalid toolbar width.");
	}

	ToolbarViewport = Viewport;
	ToolbarWidth = Width;
	ResizeForToolbar();
}

int FDesktop::MinimumWidth(int Dpi, int Frame) const
{
	return std::max(MulDiv(ToolOuterWidth, Dpi, 96), (ToolbarWidth * Dpi + 95) / 96 + Frame);
}

void FDesktop::ResizeForToolbar()
{
	if (ToolbarWidth == 0 || bSizingWindow || IsIconic(Handle) || IsZoomed(Handle))
	{
		return;
	}

	RECT Bounds{};
	const std::optional<RECT> Work = WorkArea(Handle);

	if (!Work || !GetWindowRect(Handle, &Bounds))
	{
		return;
	}

	const int Dpi = static_cast<int>(GetDpiForWindow(Handle));
	const int Current = Bounds.right - Bounds.left;

	if (LastOuterWidth == 0 || (Dpi == LastDpi && Current != LastOuterWidth))
	{
		PreferredWidth = MulDiv(Current, 96, Dpi);
	}

	const int Available = Work->right - Work->left;
	const int Frame = std::max(FrameWidth(Handle, Bounds), Current - MulDiv(ToolbarViewport, Dpi, 96));
	const int Desired = std::min(Available, std::max(MulDiv(PreferredWidth, Dpi, 96), MinimumWidth(Dpi, Frame)));
	LastDpi = Dpi;
	LastOuterWidth = Current;

	if (Current != Desired)
	{
		const LONG Left = std::clamp(Bounds.left, Work->left, Work->right - Desired);

		if (SetWindowPos(
				Handle, nullptr, Left, Bounds.top, Desired, Bounds.bottom - Bounds.top, SWP_NOACTIVATE | SWP_NOZORDER))
		{
			LastOuterWidth = Desired;
		}
	}
}

void FDesktop::UpdateSizeLimits(MINMAXINFO& Limits) const
{
	const int Dpi = static_cast<int>(GetDpiForWindow(Handle));
	RECT Bounds{};
	GetWindowRect(Handle, &Bounds);
	int Width = MinimumWidth(Dpi, FrameWidth(Handle, Bounds));
	int Height = MulDiv(ToolOuterHeight, Dpi, 96);

	if (const std::optional<RECT> Work = WorkArea(Handle))
	{
		Width = std::min(Width, static_cast<int>(Work->right - Work->left));
		Height = std::min(Height, static_cast<int>(Work->bottom - Work->top));
	}

	Limits.ptMinTrackSize = {Width, Height};
}

void FDesktop::DrainResponses()
{
	std::deque<FDesktopResponse> Local;
	{
		std::lock_guard Guard(Lock);
		Local.swap(Responses);
		bResponsePosted = false;
		ResponseBytes = 0;
		Outstanding -= Local.size();

		if (!Outstanding)
		{
			KillTimer(Handle, ResponseTimer);
		}
	}

	Ready.notify_one();

	for (const FDesktopResponse& Response : Local)
	{
		if (!Response.SaveError.empty())
		{
			PostResponse(Response.SaveError);
		}

		PostResponse(Response.Payload);
	}
}

void FDesktop::PostResponse(const winrt::hstring& Message)
{
	if (!Browser)
	{
		return;
	}

	try
	{
		Browser.PostWebMessageAsJson(Message);
	}
	catch (const winrt::hresult_error& Error)
	{
		// A disconnected page must not abort the rest of the batch or unwind into Win32.
		OutputDebugStringW(Error.message().c_str());
	}
}

void FDesktop::QueueCommand(FValue Request, size_t Bytes)
{
	{
		std::lock_guard Guard(Lock);

		if (Outstanding >= MaxOutstandingCommands || Bytes > MaxQueuedBytes - RequestBytes)
		{
			throw std::runtime_error("The desktop command queue is full. Please try again.");
		}

		Requests.push_back({std::move(Request), Bytes});
		// Keep a UI-thread fallback active until every accepted command has a reply,
		// even if the last PostMessageW fails and no more commands arrive.
		if (!Outstanding && !SetTimer(Handle, ResponseTimer, ResponsePollInterval, nullptr))
		{
			Requests.pop_back();
			throw std::runtime_error("Cannot schedule desktop responses.");
		}

		++Outstanding;
		RequestBytes += Bytes;
	}

	Ready.notify_one();
}

void FDesktop::RunCommands(std::stop_token Stop)
{
	for (;;)
	{
		FValue Request;
		{
			std::unique_lock Guard(Lock);
			// Pause between commands when the UI falls behind. On shutdown, finish
			// accepted saves without waiting for the closing window to read replies.
			while ((Requests.empty() || ResponseBytes >= MaxQueuedBytes) && !Stop.stop_requested())
			{
				Ready.wait(Guard);
			}

			if (Requests.empty())
			{
				return;
			}

			RequestBytes -= Requests.front().Bytes;
			Request = std::move(Requests.front().Command);
			Requests.pop_front();
		}

		FValue Response = {{"id", Request.at("id")}};
		winrt::hstring SaveError;
		try
		{
			const std::string& Method = Request.at("method").get_ref<const std::string&>();

			if (Method == "gameservice.PickGameExe")
			{
				Commands.Execute("gameservice.SetGameDir", {Request.at("picked")});
				Response["data"] = Commands.Execute("gameservice.GameDirInfo", FValue::array());
			}
			else if (Method == "extras.ImportTable")
			{
				Response["data"] = Commands.ImportTable(FFiles::FromUtf8(Request.at("picked").get<std::string>()));
			}
			else
			{
				Response["data"] = Commands.Execute(Method, Request.at("args"));
			}
		}
		catch (const std::exception& Error)
		{
			Response["error"] = Error.what();

			if (Request.at("method").get_ref<const std::string&>().find(".Save") != std::string::npos)
			{
				const FValue Event = {{"event", "GBFR.SigilLoadout.SaveFailed"}, {"data", Error.what()}};
				SaveError = winrt::to_hstring(Event.dump());
			}
		}

		winrt::hstring Payload = winrt::to_hstring(Response.dump());
		{
			std::lock_guard Guard(Lock);

			if (Stop.stop_requested())
			{
				continue;
			}

			ResponseBytes += (static_cast<size_t>(Payload.size()) + SaveError.size()) * sizeof(wchar_t);
			Responses.push_back({std::move(Payload), std::move(SaveError)});

			if (!bResponsePosted)
			{
				bResponsePosted = PostMessageW(Handle, ResponseMessage, 0, 0) != FALSE;
			}
		}
	}
}

void FDesktop::StopWorker()
{
	if (!Worker.joinable())
	{
		return;
	}

	{
		std::lock_guard Guard(Lock);
		Worker.request_stop();
		Responses.clear();
		ResponseBytes = 0;
		Outstanding = 0;
	}

	Ready.notify_one();
	Worker.join();
}

void FDesktop::WorkerMain(std::stop_token Stop, FDesktop* Desktop)
{
	Desktop->RunCommands(Stop);
}

void FWinUIApplication::OnLaunched(const winrt::Microsoft::UI::Xaml::LaunchActivatedEventArgs&)
{
	try
	{
		Desktop = std::make_unique<FDesktop>(FFiles::Executable().parent_path());
		Desktop->Start();
	}
	catch (const winrt::hresult_error& Error)
	{
		ShowError(nullptr, Error.message());
		Exit();
	}
	catch (const std::exception& Error)
	{
		ShowError(nullptr, winrt::to_hstring(Error.what()));
		Exit();
	}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	HWND Existing = nullptr;
	EnumWindows(&FindToolWindow, reinterpret_cast<LPARAM>(&Existing));

	if (Existing)
	{
		BringForward(Existing);
		return 0;
	}

	try
	{
		const FPath Cache = FFiles::CacheDirectory(FFiles::Executable().parent_path()) / "WebView";
		std::filesystem::create_directories(Cache);

		if (!SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", Cache.c_str()))
		{
			throw std::runtime_error("Cannot set the WebView2 cache directory.");
		}

		winrt::init_apartment(winrt::apartment_type::single_threaded);
		const HRESULT Result =
			MddBootstrapInitialize2(0x00010008, L"", PACKAGE_VERSION{}, MddBootstrapInitializeOptions_None);

		if (FAILED(Result))
		{
			ShowError(nullptr, L"Install Microsoft Windows App Runtime 1.8 x64 to run Sigil Loadout.");
			return 1;
		}

		winrt::Microsoft::UI::Xaml::Application::Start(&StartApplication);
		MddBootstrapShutdown();
	}
	catch (const winrt::hresult_error& Error)
	{
		ShowError(nullptr, Error.message());
		return 1;
	}
	catch (const std::exception& Error)
	{
		ShowError(nullptr, winrt::to_hstring(Error.what()));
		return 1;
	}

	return 0;
}

static FPath PickPath(HWND Window, bool Table, std::string_view Language)
{
	struct FCaptions
	{
			const wchar_t* TableFilter;
			const wchar_t* TableTitle;
			const wchar_t* GameTitle;
	};

	static constexpr FCaptions English{
		L"Game tables (*.tbl, *.msg)",
		L"Select a game data table",
		L"Select the game executable",
	};
	static constexpr FCaptions Japanese{
		L"\u30b2\u30fc\u30e0\u30c7\u30fc\u30bf\u30c6\u30fc\u30d6\u30eb (*.tbl, *.msg)",
		L"\u30c7\u30fc\u30bf\u30c6\u30fc\u30d6\u30eb\u3092\u9078\u629e",
		L"\u30b2\u30fc\u30e0\u306e\u5b9f\u884c\u30d5\u30a1\u30a4\u30eb\u3092\u9078\u629e",
	};
	static constexpr FCaptions Korean{
		L"\uac8c\uc784 \ub370\uc774\ud130 \ud14c\uc774\ube14 (*.tbl, *.msg)",
		L"\ub370\uc774\ud130 \ud14c\uc774\ube14 \uc120\ud0dd",
		L"\uac8c\uc784 \uc2e4\ud589 \ud30c\uc77c \uc120\ud0dd",
	};
	static constexpr FCaptions Chinese{
		L"\u6e38\u620f\u6570\u636e\u8868 (*.tbl, *.msg)",
		L"\u9009\u62e9\u6570\u636e\u8868",
		L"\u9009\u62e9\u6e38\u620f\u53ef\u6267\u884c\u6587\u4ef6",
	};
	const FCaptions* Captions = &English;

	if (Language == "ja")
	{
		Captions = &Japanese;
	}
	else if (Language == "ko")
	{
		Captions = &Korean;
	}
	else if (Language == "zh")
	{
		Captions = &Chinese;
	}

	winrt::com_ptr<IFileOpenDialog> Dialog;
	winrt::check_hresult(
		CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(Dialog.put())));
	DWORD Flags = 0;
	winrt::check_hresult(Dialog->GetOptions(&Flags));
	Flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST;

	if (Table)
	{
		const COMDLG_FILTERSPEC Filter{Captions->TableFilter, L"*.tbl;*.msg"};
		winrt::check_hresult(Dialog->SetFileTypes(1, &Filter));
	}
	else
	{
		const COMDLG_FILTERSPEC Filter{L"Granblue Fantasy: Relink", L"granblue_fantasy_relink.exe"};
		winrt::check_hresult(Dialog->SetFileTypes(1, &Filter));
	}

	winrt::check_hresult(Dialog->SetTitle(Table ? Captions->TableTitle : Captions->GameTitle));
	winrt::check_hresult(Dialog->SetOptions(Flags));
	const HRESULT Selected = Dialog->Show(Window);

	if (Selected == HRESULT_FROM_WIN32(ERROR_CANCELLED))
	{
		return {};
	}

	winrt::check_hresult(Selected);
	winrt::com_ptr<IShellItem> Item;
	winrt::check_hresult(Dialog->GetResult(Item.put()));
	PWSTR Name = nullptr;
	winrt::check_hresult(Item->GetDisplayName(SIGDN_FILESYSPATH, &Name));
	const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> Owner(Name, CoTaskMemFree);
	return FPath(Owner.get());
}

static void ShowError(HWND Window, std::wstring_view Message)
{
	MessageBoxW(Window, std::wstring(Message).c_str(), L"Sigil Loadout", MB_OK | MB_ICONERROR);
}

static void StartApplication(const winrt::Microsoft::UI::Xaml::ApplicationInitializationCallbackParams&)
{
	winrt::make<FWinUIApplication>();
}

static BOOL CALLBACK FindToolWindow(HWND Window, LPARAM Result)
{
	if (GetPropW(Window, ToolWindowProperty))
	{
		*reinterpret_cast<HWND*>(Result) = Window;
		return FALSE;
	}

	return TRUE;
}

static void BringForward(HWND Window)
{
	DWORD Cloaked = 0;

	if (SUCCEEDED(DwmGetWindowAttribute(Window, DWMWA_CLOAKED, &Cloaked, sizeof(Cloaked))) &&
		(Cloaked & DWM_CLOAKED_APP))
	{
		return;
	}

	if (IsIconic(Window))
	{
		ShowWindow(Window, SW_RESTORE);
	}

	SetForegroundWindow(Window);
}
