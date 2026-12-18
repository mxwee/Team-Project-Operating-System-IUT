# Makefile draft

CC:=gcc
# let mxwee know when you add new codefiles to the repo pls

CFLAGS:=-Wall -Wextra -g -pthread -Iinclude -Isrc -MMD -MP
LDFLAGS:=-pthread

BUILD:=build

COMMON:=src/protocol.c

SERVER_SRC:=src/server.c src/jobs.c src/scheduler.c $(COMMON)
WORKER_SRC:=src/worker.c src/worker_job.c $(COMMON)
CLIENT_SRC:=src/client.c $(COMMON)

SERVER_OBJ:= $(SERVER_SRC:src/%.c=$(BUILD)/%.out)
WORKER_OBJ:= $(WORKER_SRC:src/%.c=$(BUILD)/%.out)
CLIENT_OBJ:= $(CLIENT_SRC:src/%.c=$(BUILD)/%.out)

# "all" must stay first so simple make will build all 3 programs
all: server worker client

server: $(SERVER_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

worker: $(WORKER_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

client: $(CLIENT_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# src/foo.c -> build/foo.o
$(BUILD)/%.out: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

check: all scheduler-check
	./tests/here-will-be-some-tests

scheduler-check: | $(BUILD)
	$(CC) -Wall -Wextra -Iinclude -o $(BUILD)/test_scheduler tests/test_scheduler.c src/scheduler.c
	./$(BUILD)/test_scheduler

# removes only things make built
clean:
	rm -rf server worker client $(BUILD)

# also wipe everything for fresh start
distclean: clean
#	rm -f jobs.log
	rm -rf out

-include $(SERVER_OBJ:.out=.d) $(WORKER_OBJ:.out=.d) $(CLIENT_OBJ:.out=.d)

.PHONY: all check scheduler-check clean distclean
