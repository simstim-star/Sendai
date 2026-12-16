#pragma once
#include "render_types.h"

#define IS_LIGHT_ACTIVE(mask, i) (((mask) >> (i)) & 1)

typedef struct S_Scene S_Scene;
typedef struct R_Camera R_Camera;
typedef struct R_Core R_Core;

VOID R_LightsInit(S_Scene *CONST Scene, CONST R_Camera *CONST Camera);
VOID CmdList_RegisterDrawLightBillboards(R_Core *CONST Renderer,
										 CONST R_Light *CONST Lights,
										 BYTE ActiveLightMask,
										 R_MeshConstants *CONST MeshConstants);
