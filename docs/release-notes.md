NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Fix browser multiplayer joins across all supported games. Web clients no longer
try the native UDP NAT-punch fallback, which is unavailable in browsers and
could throw while resolving numeric server addresses in the 64-bit WebAssembly
build. Browsers continue to connect directly with WebTransport or WebRTC.

The network protocol remains version 22, so 1.0.63 and 1.0.64 can play
together.
