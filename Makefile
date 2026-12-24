ifneq ($(wildcard /opt/homebrew/opt/llvm@21/bin/clang),)
export BLOOD_CC ?= /opt/homebrew/opt/llvm@21/bin/clang
endif

.PHONY: all build release check test smoke bench clean
all: build

build:
	mkdir -p bin
	blood build -o bin/btop

release:
	mkdir -p bin
	blood build --release -o bin/btop-release

check:
	blood check

test:
	blood test

smoke: build
	python3 tests/smoke.py bin/btop

UPSTREAM ?= $(shell command -v btop)
bench: release
	python3 bench/compare.py --port bin/btop-release --upstream "$(UPSTREAM)" $(BENCH_ARGS)

clean:
	rm -f bin/btop bin/btop-release
