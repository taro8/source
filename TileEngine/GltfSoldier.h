#pragma once

#include "types.h"

class SOLDIERTYPE;

void RestartGltfFireAnimation(UINT16 slot);
void NotifyGltfShot(UINT16 slot, UINT32 owner);

void PreloadGltfMovement(const char* source);

// Poll once per tactical frame, outside the draw and bounds passes.
void PollGltfRenderSettings();

// Collect completed sprites and schedule background work after presenting a tactical frame.
void ServiceGltfWarmup();

// Returns false when the caller should use the existing sprite path.
bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds, int zStripIndex);
