#pragma once

// Raise this with every change to the firmware that the apps should offer to displays that have an older one.
// The display reports it, tools/bundle.js puts it in the apps along with the firmware, and tools/publish.js publishes it.
constexpr int VERSION = 7;

// The oldest app that can work with this firmware, as counted by APP in app/update.js. Older ones do not install it.
constexpr int NEEDS = 1;
