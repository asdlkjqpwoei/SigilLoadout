#include "Tests.h"

#include <iostream>
#include <stdexcept>
#include <string_view>

int wmain(int Count, wchar_t** Arguments)
{
	if (Count == 1)
	{
		return RunCoreTests(Count, Arguments);
	}

	const std::wstring_view Mode = Arguments[1];

	if (Mode == L"tracks" && Count == 2)
	{
		return RunActionTrackTests();
	}

	if (Mode == L"core" && (Count == 4 || Count == 5))
	{
		return RunCoreTests(Count - 1, Arguments + 1);
	}

	if (Mode == L"imports")
	{
		return RunImportTests(Count - 1, Arguments + 1);
	}

	std::cerr << "Usage: SigilLoadoutTest [core <game directory> <custom table directory> [assets directory]]\n"
				 "       SigilLoadoutTest imports <mod directory> <custom data directory> <scratch state directory>\n";
	return 2;
}

void Require(bool Condition, const char* Description)
{
	if (!Condition)
	{
		throw std::runtime_error(Description);
	}
}
