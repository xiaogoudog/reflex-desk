CC      ?= gcc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Werror
LDLIBS  += -lm

BUILD_DIR := build
CORE_SRCS := src/date_util.c src/sha256.c src/text_parser.c src/metrics.c src/edgar.c src/risk_model.c src/archive.c
CORE_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(CORE_SRCS))

STATIC_LIB := $(BUILD_DIR)/libreflex_core.a
SHARED_LIB := $(BUILD_DIR)/libreflex_core.so
CLI_BIN    := $(BUILD_DIR)/reflex_core_cli
TEST_BIN   := $(BUILD_DIR)/test_reflex_core

.PHONY: all test clean

all: $(STATIC_LIB) $(SHARED_LIB) $(CLI_BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.c include/reflex_core.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) -fPIC -c $< -o $@

$(STATIC_LIB): $(CORE_OBJS)
	ar rcs $@ $^

$(SHARED_LIB): $(CORE_OBJS)
	$(CC) -shared $^ -o $@ $(LDFLAGS) $(LDLIBS)

$(CLI_BIN): src/cli_main.c $(STATIC_LIB)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) src/cli_main.c $(STATIC_LIB) -o $@ $(LDFLAGS) $(LDLIBS)

$(TEST_BIN): tests/test_reflex_core.c $(STATIC_LIB)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) -UNDEBUG tests/test_reflex_core.c $(STATIC_LIB) -o $@ $(LDFLAGS) $(LDLIBS)

test: $(TEST_BIN) $(CLI_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(BUILD_DIR)
