CC      := gcc
CFLAGS  := -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -O2 -Iinclude -pthread
ASAN    := -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS := -pthread -lssl -lcrypto

COMMON_SRCS := \
	src/common/log.c \
	src/common/crypto_hash.c \
	src/common/codec.c \
	src/common/auth_config.c \
	src/common/threadpool.c \
	src/common/net.c

COMMON_OBJS := $(patsubst src/common/%.c,build/%.o,$(COMMON_SRCS))
LIB_COMMON  := build/libaegis_common.a

CLIENT_P4_SRCS := \
	src/client/cache.c \
	src/client/state.c

.PHONY: all check-headers test test-cache clean

all: $(LIB_COMMON)

build/%.o: src/common/%.c include/aegis_types.h include/aegis_proto.h include/aegis_common.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB_COMMON): $(COMMON_OBJS)
	ar rcs $@ $^

check-headers:
	printf '#include "aegis_common.h"\n' | $(CC) $(CFLAGS) -x c -fsyntax-only -

test:
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(COMMON_SRCS) tests/unit/test_common.c -o build/test_common $(LDFLAGS)
	./build/test_common

test-cache: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(CLIENT_P4_SRCS) tests/unit/test_cache.c $(LIB_COMMON) -o build/test_cache $(LDFLAGS) -lsqlite3
	./build/test_cache

clean:
	rm -rf build
