#pragma once

// A headless host occupies the coordinator index, never a playable
// place. Shared tables must cover indices 0 through 16 inclusive.
#define NNB_MAX_SLOTS 17
