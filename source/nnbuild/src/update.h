// --update: NNBuild gets its latest release and takes its own place (update.cpp).
#pragma once

#include <stdint.h>
#include <string>

struct nnb_update_t
{
    enum { FAILED, LATEST, UPDATED } result;
    std::string version;       // of the latest release, if that is known
    std::string program;       // where the program is
    std::string text;          // what has happened, for the user
};

// Says how far the download is: <got> of <all> bytes. Returning false gives up.
typedef bool (*nnb_updatetell_t)(const char *what, int64_t got, int64_t all);

nnb_update_t NNB_Update(nnb_updatetell_t tell);
// Deletes what an update before had to leave.
void NNB_UpdateTidy(void);
