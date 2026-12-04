#pragma once

void Require(bool Condition, const char* Description);

int RunActionTrackTests();
int RunCoreTests(int Count, wchar_t** Arguments);
int RunImportTests(int Count, wchar_t** Arguments);
