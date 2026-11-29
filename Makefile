# Thin wrapper around CMake: one entry point for local development and CI.
# Usage: make test / make san / make valgrind / make clean

ifeq ($(OS),Windows_NT)
  GENERATOR ?= MinGW Makefiles
  MAKE_BIN  ?= mingw32-make
else
  GENERATOR ?= Unix Makefiles
  MAKE_BIN  ?= make
endif

BUILD      ?= build
SAN_BUILD  ?= build-san
BUG_BUILD  ?= build-buggy

.PHONY: all configure test san bugs valgrind clean help

help:
	@echo "Targets: all configure test san bugs valgrind clean"
	@echo "  test     - normal build + ctest"
	@echo "  san      - separate ASan/UBSan build + ctest"
	@echo "  bugs     - build with the injected customer bugs (Part 4)"
	@echo "  valgrind - normal build + ctest under valgrind (Linux only)"

all: configure
	$(MAKE_BIN) -C $(BUILD)

configure:
	cmake -S . -B $(BUILD) -G "$(GENERATOR)" -DETHSDK_BUILD_TESTS=ON

test: configure
	$(MAKE_BIN) -C $(BUILD)
	ctest --test-dir $(BUILD) --output-on-failure

san:
	cmake -S . -B $(SAN_BUILD) -G "$(GENERATOR)" \
		-DETHSDK_BUILD_TESTS=ON -DETHSDK_ENABLE_SANITIZERS=ON
	$(MAKE_BIN) -C $(SAN_BUILD)
	ctest --test-dir $(SAN_BUILD) --output-on-failure

bugs:
	cmake -S . -B $(BUG_BUILD) -G "$(GENERATOR)" \
		-DETHSDK_BUILD_TESTS=ON -DETHSDK_INJECT_BUGS=ON
	$(MAKE_BIN) -C $(BUG_BUILD)
	ctest --test-dir $(BUG_BUILD) --output-on-failure || cmake -E true

valgrind: configure
	$(MAKE_BIN) -C $(BUILD)
	ctest --test-dir $(BUILD) --output-on-failure \
		-T memcheck --test-command "valgrind --error-exitcode=42 --leak-check=full -q"

clean:
	cmake -E remove_directory $(BUILD)
	cmake -E remove_directory $(SAN_BUILD)
	cmake -E remove_directory $(BUG_BUILD)
