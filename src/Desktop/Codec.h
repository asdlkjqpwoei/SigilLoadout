#pragma once

#include "Files.h"

#include <Windows.h>

class FCodec final
{
public:
	explicit FCodec(FPath Executable);
	~FCodec();

	FCodec(const FCodec&) = delete;
	FCodec& operator=(const FCodec&) = delete;

	FValue Call(std::string_view Method, const FValue& Arguments);
	void Start();
	void Stop() noexcept;

	inline bool IsRunning() const { return Process != nullptr; }

protected:
	std::string ReadMessage();
	void SendMessage(const FValue& Request);

private:
	FPath Executable;
	std::string Received;
	HANDLE ReadPipe = nullptr;
	HANDLE WritePipe = nullptr;
	HANDLE Process = nullptr;
	HANDLE Job = nullptr;
};
