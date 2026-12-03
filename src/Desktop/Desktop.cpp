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
static constexpr int ToolOuterWidth = 916;
static constexpr int ToolOuterHeight = 839;

static FPath PickPath(HWND Window, bool Table);
static void ShowError(HWND Window, std::wstring_view Message);
static void StartApplication(const winrt::Microsoft::UI::Xaml::ApplicationInitializationCallbackParams& Parameters);
static BOOL CALLBACK FindToolWindow(HWND Window, LPARAM Result);
static void BringForward(HWND Window);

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
	void OnNewWindow(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2& Sender,
		const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NewWindowRequestedEventArgs& Arguments);
	static LRESULT CALLBACK WindowProcedure(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam, UINT_PTR Id, DWORD_PTR Context);

	void OnStartupFinished(const winrt::Windows::Foundation::IAsyncAction& Sender,
		winrt::Windows::Foundation::AsyncStatus Status);
	void Start();

protected:
	void DrainResponses();
	void RunCommands(std::stop_token Stop);
	static void WorkerMain(std::stop_token Stop, FDesktop* Desktop);

private:
	FPath ModDirectory;
	FCommands Commands;
	winrt::Microsoft::UI::Xaml::Window Window{nullptr};
	winrt::Microsoft::UI::Xaml::Controls::WebView2 View{nullptr};
	winrt::Microsoft::Web::WebView2::Core::CoreWebView2 Browser{nullptr};
	winrt::Windows::Foundation::IAsyncAction Startup{nullptr};
	HWND Handle = nullptr;
	std::mutex Lock;
	std::condition_variable Ready;
	std::deque<FValue> Requests;
	std::deque<FValue> Responses;
	std::jthread Worker;
};

struct FWinUIApplication : winrt::Microsoft::UI::Xaml::ApplicationT<FWinUIApplication>
{
	void OnLaunched(const winrt::Microsoft::UI::Xaml::LaunchActivatedEventArgs& Arguments);

private:
	std::unique_ptr<FDesktop> Desktop;
};

FDesktop::FDesktop(FPath ModDirectory)
	: ModDirectory(std::move(ModDirectory)), Commands(this->ModDirectory, FState())
{
}

FDesktop::~FDesktop()
{
	if (Worker.joinable())
	{
		Worker.request_stop();
		Ready.notify_all();
		Worker.join();
	}
}

void FDesktop::OnClosed(const winrt::Windows::Foundation::IInspectable&,
	const winrt::Microsoft::UI::Xaml::WindowEventArgs&)
{
	RemovePropW(Handle, ToolWindowProperty);
	if (View)
	{
		View.Close();
		View = nullptr;
	}

	if (Worker.joinable())
	{
		Worker.request_stop();
		Ready.notify_all();
		Worker.join();
	}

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
		Browser.SetVirtualHostNameToFolderMapping(AssetHost, (ModDirectory / "ui").c_str(),
			winrt::Microsoft::Web::WebView2::Core::CoreWebView2HostResourceAccessKind::DenyCors);
		Browser.WebMessageReceived({this, &FDesktop::OnMessage});
		Browser.NavigationStarting({this, &FDesktop::OnNavigate});
		Browser.NewWindowRequested({this, &FDesktop::OnNewWindow});
		Browser.Settings().AreDefaultContextMenusEnabled(true);
		Browser.Settings().IsZoomControlEnabled(false);
		const int Dpi = static_cast<int>(GetDpiForWindow(Handle));
		Window.AppWindow().Resize({MulDiv(ToolOuterWidth, Dpi, 96), MulDiv(ToolOuterHeight, Dpi, 96)});
		View.InvalidateMeasure();
		View.UpdateLayout();
		Browser.Navigate(HomePage);
	}
	catch (const winrt::hresult_error& Error)
	{
		ShowError(Handle, Error.message());
		Window.Close();
	}
}

void FDesktop::OnLoaded(const winrt::Windows::Foundation::IInspectable&,
	const winrt::Microsoft::UI::Xaml::RoutedEventArgs&)
{
	if (!Startup)
	{
		Startup = View.EnsureCoreWebView2Async();
		Startup.Completed({this, &FDesktop::OnStartupFinished});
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
		if (Wire.size() > 16u * 1024u * 1024u)
		{
			throw std::runtime_error("Desktop command is too large.");
		}

		FValue Request = FValue::parse(Wire);
		Id = Request.at("id");
		const std::string& Method = Request.at("method").get_ref<const std::string&>();
		if (Method == "shellservice.MinimiseApp" || Method == "shellservice.SetTrayExitLabel")
		{
			Browser.PostWebMessageAsJson(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));
			if (Method == "shellservice.MinimiseApp")
			{
				ShowWindow(Handle, SW_MINIMIZE);
			}

			return;
		}

		if (Method == "gameservice.PickGameExe" || Method == "extras.ImportTable")
		{
			const FPath Path = PickPath(Handle, Method == "extras.ImportTable");
			if (Path.empty())
			{
				Browser.PostWebMessageAsJson(winrt::to_hstring(FValue({{"id", Id}, {"data", nullptr}}).dump()));
				return;
			}

			Request["picked"] = FFiles::ToUtf8(Path);
		}

		{
			std::lock_guard Guard(Lock);
			Requests.push_back(std::move(Request));
		}

		Ready.notify_one();
	}
	catch (const winrt::hresult_error& Error)
	{
		Browser.PostWebMessageAsJson(winrt::to_hstring(FValue({{"id", Id}, {"error", winrt::to_string(Error.message())}}).dump()));
	}
	catch (const std::exception& Error)
	{
		Browser.PostWebMessageAsJson(winrt::to_hstring(FValue({{"id", Id}, {"error", Error.what()}}).dump()));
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

void FDesktop::OnNewWindow(const winrt::Microsoft::Web::WebView2::Core::CoreWebView2&,
	const winrt::Microsoft::Web::WebView2::Core::CoreWebView2NewWindowRequestedEventArgs& Arguments)
{
	Arguments.Handled(true);
}

LRESULT CALLBACK FDesktop::WindowProcedure(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam, UINT_PTR Id, DWORD_PTR Context)
{
	FDesktop& Desktop = *reinterpret_cast<FDesktop*>(Context);
	if (Message == ResponseMessage)
	{
		Desktop.DrainResponses();
		return 0;
	}

	if (Message == WM_GETMINMAXINFO)
	{
		MINMAXINFO* Limits = reinterpret_cast<MINMAXINFO*>(LParam);
		const int Dpi = static_cast<int>(GetDpiForWindow(Window));
		Limits->ptMinTrackSize = {MulDiv(ToolOuterWidth, Dpi, 96), MulDiv(ToolOuterHeight, Dpi, 96)};
	}

	if (Message == WM_NCDESTROY)
	{
		RemoveWindowSubclass(Window, &FDesktop::WindowProcedure, Id);
	}

	return DefSubclassProc(Window, Message, WParam, LParam);
}

void FDesktop::OnStartupFinished(const winrt::Windows::Foundation::IAsyncAction& Sender,
	winrt::Windows::Foundation::AsyncStatus Status)
{
	if (Status == winrt::Windows::Foundation::AsyncStatus::Error && View)
	{
		ShowError(Handle, L"WebView2 startup failed. HRESULT " + std::to_wstring(static_cast<int32_t>(Sender.ErrorCode())));
		Window.Close();
	}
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
	const HICON Icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
	if (Icon)
	{
		SendMessageW(Handle, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(Icon));
		SendMessageW(Handle, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(Icon));
	}

	Worker = std::jthread(&FDesktop::WorkerMain, this);
	View = winrt::Microsoft::UI::Xaml::Controls::WebView2();
	View.CoreWebView2Initialized({this, &FDesktop::OnInitialized});
	View.Loaded({this, &FDesktop::OnLoaded});
	Window.Content(View);
	Window.Closed({this, &FDesktop::OnClosed});
	Window.Activate();
}

void FDesktop::DrainResponses()
{
	std::deque<FValue> Local;
	{
		std::lock_guard Guard(Lock);
		Local.swap(Responses);
	}

	for (const FValue& Response : Local)
	{
		if (Browser)
		{
			Browser.PostWebMessageAsJson(winrt::to_hstring(Response.dump()));
		}
	}
}

void FDesktop::RunCommands(std::stop_token Stop)
{
	for (;;)
	{
		FValue Request;
		{
			std::unique_lock Guard(Lock);
			while (Requests.empty() && !Stop.stop_requested())
			{
				Ready.wait(Guard);
			}

			if (Requests.empty())
			{
				return;
			}

			Request = std::move(Requests.front());
			Requests.pop_front();
		}

		FValue Response = {{"id", Request.at("id")}};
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
				std::lock_guard Guard(Lock);
				Responses.push_back({{"event", "GBFR.SigilLoadout.SaveFailed"}, {"data", Error.what()}});
			}
		}

		{
			std::lock_guard Guard(Lock);
			Responses.push_back(std::move(Response));
		}

		PostMessageW(Handle, ResponseMessage, 0, 0);
	}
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
		const FPath Cache = FState::DefaultDirectory() / "WebView";
		std::filesystem::create_directories(Cache);
		SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", Cache.c_str());
		winrt::init_apartment(winrt::apartment_type::single_threaded);
		const HRESULT Result = MddBootstrapInitialize2(0x00010008, L"", PACKAGE_VERSION{}, MddBootstrapInitializeOptions_None);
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

static FPath PickPath(HWND Window, bool Table)
{
	winrt::com_ptr<IFileOpenDialog> Dialog;
	winrt::check_hresult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(Dialog.put())));
	DWORD Flags = 0;
	winrt::check_hresult(Dialog->GetOptions(&Flags));
	Flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST;
	if (Table)
	{
		const COMDLG_FILTERSPEC Filter{L"Game tables (*.tbl, *.msg)", L"*.tbl;*.msg"};
		winrt::check_hresult(Dialog->SetFileTypes(1, &Filter));
		winrt::check_hresult(Dialog->SetTitle(L"Select a game data table"));
	}
	else
	{
		const COMDLG_FILTERSPEC Filter{L"Granblue Fantasy: Relink", L"granblue_fantasy_relink.exe"};
		winrt::check_hresult(Dialog->SetFileTypes(1, &Filter));
	}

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
	if (IsIconic(Window))
	{
		ShowWindow(Window, SW_RESTORE);
	}

	SetForegroundWindow(Window);
}
