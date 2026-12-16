#pragma once

#include "Files.h"

class FFrontendBuild final
{
	public:
		static void Build(const FPath& Source,
			const FPath& Integration,
			const FPath& Packages,
			const FPath& Workspace,
			const FPath& Output);
};
