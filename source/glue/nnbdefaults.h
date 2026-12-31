#pragma once
//
// Defaults shared by every game in the program.
//

// The public lobby (masterserver). A game reports its internet matches here and
// asks here for the list of matches, unless another lobby is named with
// cl_masterserver, --masteraddr, --advertise and the like.
#define NNB_DEFAULT_MASTERSERVER "nnb.ms.nukemnet.com"

// A local client needs its own socket, distinct from the usual server port.
#define NNB_JOIN_PORT 23530

// This program's release number, the same for every game in it, and the name
// it goes by as a source port (a match on the lobby's list says which program
// hosts it; see Masterserver_SetInfo). A release changes the number here and
// the default in platform/package.sh.
#define NNB_VERSION     "1.0.106"
#define NNB_SOURCE_PORT "nnbuild"
