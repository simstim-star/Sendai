#pragma once

#include "camera.h"
#include "renderer/renderer.h"
#include "scene.h"
#include "timer.h"
#include "ui/ui.h"

typedef struct Sendai
{
	CONST PWSTR Title;
	PWSTR Window;
	HINSTANCE hInstance;
	HWND hWnd;
	BOOL bRunning;

	R_Core RendererCore;

	S_UI UI;
	R_Camera Camera;
	S_StepTimer Timer;
	S_Scene Scene;
	UINT FrameCounter;
} Sendai;

INT S_Run(VOID);

VOID S_DoNothing(Sendai *const Engine);
VOID S_FileOpen(Sendai *const Engine);
VOID S_CubemapOpen(Sendai *const Engine);
VOID S_WireframeMode(Sendai *const Engine);
VOID S_GridMode(Sendai *const Engine);