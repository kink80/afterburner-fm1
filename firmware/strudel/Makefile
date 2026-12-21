CC      ?= cc
LIBSRC  := src/rat.c src/pool.c src/pattern.c src/signal.c src/structure.c src/tonal.c src/mini.c src/parse.c src/funcs.c src/sp.c
LIBOBJ  := $(LIBSRC:src/%.c=build/%.o)
WARN    := -std=c11 -Wall -Wextra -Werror -Iinclude
LIBFLAGS := $(WARN) -O2 -ffreestanding -fno-builtin -mgeneral-regs-only -fno-stack-protector
# Mach-O symbols carry a leading underscore
UNDERSCORE := $(if $(filter Darwin,$(shell uname -s)),_,)

.PHONY: test golden clean check-freestanding check32 measure stack
test: build/unit build/run check-freestanding check32
	build/unit
	build/run

# tests are built normally, with sanitizers
# the library objects use the shipped LIBFLAGS, plus sanitizers
SAN := -fsanitize=address,undefined -fno-sanitize-recover=all
build/unit: tests/unit.c $(LIBSRC:src/%.c=build/san_%.o)
	$(CC) $(WARN) -g $(SAN) tests/unit.c $(LIBSRC:src/%.c=build/san_%.o) -lm -o $@

build/run: tests/run.c $(LIBSRC:src/%.c=build/san_%.o)
	$(CC) $(WARN) -g $(SAN) tests/run.c $(LIBSRC:src/%.c=build/san_%.o) -o $@

# make measure: every case's memory use with pools big enough for all of them (so a case
# that outgrows the 16 KB pools shows what it would need); prints the same mem lines as make test
BIG := -DSP_TREE_BYTES=65528 -DSP_SCRATCH_BYTES=1048576
measure: build/run_big
	build/run_big -m
build/run_big: tests/run.c $(LIBSRC:src/%.c=build/big_%.o)
	$(CC) $(WARN) $(BIG) -g tests/run.c $(LIBSRC:src/%.c=build/big_%.o) -o $@
build/big_%.o: src/%.c $(wildcard src/*.h include/*.h)
	@mkdir -p build
	$(CC) $(LIBFLAGS) $(BIG) -c $< -o $@

# make stack: the library's stack frames in bytes (-fstack-usage, shipped flags), largest first,
# then the bytes per nesting level of each recursion and the totals at sp.h's limits (README.md, Stack)
stack: $(LIBSRC:src/%.c=build/su/%.o)
	@cat build/su/*.su | sort -t'	' -k2 -nr | head -30
	@echo
	@sh tools/stack_levels.sh build/su $$($(CC) -Iinclude -dM -E -x c include/sp.h | \
		awk '$$2 == "SP_MAX_NEST" {n = $$3} $$2 == "SP_MAX_PARSE_DEPTH" {p = $$3} $$2 == "SP_MAX_MINI_DEPTH" {m = $$3} \
		END {print n, p, m}')
build/su/%.o: src/%.c $(wildcard src/*.h include/*.h)
	@mkdir -p build/su
	$(CC) $(LIBFLAGS) -fstack-usage -c $< -o $@

build/san_%.o: src/%.c $(wildcard src/*.h include/*.h)
	@mkdir -p build
	$(CC) $(LIBFLAGS) -g $(SAN) -c $< -o $@

build/%.o: src/%.c $(wildcard src/*.h include/*.h)
	@mkdir -p build
	$(CC) $(LIBFLAGS) -c $< -o $@

build/libsp.o: $(LIBOBJ)
	ld -r $(LIBOBJ) -o $@

# the library may need nothing from libc but memcpy and memset
check-freestanding: build/libsp.o
	@bad=$$(nm -u build/libsp.o | awk '{print $$NF}' | grep -v -x -e '$(UNDERSCORE)memcpy' -e '$(UNDERSCORE)memset'); \
	if [ -n "$$bad" ]; then echo "freestanding check failed, undefined symbols:"; echo "$$bad"; exit 1; fi; \
	echo "freestanding check: ok"

# the same for 32-bit targets, with the cross targets Apple's clang has (tools/check32.sh)
CLANG ?= clang
check32:
	@sh tools/check32.sh $(CLANG) build/32 $(LIBSRC)

# the golden files come from real Strudel; make test never needs Node
STRUDEL_DIR ?= $(HOME)/work2/strudel
golden:
	STRUDEL_DIR=$(STRUDEL_DIR) node tests/oracle.mjs

clean:
	rm -rf build
