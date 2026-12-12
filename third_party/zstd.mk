# Builds the Zstandard decompressor into a single static library.
# Usage: make -f third_party/zstd.mk OUT=<dir> CC=<cc> AR=<ar> EXTRA_CFLAGS=<flags>

THIS_DIR := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
ZSTD_DIR := $(THIS_DIR)/zstd

SRCS := $(wildcard $(ZSTD_DIR)/common/*.c) $(wildcard $(ZSTD_DIR)/decompress/*.c)
OBJS := $(patsubst $(ZSTD_DIR)/%.c,$(OUT)/%.o,$(SRCS))
LIB  := $(OUT)/libzstd_lsnx.a

# Plain C on every platform: the assembly decoder is x86-64 only, and decompression runs on one thread.
ZSTD_CFLAGS := -O2 -I$(ZSTD_DIR) -I$(ZSTD_DIR)/common -DZSTD_DISABLE_ASM -DZSTD_LEGACY_SUPPORT=0 $(EXTRA_CFLAGS)

all: $(LIB)

$(LIB): $(OBJS)
	@echo "zstd: archiving $(notdir $@)"
	@rm -f $@
	@$(AR) rcs $@ $^

$(OUT)/%.o: $(ZSTD_DIR)/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(ZSTD_CFLAGS) -c $< -o $@

.PHONY: all
