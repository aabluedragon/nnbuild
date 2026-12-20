// The program that holds Exhumed / PowerSlave alone (the makefile's "kexhumed").
//
// In the combined program the engine's entry point is the game selector
// (source/nnbuild/src/gameselect.cpp), which starts the chosen game and passes
// the engine's callbacks on to it. For that, this game's own copies carry the
// prefix "Exhumed_". A program with Exhumed alone has no selector, so here the
// engine's names lead straight to the game.
//
// The web build is such a program: the WebAssembly tools cannot join several
// games into one (docs/src/building/web.md). The makefile leaves this file out
// of the combined program.

#include "build.h"
#include "baselayer.h"
#include "nnbstandalone.h"

int Exhumed_app_main(int argc, char const * const * argv);  // exhumed.cpp
const char *Exhumed_G_DefaultDefFile(void);                  // common.cpp
void Exhumed_faketimerhandler(void);                         // exhumed.cpp

int app_main(int argc, char const * const * argv)
{
    return NNB_StandaloneMain(argc, argv, "exhumed", Exhumed_app_main);
}

const char *G_DefaultDefFile(void)
{
    return Exhumed_G_DefaultDefFile();
}

void faketimerhandler(void)
{
    Exhumed_faketimerhandler();
}

// ---- Script mods (source/glue/nnbjs.h) ------------------------------------
//
// The script runtime is part of the combined program (source/nnbuild/src), so
// a program that holds this game alone runs no scripts: the game's calls into
// it do nothing. Server scripts run on desktop hosts, never in a web page.
#include "nnbjs.h"

void NNBJS_SetGenericMode(int) { }
void NNBJS_Init(void) { }
void NNBJS_Shutdown(void) { }
void NNBJS_RunFrame(int) { }
void NNBJS_DispatchCommands(void) { }
void NNBJS_SetServices(const nnbjs_services_t *) { }
int NNBJS_QueueServerCommand(int, const char *) { return 0; }
int NNBJS_IsServerCommandText(const char *text) { return NNBJS_ServerCommandSyntax(text); } // a player without scripts still sends "!cmd" to the host
void NNBJS_FireChat(const char *, int, const char *) { }
