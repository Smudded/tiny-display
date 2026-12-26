#pragma once

// Raise this with every change to the firmware that the apps should offer to displays that have an older one.
// The display reports it, and tools/bundle.js puts it in the apps along with the firmware.
constexpr int VERSION = 4;
