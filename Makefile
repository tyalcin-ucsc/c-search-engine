CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
LDLIBS  = -lm -pthread

SRC     = src/util.c src/hashmap.c src/tokenize.c src/index.c src/store.c src/query.c src/json.c src/server.c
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

# Browser demo: the engine compiled to WebAssembly (needs Emscripten's emcc).
WASM_SRC = src/util.c src/hashmap.c src/tokenize.c src/index.c src/store.c src/query.c src/json.c src/wasm.c
wasm:
	emcc -O3 -std=c11 $(WASM_SRC) -o web/cse.js \
	  -sMODULARIZE=1 -sEXPORT_NAME=createCse -sENVIRONMENT=web \
	  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sFORCE_FILESYSTEM=1 \
	  -sEXPORTED_FUNCTIONS=_cse_load,_cse_terms,_cse_search,_cse_free \
	  -sEXPORTED_RUNTIME_METHODS=ccall,FS,UTF8ToString

.PHONY: wasm
