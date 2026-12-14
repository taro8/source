#pragma once

#include "types.h"

class SOLDIERTYPE;

void PreloadGltfMovement(const char* source);

// Poll once per tactical frame, outside the draw and bounds passes.
void PollGltfRenderSettings();

// Process at most one queued view after presenting a tactical frame.
void FillGltfSoldierDirection();

// Returns false when the caller should use the existing sprite path.
bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds, int zStripIndex);
