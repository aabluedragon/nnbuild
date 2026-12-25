// --update: NNBuild gets its latest release and takes its own place (update.cpp).
#pragma once

#include <stdint.h>
#include <functional>
#include <string>

struct nnb_update_t
{
    enum { FAILED, LATEST, UPDATED, BUSY } result;
    std::string version;       // of the latest release, if that is known
    std::string program;       // where the program is
    std::string text;          // what has happened, for the user
};

// Says how far the download is: <got> of <all> bytes. Returning false gives up.
typedef bool (*nnb_updatetell_t)(const char *what, int64_t got, int64_t all);

// A server can withdraw permission while the download is in progress or
// immediately before the staged files replace the running installation.
using nnb_updatepermit_t = std::function<bool()>;
nnb_update_t NNB_Update(nnb_updatetell_t tell, nnb_updatepermit_t const &permit = {});
// Deletes what an update before had to leave.
void NNB_UpdateTidy(void);
