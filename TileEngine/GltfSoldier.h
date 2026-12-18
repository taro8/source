#pragma once

#include "types.h"

class SOLDIERTYPE;

// Per-frame delay for opted-in linear transitions, in milliseconds.
INT16 GltfAnimationDelay(const SOLDIERTYPE& soldier, INT16 fallback);
void RestartGltfFireAnimation(UINT16 slot);
// Game-thread inventory mutations. A null owner invalidates all appearances.
void NotifyGltfEquipmentChanged(const SOLDIERTYPE* soldier);
void NotifyGltfShot(UINT16 slot, UINT32 owner);

void PreloadGltfMovement(const char* source);

// Collect completed jobs and attempt one dispatch before tactical simulation.
void ServiceGltfEarly();

// Drop cached color references on the next draw after palette changes.
void InvalidateGltfPalettes();

// Publish ready jobs before the first world pass. Never wait for a worker.
void CollectGltfBeforeDraw();

// After tactical drawing, refresh settings and dispatch requests before presentation.
void PollGltfRenderSettings();

// Collect completed sprites and schedule background work after presenting a tactical frame.
void ServiceGltfWarmup();

// Returns false when the caller should use the existing sprite path.
bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds, int zStripIndex);
