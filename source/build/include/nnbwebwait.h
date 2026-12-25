#pragma once

// One outstanding wait per single-threaded browser game. A negative delay
// waits for the next animation frame. Zero yields to pending browser events.
void nnb_webWait(int milliseconds);
