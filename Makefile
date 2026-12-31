CC      := clang
DSP_SRC := app/dsp/aether_drone.c app/dsp/aether_elements.c app/dsp/aether_clouds.c app/dsp/aether_engine.c
DSP_OBJ := $(patsubst app/dsp/%.c,build/%.o,$(DSP_SRC))

# Strict FM-1 single-precision C99 flags: zero double allowed in DSP!
DSP_CFLAGS  := -std=c99 -O2 -Wall -Wextra -Wdouble-promotion -Werror=double-promotion -Iapp/dsp
TEST_CFLAGS := -std=c99 -O2 -Wall -Wextra -Iapp/dsp

.PHONY: all test clean

all: build/test_dsp

build:
	mkdir -p build

build/%.o: app/dsp/%.c app/dsp/*.h | build
	$(CC) $(DSP_CFLAGS) -c $< -o $@

build/test_dsp: $(DSP_OBJ) tests/test_dsp.c | build
	$(CC) $(TEST_CFLAGS) $(DSP_OBJ) tests/test_dsp.c -o $@ -lm

test: build/test_dsp
	./build/test_dsp

clean:
	rm -rf build
