# Builds Mbed TLS into a single static library.
# Usage: make -f third_party/mbedtls.mk OUT=<dir> CC=<cc> AR=<ar> EXTRA_CFLAGS=<flags>

THIS_DIR    := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
MBEDTLS_DIR := $(THIS_DIR)/mbedtls
CONFIG      := $(THIS_DIR)/config/lsnx_mbedtls_config.h

SRCS := $(wildcard $(MBEDTLS_DIR)/library/*.c)
OBJS := $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OUT)/%.o,$(SRCS))
LIB  := $(OUT)/libmbedtls_lsnx.a

MBEDTLS_CFLAGS := -O2 -I$(MBEDTLS_DIR)/include -I$(THIS_DIR)/config \
	-DMBEDTLS_USER_CONFIG_FILE='"lsnx_mbedtls_config.h"' $(EXTRA_CFLAGS)

all: $(LIB)

$(LIB): $(OBJS)
	@echo "mbedtls: archiving $(notdir $@)"
	@rm -f $@
	@$(AR) rcs $@ $^

$(OUT)/%.o: $(MBEDTLS_DIR)/library/%.c $(CONFIG)
	@mkdir -p $(OUT)
	@$(CC) $(MBEDTLS_CFLAGS) -c $< -o $@

.PHONY: all
