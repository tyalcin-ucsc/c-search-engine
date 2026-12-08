CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
LDLIBS  = -lm

SRC     = src/util.c src/hashmap.c src/tokenize.c src/index.c src/store.c src/query.c
OBJ     = $(SRC:src/%.c=build/%.o)

all: build/cse

build/%.o: src/%.c src/*.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/cse: $(OBJ) build/main.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

build/test: $(OBJ) tests/test.c
	$(CC) $(CFLAGS) -Isrc tests/test.c $(OBJ) -o $@ $(LDLIBS)

build:
	mkdir -p build

test: build/test
	./build/test

# Tests and the CLI built with AddressSanitizer and UndefinedBehaviorSanitizer.
sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer" test build/cse

data:
	./scripts/get_data.sh

clean:
	rm -rf build

.PHONY: all test sanitize data clean
