#include "GameSession.h"

#include "MasteryRuntime.h"

#include "native_api.h"
#include "native_internal.h"

#include <mutex>

static std::unique_ptr<FGameSession> Session;
static std::mutex SessionLock;

extern "C"
{
	__declspec(dllexport) void __cdecl SLW_Initialize(GBFR20_LogCallback Log);
	__declspec(dllexport) int __cdecl SLW_Start(const wchar_t* ModDirectory,
		FReadGameFile Read,
		FReleaseGameFile Release,
		FStoreGameFile Store,
		FCommitGameFiles Commit);
	__declspec(dllexport) void __cdecl SLW_Stop();
}

void __cdecl SLW_Initialize(GBFR20_LogCallback Log)
{
	GBFR20_SetLogCallback(Log);
	GBFR20_Initialize();
}

int __cdecl SLW_Start(const wchar_t* ModDirectory,
	FReadGameFile Read,
	FReleaseGameFile Release,
	FStoreGameFile Store,
	FCommitGameFiles Commit)
{
	std::lock_guard Guard(SessionLock);

	if (Session)
	{
		return 1;
	}

	try
	{
		Session = std::make_unique<FGameSession>(FPath(ModDirectory), FGameFileAccess{Read, Release, Store, Commit});
		Session->Start();
		return 1;
	}
	catch (const std::exception& Error)
	{
		gbfr::native::Log(Error.what());
		Session.reset();
		return 0;
	}
}

void __cdecl SLW_Stop()
{
	std::lock_guard Guard(SessionLock);
	Session.reset();
	FMasteryRuntime::Get().Clear();
	GBFR20_Shutdown();
}
