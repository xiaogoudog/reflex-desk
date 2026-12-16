CC ?= cc
PROJECT_CPPFLAGS := -D_GNU_SOURCE -Inative/include -Ibackend
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra
LDLIBS += -lmicrohttpd -lcurl -ljansson -lsqlite3 -lm -pthread
BUILD := build
SERVER_SRC := $(wildcard backend/*.c)
SERVER_OBJ := $(patsubst backend/%.c,$(BUILD)/%.o,$(SERVER_SRC))
CORE := native/build/libreflex_core.a

.PHONY: all start test clean
all: $(BUILD)/reflex-server
start: all
	./$(BUILD)/reflex-server

$(CORE): $(filter-out native/src/cli_main.c,$(wildcard native/src/*.c)) native/include/reflex_core.h native/Makefile
	$(MAKE) -C native build/libreflex_core.a
$(BUILD):
	mkdir -p $(BUILD)
$(BUILD)/%.o: backend/%.c backend/desk.h native/include/reflex_core.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(PROJECT_CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@
$(BUILD)/reflex-server: $(SERVER_OBJ) $(CORE)
	$(CC) $(LDFLAGS) -o $@ $(SERVER_OBJ) $(CORE) $(LDLIBS)
$(BUILD)/http-test.o: backend/http.c backend/desk.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(PROJECT_CPPFLAGS) $(CFLAGS) -DREFLEX_TESTING -MMD -MP -c $< -o $@
$(BUILD)/fixture.o: tests/fixture.c backend/desk.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(PROJECT_CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@
$(BUILD)/reflex-test-server: $(filter-out $(BUILD)/http.o,$(SERVER_OBJ)) $(BUILD)/http-test.o $(BUILD)/fixture.o $(CORE)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test: all $(BUILD)/reflex-test-server
	$(MAKE) -C native test
	node native/tests/verify_parity.mjs
	PYTHONOPTIMIZE= python3 tests/service.py
clean:
	$(MAKE) -C native clean
	$(RM) -r $(BUILD)
-include $(wildcard $(BUILD)/*.d)
