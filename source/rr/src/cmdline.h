// Redneck Rampage and Duke3D expose the same command-line interface declarations.
// Keep this local path for existing includes, but maintain the declarations once.
#pragma once
#include "../../duke3d/src/cmdline.h"

#ifndef NETCODE_DISABLE
void G_ResolveLobbyOptions();
#endif
