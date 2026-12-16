#include "core/pch.h"

#include "billboard.h"

CONST BillboardVertex BILLBOARD_VERTICES[4] = {
  {{-0.5f, -0.5f, 0.0f}, {0.0f, 1.0f}},
  {{-0.5f, 0.5f, 0.0f}, {0.0f, 0.0f}},
  {{0.5f, -0.5f, 0.0f}, {1.0f, 1.0f}},
  {{0.5f, 0.5f, 0.0f}, {1.0f, 0.0f}},
};