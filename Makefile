# BoingCast build.
#   make pc          C modules and tests with the host compiler
#   make test-pc     run the PC tests
#   make amiga       the same with vbcc for AmigaOS (68020)
#   make SANITIZE=1  PC build with ASan/UBSan
# VBCC points at a vbcc built from source (vc, vbccm68k, vasm, vlink).

VBCC     ?= /opt/vbcc
CC       ?= cc
CFLAGS   ?= -O2
PCFLAGS  := -std=c99 -pedantic -Wall -Wextra -Werror -Wno-unused-function $(CFLAGS)
ifeq ($(SANITIZE),1)
PCFLAGS  += -fsanitize=address,undefined -fno-omit-frame-pointer -g
endif
VC       := VBCC=$(VBCC) PATH=$(VBCC)/bin:$$PATH vc +aos68k
AFLAGS   := -c99 -O2 -cpu=68020 -warn=-1 -dontwarn=307 -dontwarn=166 -dontwarn=163

CORE_SRC := src/core/bc_error.c src/audio/bc_ring.c src/audio/bc_alac.c
TESTS    := test_basics

PC_DIR   := build/pc
AM_DIR   := build/amiga

.PHONY: all pc amiga test-pc clean
all: pc

pc: $(addprefix $(PC_DIR)/,$(TESTS))
amiga: $(addprefix $(AM_DIR)/,$(TESTS))

$(PC_DIR)/%: tests/%.c $(CORE_SRC) $(wildcard src/*/*.h) tests/bc_test.h
	@mkdir -p $(PC_DIR)
	$(CC) $(PCFLAGS) -o $@ $< $(CORE_SRC)

$(AM_DIR)/%: tests/%.c $(CORE_SRC) $(wildcard src/*/*.h) tests/bc_test.h
	@mkdir -p $(AM_DIR)
	$(VC) $(AFLAGS) -o $@ $< $(CORE_SRC)

test-pc: pc
	@set -e; for t in $(TESTS); do ./$(PC_DIR)/$$t > $(PC_DIR)/$$t.tap || \
	  { cat $(PC_DIR)/$$t.tap; exit 1; }; tail -1 $(PC_DIR)/$$t.tap; done

clean:
	rm -rf build
