#include "core/pch.h"

#include "core/engine.h"

INT CALLBACK
wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nCmdShow)
{
	UNREF_PARAMS(hInstance, hPrevInstance, lpCmdLine, nCmdShow);
	return S_Run();
}