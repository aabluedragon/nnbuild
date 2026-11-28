# Builds the WebRTC transport (source/build/src/webnet_rtc.cpp), the part of
# Mbed TLS it uses (source/mbedtls) and the echo host that tests it, without
# the game.
#
#   make                  the echo host, with the game's own compiler flags
#   make asan             the same with address and undefined-behaviour checks,
#                         and with the test hook that fuzz.py and sctp_check.py use
#   make win64 win32      compiles everything for Windows with the MinGW cross
#                         compilers and links echo_host.exe
#   make OUT=<dir> ...    where the objects and programs go
#
# Nothing is written into the source tree.

ROOT := ../../..
OUT ?= $(or $(TMPDIR),/tmp)/nnb-webnet-rtc
# The folder that holds the MinGW cross compilers; empty when they are on PATH.
MINGW ?=
MINGW_PREFIX := $(if $(MINGW),$(MINGW)/,)

# The game's flags (Common.mak): its C++ is built like this, and code from
# other projects as C with warnings off.
CXXFLAGS := -std=gnu++14 -fno-exceptions -fno-rtti -funsigned-char -fwrapv -fno-strict-aliasing -O2 -Wall -Wextra
CFLAGS := -x c -std=gnu11 -w -funsigned-char -fwrapv -fno-strict-aliasing -O2
INCLUDES := -I$(ROOT)/source/build/include -I$(ROOT)/source/mbedtls/include

MBEDTLS := $(notdir $(basename $(wildcard $(ROOT)/source/mbedtls/library/*.c)))
MODULE := webnet_rtc webnet_certs

.PHONY: all asan win64 win32 clean
all: $(OUT)/native/echo_host
asan: $(OUT)/asan/echo_host
win64: $(OUT)/win64/echo_host.exe
win32: $(OUT)/win32/echo_host.exe

# $(1) name, $(2) C compiler, $(3) C++ compiler, $(4) extra compiler flags,
# $(5) what to link with, $(6) the program's suffix
define VARIANT
$(1)_OBJECTS := $$(MBEDTLS:%=$(OUT)/$(1)/mbedtls/%.o) $$(MODULE:%=$(OUT)/$(1)/%.o) $(OUT)/$(1)/echo_host.o

$(OUT)/$(1)/mbedtls/%.o: $(ROOT)/source/mbedtls/library/%.c
	@mkdir -p $$(dir $$@)
	$(2) $(CFLAGS) $(4) $(INCLUDES) -c $$< -o $$@

$(OUT)/$(1)/%.o: $(ROOT)/source/build/src/%.cpp $(ROOT)/source/build/include/webnet.h $(ROOT)/source/build/include/webnet_rtc_ids.h
	@mkdir -p $$(dir $$@)
	$(3) $(CXXFLAGS) $(4) $(INCLUDES) -c $$< -o $$@

$(OUT)/$(1)/echo_host.o: echo_host.cpp $(ROOT)/source/build/include/webnet.h
	@mkdir -p $$(dir $$@)
	$(3) $(CXXFLAGS) $(4) $(INCLUDES) -c $$< -o $$@

$(OUT)/$(1)/echo_host$(6): $$($(1)_OBJECTS)
	$(3) $(4) -o $$@ $$^ $(5)
endef

SANITIZE := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -DWEBNET_RTC_TEST_HOOKS

$(eval $(call VARIANT,native,$(CC),$(CXX),,,))
$(eval $(call VARIANT,asan,$(CC),$(CXX),$(SANITIZE),,))
# No -D_WIN32_WINNT here, as in the game's own build: the code must stay clear
# of functions newer than Windows XP without being told which Windows to expect.
$(eval $(call VARIANT,win64,$(MINGW_PREFIX)x86_64-w64-mingw32-gcc,$(MINGW_PREFIX)x86_64-w64-mingw32-g++,,-static -lws2_32,.exe))
$(eval $(call VARIANT,win32,$(MINGW_PREFIX)i686-w64-mingw32-gcc,$(MINGW_PREFIX)i686-w64-mingw32-g++,,-static -lws2_32,.exe))

clean:
	rm -rf $(OUT)/native $(OUT)/asan $(OUT)/win64 $(OUT)/win32
