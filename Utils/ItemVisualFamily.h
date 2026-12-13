#pragma once

// Optional, non-localized visual metadata collected by the Items.xml reader.
const char* ItemVisualFamily(unsigned id);

// Preserve long XML names for visual lookups without changing the engine item layout.
const char* VisualWeaponName(unsigned id);
