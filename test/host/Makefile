# Host tests for the pure modules. No board, no network.
#
#     make                      needs cJSON: IDF_PATH set, or CJSON_DIR
#     make clean

CC ?= cc
MAIN := ../../main
CJSON_DIR ?= $(IDF_PATH)/components/json/cJSON

CFLAGS ?= -std=gnu11 -O1 -g
WARNINGS := -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Wmissing-prototypes
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer

SOURCES := tests.c $(MAIN)/policy.c $(MAIN)/manifest.c
BINARY := host-tests

.PHONY: all run clean
all: run

$(BINARY): $(SOURCES) $(MAIN)/policy.h $(MAIN)/manifest.h
	$(CC) $(CFLAGS) $(WARNINGS) $(SANITIZE) -I$(MAIN) -I$(CJSON_DIR) -o $@ $(SOURCES) $(CJSON_DIR)/cJSON.c -lm

run: $(BINARY)
	UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ./$(BINARY)

clean:
	rm -f $(BINARY)
