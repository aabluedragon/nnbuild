// Requests to web servers, for the programs and for the web build alike. (And in
// the programs for "file://<path>": a file of this computer, as if it were on one.)
//
// A request runs beside the game (a thread of its own; in a web page the
// browser's fetch) and is asked how far it is. Windows brings a client
// (WinHTTP); elsewhere libcurl is loaded when the first request is made, so
// that the program also starts on a system that has none.
#pragma once
#ifndef nnbhttp_h_
#define nnbhttp_h_

#include <stdint.h>
#include <map>
#include <string>
#include <vector>

struct nnb_httprequest_t
{
    std::string url, method;               // GET if empty
    std::vector<std::string> headers;      // "Name: value"
    std::string body;
    int64_t from = -1, to = -1;            // only from this byte on, and up to that one
    int32_t maxBytes = 0;                  // 0: no limit. Enforced while receiving, even between polls.
    bool followRedirects = true;
};

struct nnb_httpanswer_t
{
    int status = 0;                        // 0: there was none, see <error>
    std::string url, body, error;
    std::map<std::string, std::string> headers;        // names in lower case
};

typedef struct nnb_http_t nnb_http_t;

nnb_http_t *NNB_HttpStart(const nnb_httprequest_t &request);
// Whether all of it has come, or it failed.
bool NNB_HttpDone(nnb_http_t *h);
// The status as soon as the answer begins to come, else 0.
int NNB_HttpStatus(nnb_http_t *h);
// How long the answer is, or -1 when that is not known (yet).
int64_t NNB_HttpSize(nnb_http_t *h);
// A line of the answer's head, by its name in lower case, once there is a status.
std::string NNB_HttpHeader(nnb_http_t *h, const char *name);
// Moves what has come of the body behind <to>. The bytes moved.
size_t NNB_HttpTake(nnb_http_t *h, std::vector<uint8_t> &to);
// Why it failed; empty if it did not.
std::string NNB_HttpError(nnb_http_t *h);
// Ends it, also one that is still running.
void NNB_HttpFree(nnb_http_t *h);

// Lets a request go on while the caller has nothing else to do.
void NNB_HttpNap(void);
// Waits for all of it. False: an error, or a status that is not 2xx.
bool NNB_HttpGet(const std::string &url, std::vector<uint8_t> &body, int *status = nullptr);

#ifndef __EMSCRIPTEN__
// Runs a request in the caller's thread.
void NNB_HttpRun(const nnb_httprequest_t &request, nnb_httpanswer_t &answer);
#endif

#endif
