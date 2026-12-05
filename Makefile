CC          := gcc
CFLAGS      := -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -O2 -Iinclude -pthread
ASAN        := -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS     := -pthread -lssl -lcrypto
SQLITE_LIBS := -lsqlite3

# ---- Module source groups (7-person parallel ownership) ----
COMMON_SRCS := \
	src/common/log.c \
	src/common/crypto_hash.c \
	src/common/codec.c \
	src/common/auth_config.c \
	src/common/threadpool.c \
	src/common/net.c

COORD_CORE_SRCS := \
	src/coordinator/coord_db.c \
	src/coordinator/coord_service.c

COORD_ALL_SRCS := \
	src/coordinator/coord_main.c \
	$(COORD_CORE_SRCS) \
	src/coordinator/callbacks.c \
	src/coordinator/api_status.c \
	src/coordinator/replication.c \
	src/coordinator/repair.c

STORAGE_ALL_SRCS := \
	src/storage/storage_main.c \
	src/storage/disk.c

CLIENT_P4_SRCS := \
	src/client/cache.c \
	src/client/state.c

UI_SRCS := \
	src/ui/ui_http.c

CLIENT_ALL_SRCS := \
	src/client/client_main.c \
	$(CLIENT_P4_SRCS) \
	src/client/offline_queue.c \
	src/client/syncer.c \
	$(UI_SRCS)

COMMON_OBJS := $(patsubst src/common/%.c,build/%.o,$(COMMON_SRCS))
LIB_COMMON  := build/libaegis_common.a

BIN_COORD   := bin/aegis-coordinator
BIN_STORAGE := bin/aegis-storage
BIN_CLIENT  := bin/aegis-client

# Detect which full daemons have all required teammate sources merged.
HAVE_COORD_ALL   := $(if $(filter $(words $(COORD_ALL_SRCS)),$(words $(wildcard $(COORD_ALL_SRCS)))),yes,no)
HAVE_STORAGE_ALL := $(if $(filter $(words $(STORAGE_ALL_SRCS)),$(words $(wildcard $(STORAGE_ALL_SRCS)))),yes,no)
HAVE_CLIENT_ALL  := $(if $(filter $(words $(CLIENT_ALL_SRCS)),$(words $(wildcard $(CLIENT_ALL_SRCS)))),yes,no)

AVAILABLE_BINS :=
ifeq ($(HAVE_COORD_ALL),yes)
AVAILABLE_BINS += $(BIN_COORD)
endif
ifeq ($(HAVE_STORAGE_ALL),yes)
AVAILABLE_BINS += $(BIN_STORAGE)
endif
ifeq ($(HAVE_CLIENT_ALL),yes)
AVAILABLE_BINS += $(BIN_CLIENT)
endif

.PHONY: all asan check-headers test test-common test-coord test-callbacks \
        test-cache test-sync test-storage test-ui test-unit \
        docker-up docker-down test-e2e test-e2e-fast clean

all: $(LIB_COMMON) build/ui_http.o $(AVAILABLE_BINS)
	@echo "Built libaegis_common.a + ui_http.o $(if $(AVAILABLE_BINS),+ $(AVAILABLE_BINS),)."
	@if [ "$(HAVE_COORD_ALL)" != "yes" ]; then \
		echo "  [waiting] bin/aegis-coordinator needs P3 (callbacks, api_status) & P6 (replication, repair)"; \
	fi
	@if [ "$(HAVE_STORAGE_ALL)" != "yes" ]; then \
		echo "  [waiting] bin/aegis-storage needs P6 (storage_main, disk)"; \
	fi
	@if [ "$(HAVE_CLIENT_ALL)" != "yes" ]; then \
		echo "  [waiting] bin/aegis-client needs P5 (client_main, offline_queue, syncer)"; \
	fi

build/%.o: src/common/%.c include/aegis_types.h include/aegis_proto.h include/aegis_common.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/ui_http.o: src/ui/ui_http.c include/aegis_client_internal.h include/aegis_common.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB_COMMON): $(COMMON_OBJS)
	ar rcs $@ $^

# ---- Full daemon binaries (used by `make all` and Dockerfiles) ----
$(BIN_COORD): $(COORD_ALL_SRCS) $(LIB_COMMON) include/aegis_coord_internal.h
	@mkdir -p bin
	$(CC) $(CFLAGS) $(COORD_ALL_SRCS) $(LIB_COMMON) -o $@ $(LDFLAGS) $(SQLITE_LIBS)

$(BIN_STORAGE): $(STORAGE_ALL_SRCS) $(LIB_COMMON)
	@mkdir -p bin
	$(CC) $(CFLAGS) $(STORAGE_ALL_SRCS) $(LIB_COMMON) -o $@ $(LDFLAGS)

$(BIN_CLIENT): $(CLIENT_ALL_SRCS) $(LIB_COMMON) include/aegis_client_internal.h
	@mkdir -p bin
	$(CC) $(CFLAGS) $(CLIENT_ALL_SRCS) $(LIB_COMMON) -o $@ $(LDFLAGS) $(SQLITE_LIBS)

# ---- Sanitizer build ----
asan: $(LIB_COMMON)
	@mkdir -p bin build
	@if [ "$(HAVE_COORD_ALL)" = "yes" ]; then \
		$(CC) $(CFLAGS) $(ASAN) $(COORD_ALL_SRCS) $(COMMON_SRCS) -o bin/aegis-coordinator-asan $(LDFLAGS) $(SQLITE_LIBS); \
	fi
	@if [ "$(HAVE_STORAGE_ALL)" = "yes" ]; then \
		$(CC) $(CFLAGS) $(ASAN) $(STORAGE_ALL_SRCS) $(COMMON_SRCS) -o bin/aegis-storage-asan $(LDFLAGS); \
	fi
	@if [ "$(HAVE_CLIENT_ALL)" = "yes" ]; then \
		$(CC) $(CFLAGS) $(ASAN) $(CLIENT_ALL_SRCS) $(COMMON_SRCS) -o bin/aegis-client-asan $(LDFLAGS) $(SQLITE_LIBS); \
	fi
	$(CC) $(CFLAGS) $(ASAN) $(UI_SRCS) $(CLIENT_P4_SRCS) src/client/offline_queue.c $(COMMON_SRCS) tests/unit/test_ui_http.c -o build/test_ui_http $(LDFLAGS) $(SQLITE_LIBS)

check-headers:
	printf '#include "aegis_common.h"\n' | $(CC) $(CFLAGS) -x c -fsyntax-only -
	printf '#include "aegis_coord_internal.h"\n' | $(CC) $(CFLAGS) -x c -fsyntax-only -
	printf '#include "aegis_client_internal.h"\n' | $(CC) $(CFLAGS) -x c -fsyntax-only -

# ---- Unit Tests (ASan + UBSan) ----
test: test-common

test-common:
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(COMMON_SRCS) tests/unit/test_common.c -o build/test_common $(LDFLAGS)
	./build/test_common

test-coord: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(COORD_CORE_SRCS) $(COMMON_SRCS) tests/unit/test_coord_db.c -o build/test_coord_db $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_coord_db

test-callbacks: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) src/coordinator/callbacks.c src/coordinator/api_status.c $(COMMON_SRCS) tests/unit/test_callbacks.c -o build/test_callbacks $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_callbacks

test-cache: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(CLIENT_P4_SRCS) $(COMMON_SRCS) tests/unit/test_cache.c -o build/test_cache $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_cache

test-sync: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) -Dmain=aegis_client_cli_main -c src/client/client_main.c -o build/client_main_test.o
	$(CC) $(CFLAGS) $(ASAN) build/client_main_test.o src/client/offline_queue.c src/client/syncer.c $(CLIENT_P4_SRCS) $(UI_SRCS) $(COMMON_SRCS) tests/unit/test_sync.c -o build/test_sync $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_sync

test-storage: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) src/storage/disk.c src/coordinator/replication.c src/coordinator/repair.c $(COORD_CORE_SRCS) $(COMMON_SRCS) tests/unit/test_storage_repair.c -o build/test_storage_repair $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_storage_repair

test-ui: $(LIB_COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $(ASAN) $(UI_SRCS) $(CLIENT_P4_SRCS) src/client/offline_queue.c $(COMMON_SRCS) tests/unit/test_ui_http.c -o build/test_ui_http $(LDFLAGS) $(SQLITE_LIBS)
	./build/test_ui_http

test-unit: test-common test-coord test-ui
	@if [ -f tests/unit/test_callbacks.c ]; then $(MAKE) test-callbacks; fi
	@if [ -f tests/unit/test_cache.c ]; then $(MAKE) test-cache; fi
	@if [ -f tests/unit/test_sync.c ]; then $(MAKE) test-sync; fi
	@if [ -f tests/unit/test_storage_repair.c ]; then $(MAKE) test-storage; fi

# ---- Docker Chaos Lab & E2E ----
docker-up:
	docker compose -f deploy/docker-compose.yml up --build -d

docker-down:
	docker compose -f deploy/docker-compose.yml down -v --remove-orphans

test-e2e:
	bash tests/e2e/run_e2e.sh

test-e2e-fast:
	bash tests/e2e/run_e2e.sh --fast

clean:
	rm -rf build bin
