// A match as a live stream: the demo that is being recorded (nnbdemo.h), sent to
// a web server while it is written. (build/src/nnbdemolive.cpp.)
//
// There the demo is one file that grows, the same as the one on this computer:
// first a PUT of its beginning, then about once a second a PUT of what was added,
// with "Content-Range: bytes <first>-<last>/*". Viewers read that file, with
// NNBuild: nnbdemofeed.h. The next map's demo is the next file, under the name
// that NNB_DemoPartName gives it, and the end of the one before says that there
// is one.
#pragma once
#ifndef nnbdemolive_h_
#define nnbdemolive_h_

#include <stdint.h>
#include <string>
#include <vector>

// Where to: an address that takes PUT requests, or a file or folder (of a web
// server on this computer). Empty: no stream. And how many seconds after it was
// recorded it is sent, for matches in which a viewer could tell a player where
// the others are.
extern char g_nnbDemoStream[1024];
extern int g_nnbDemoStreamDelay;

// The demo of part <part> of the match begins.
void NNB_DemoLiveBegin(int part);
// What was written of it. Leaves <bytes> empty.
void NNB_DemoLiveAdd(std::vector<uint8_t> &bytes);
// It is complete.
void NNB_DemoLiveEnd(void);
// Sends what is to be sent; to be called often.
void NNB_DemoLivePoll(void);
// Waits until all is sent, for <ms> at most.
void NNB_DemoLiveFinish(int ms);

#endif
