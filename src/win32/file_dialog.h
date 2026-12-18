#pragma once
#include <ShObjIdl.h>

extern CONST COMDLG_FILTERSPEC GLTFModelsFilter[2];
extern CONST COMDLG_FILTERSPEC HDRModelsFilter[2];

PWSTR
Win32ShowFileDialog(CONST COMDLG_FILTERSPEC *CONST Filters, UINT FiltersSize);