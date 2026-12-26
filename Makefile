# GameHub Zero — Makefile
# Build na x86_64 (dev/testy/symulator) oraz cross na aarch64 (urządzenie).

CC      ?= gcc
TARGET  ?=
ifneq ($(TARGET),)
CC       = $(TARGET)-linux-gnu-gcc
endif

CFLAGS  ?= -std=c99 -Wall -Wextra -Wno-format-truncation -O2 -g
CPPFLAGS = -D_GNU_SOURCE -Isrc -Isrc/core -Isrc/ui \
           -Ivendor/sqlite-amalgamation-master -Ivendor/font8x8-master
LDLIBS   = -lm -lpthread

SQLITE  = vendor/sqlite-amalgamation-master/sqlite3.c

CORE_SRC = $(wildcard src/core/*.c) $(wildcard src/backends/*.c)
UI_SRC   = $(wildcard src/ui/*.c)
LIB_SRC  = $(CORE_SRC) $(UI_SRC)
MAIN_SRC = src/main.c

LIB_OBJ  = $(LIB_SRC:.c=.o)
MAIN_OBJ = $(MAIN_SRC:.c=.o)
SQLITE_OBJ = vendor/sqlite-amalgamation-master/sqlite3.o

TEST_SRC = $(wildcard tests/test_*.c)
TEST_BIN = gz_tests

.PHONY: all clean test test-i18n test-emulator-install sim deb

all: gamehub-zero

gamehub-zero: $(LIB_OBJ) $(MAIN_OBJ) $(SQLITE_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -MMD -MP -c -o $@ $<

# zależności nagłówków — zmiana *.h przekompilowuje wszystkie pliki, które
# go używają (wcześniej stary .o ze starą strukturą = cicha korupcja pamięci)
-include $(LIB_OBJ:.o=.d) $(MAIN_OBJ:.o=.d)

vendor/sqlite-amalgamation-master/sqlite3.o: $(SQLITE)
	$(CC) $(CFLAGS) -w -O2 -c -o $@ $<

# --- cross static aarch64-linux-musl przez zig (pip install ziglang) ---
# cortex_a53 bez rozszerzeń krypto (aes/sha2) — inaczej SIGILL na RP3A0
# (patrz docs/audit.md §1; ten sam constraint co w Gh0st SDK).
ZIG_CPU ?= cortex_a53

zig:
	python3 -m ziglang cc -std=c99 -O2 -D_GNU_SOURCE -target aarch64-linux-musl \
	  -mcpu=$(ZIG_CPU) -Isrc -Isrc/core -Isrc/ui \
	  -Ivendor/sqlite-amalgamation-master -Ivendor/font8x8-master \
	  -o gamehub-zero-aarch64 \
	  $(CORE_SRC) $(UI_SRC) $(MAIN_SRC) $(SQLITE) -lm -Wl,-s

# --- testy jednostkowe ---
$(TEST_BIN): $(LIB_OBJ) $(SQLITE_OBJ) $(TEST_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(TEST_SRC) $(LIB_OBJ) $(SQLITE_OBJ) $(LDLIBS)

test-i18n:
	python3 scripts/check_i18n.py .

test-emulator-install:
	python3 scripts/check_emulator_install.py .

test: test-i18n test-emulator-install $(TEST_BIN)
	./$(TEST_BIN)

# --- symulator: klatki UI do katalogu ---
sim: gamehub-zero
	./scripts/run_sim.sh

deb: gamehub-zero
	./scripts/make_deb.sh

clean:
	rm -f $(LIB_OBJ) $(MAIN_OBJ) $(SQLITE_OBJ) gamehub-zero $(TEST_BIN) $(LIB_OBJ:.o=.d) $(MAIN_OBJ:.o=.d)
	rm -rf dist
