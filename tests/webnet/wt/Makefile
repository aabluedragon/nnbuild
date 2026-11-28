# Builds the WebTransport transport and its test programs on their own,
# without the game. See run.sh for what is done with them.
#
#   make            the test host and the self-test, for this machine
#   make asan       the same with the address and undefined-behaviour sanitizers
#   make win64      cross-compiled for 64-bit Windows (MinGW)
#   make win32      cross-compiled for 32-bit Windows (MinGW)
#   make clang      compiles the game's own files with clang++, as macOS would
#
# Add TEST_CERTS=1 to build the host with a throwaway certificate made on the
# spot (make_test_certs.py) instead of the game's built-in ones.
#
# Everything is written under OUT, never into the source tree.

THIS := $(abspath $(lastword $(MAKEFILE_LIST)))
ROOT := $(abspath $(dir $(THIS))/../../..)
OUT ?= $(or $(TMPDIR),/tmp)/nnb-webnet-wt
# Where the MinGW cross compilers are, with a slash at the end; empty when they are on PATH.
MINGW ?=

# The game's flags for its own C++, and for C libraries it carries.
GAME_CXXFLAGS := -std=gnu++14 -fno-exceptions -fno-rtti -funsigned-char -fwrapv -fno-strict-aliasing -O2 -Wall -Wextra
LIB_CFLAGS := -x c -std=gnu11 -w -O2

DEFINES := -DPTLS_HAVE_LOG=0

# What the game's makefile needs: these include paths for the libraries ...
LIB_INCLUDES := \
    -I$(ROOT)/source/quicly/include \
    -I$(ROOT)/source/quicly/deps/klib \
    -I$(ROOT)/source/picotls/include \
    -I$(ROOT)/source/picotls/deps/cifra/src \
    -I$(ROOT)/source/picotls/deps/cifra/src/ext \
    -I$(ROOT)/source/picotls/deps/micro-ecc

# ... these for webnet_wt.cpp (the engine's own include path, and two more) ...
MODULE_INCLUDES := \
    -I$(ROOT)/source/build/include \
    -I$(ROOT)/source/quicly/include \
    -I$(ROOT)/source/picotls/include

# ... and, on Windows only, this one in front of both.
# (MinGW also lacks posix_memalign(), which picotls.c names: see that header.)
WINDOWS_INCLUDES := -I$(ROOT)/source/quicly/win32-compat -include $(ROOT)/source/quicly/win32-compat/posix_memalign.h

LIB_SOURCES := \
    source/quicly/lib/bplus_ranges.c \
    source/quicly/lib/cc-cubic.c \
    source/quicly/lib/cc-pico.c \
    source/quicly/lib/defaults.c \
    source/quicly/lib/frame.c \
    source/quicly/lib/local_cid.c \
    source/quicly/lib/loss.c \
    source/quicly/lib/quicly.c \
    source/quicly/lib/ranges.c \
    source/quicly/lib/rate.c \
    source/quicly/lib/recvstate.c \
    source/quicly/lib/remote_cid.c \
    source/quicly/lib/sendstate.c \
    source/quicly/lib/sentmap.c \
    source/quicly/lib/streambuf.c \
    source/picotls/lib/picotls.c \
    source/picotls/lib/hpke.c \
    source/picotls/lib/cifra.c \
    source/picotls/lib/uecc.c \
    source/picotls/lib/cifra/aes128.c \
    source/picotls/lib/cifra/aes256.c \
    source/picotls/lib/cifra/chacha20.c \
    source/picotls/lib/cifra/x25519.c \
    source/picotls/deps/micro-ecc/uECC.c \
    source/picotls/deps/cifra/src/aes.c \
    source/picotls/deps/cifra/src/blockwise.c \
    source/picotls/deps/cifra/src/chacha20.c \
    source/picotls/deps/cifra/src/chash.c \
    source/picotls/deps/cifra/src/curve25519.c \
    source/picotls/deps/cifra/src/gcm.c \
    source/picotls/deps/cifra/src/gf128.c \
    source/picotls/deps/cifra/src/hmac.c \
    source/picotls/deps/cifra/src/modes.c \
    source/picotls/deps/cifra/src/poly1305.c \
    source/picotls/deps/cifra/src/sha256.c \
    source/picotls/deps/cifra/src/sha512.c

MODULE_SOURCES := \
    source/build/src/webnet_wt.cpp \
    source/build/src/webnet_wt_h3.cpp

# The certificates: the game's, or a throwaway one.
TEST_CERTS ?=
CERTS_SOURCE := source/build/src/webnet_certs.cpp

# ---- One build; the targets below call this file again with these set -----------

VARIANT ?= native
CC ?= gcc
CXX ?= g++
EXTRA ?=
EXE ?=
LIBS ?= -lm
O := $(OUT)/$(VARIANT)$(if $(TEST_CERTS),-testcerts)

LIB_OBJECTS := $(LIB_SOURCES:%.c=$(O)/%.o)
MODULE_OBJECTS := $(MODULE_SOURCES:%.cpp=$(O)/%.o)

ifeq ($(TEST_CERTS),)
CERTS_OBJECT := $(CERTS_SOURCE:%.cpp=$(O)/%.o)
else
CERTS_OBJECT := $(O)/test_certs.o
DEFINES += -DWT_TEST_CERTS
endif

.PHONY: all asan win64 win32 clang programs clean

all:
	@$(MAKE) --no-print-directory -f $(THIS) programs VARIANT=native

asan:
	@$(MAKE) --no-print-directory -f $(THIS) programs VARIANT=asan \
	    EXTRA="-g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined -DWEBNET_WT_ACCEPT_PER_SECOND=100000"

win64:
	@$(MAKE) --no-print-directory -f $(THIS) programs VARIANT=win64 \
	    CC=$(MINGW)x86_64-w64-mingw32-gcc CXX=$(MINGW)x86_64-w64-mingw32-g++ EXE=.exe \
	    EXTRA="$(WINDOWS_INCLUDES)" LIBS="-static -lws2_32 -ladvapi32"

win32:
	@$(MAKE) --no-print-directory -f $(THIS) programs VARIANT=win32 \
	    CC=$(MINGW)i686-w64-mingw32-gcc CXX=$(MINGW)i686-w64-mingw32-g++ EXE=.exe \
	    EXTRA="$(WINDOWS_INCLUDES)" LIBS="-static -lws2_32 -ladvapi32"

clang:
	@mkdir -p $(OUT)/clang
	@for f in $(MODULE_SOURCES) $(CERTS_SOURCE); do \
	    echo "clang++ $$f"; \
	    clang++ $(GAME_CXXFLAGS) $(MODULE_INCLUDES) $(DEFINES) -c $(ROOT)/$$f -o $(OUT)/clang/$$(basename $$f).o || exit 1; \
	done

programs: $(O)/echo_host$(EXE) $(O)/selftest$(EXE)

$(O)/echo_host$(EXE): $(O)/tests/webnet/wt/echo_host.o $(MODULE_OBJECTS) $(CERTS_OBJECT) $(LIB_OBJECTS)
	$(CXX) $(EXTRA) -o $@ $^ $(LIBS)

$(O)/test_certs.cpp: $(ROOT)/tests/webnet/wt/make_test_certs.py
	@mkdir -p $(dir $@)
	python3 -I $< $@

$(O)/test_certs.o: $(O)/test_certs.cpp
	$(CXX) $(GAME_CXXFLAGS) $(EXTRA) $(MODULE_INCLUDES) -c $< -o $@

$(O)/selftest$(EXE): $(O)/tests/webnet/wt/selftest.o $(O)/source/build/src/webnet_wt_h3.o
	$(CXX) $(EXTRA) -o $@ $^ $(LIBS)

$(O)/%.o: $(ROOT)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) $(EXTRA) $(LIB_INCLUDES) $(DEFINES) -MMD -MP -c $< -o $@

$(O)/%.o: $(ROOT)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(GAME_CXXFLAGS) $(EXTRA) $(MODULE_INCLUDES) -I$(ROOT)/source/build/src $(DEFINES) -MMD -MP -c $< -o $@

-include $(LIB_OBJECTS:.o=.d) $(MODULE_OBJECTS:.o=.d) $(CERTS_OBJECT:.o=.d) $(O)/tests/webnet/wt/echo_host.d $(O)/tests/webnet/wt/selftest.d

clean:
	rm -rf $(OUT)
