# EthSDK-Lab design notes

This document is filled in milestone by milestone; each section explains why a
choice was made so every file can be defended in an interview.

## Global choices (M0)

- **C11 with `-Wall -Wextra -Werror`**: forces explicit, portable code. C++ is
  restricted to one RAII demo binding in Part 2.
- **CMake + Makefile wrapper**: CMake owns targets and sanitizer options; the
  Makefile gives a stable, memorable developer interface (`make test`, `make san`).
- **Vendored Unity**: a single-file MIT-licensed C test framework, so tests need
  no system package and behave identically in CI and locally.
- **Separate build trees** (`build`, `build-san`, `build-buggy`): sanitizer and
  bug-injection builds never contaminate the normal build.
