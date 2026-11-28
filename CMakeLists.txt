cmake_minimum_required(VERSION 3.16)

project(EthSDK-Lab
    VERSION 0.1.0
    DESCRIPTION "EthSDK-Lab: a miniature Ethernet NIC SDK and FAE debugging playground"
    LANGUAGES C)

# ---------------------------------------------------------------------------
# Global language / warning policy.
# Everything is C11; C++ appears in exactly one optional demo target (Part 2).
# ---------------------------------------------------------------------------
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra -Werror)

option(ETHSDK_BUILD_TESTS "Build the Unity unit tests" ON)
option(ETHSDK_ENABLE_SANITIZERS "Build with ASan + UBSan" OFF)
option(ETHSDK_INJECT_BUGS "Compile the five deliberate customer bugs (Part 4)" OFF)

if(ETHSDK_ENABLE_SANITIZERS)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
    check_c_source_compiles("int main(void) { return 0; }"
                            ETHSDK_SANITIZERS_AVAILABLE)
    unset(CMAKE_REQUIRED_FLAGS)
    if(NOT ETHSDK_SANITIZERS_AVAILABLE)
        message(FATAL_ERROR
            "ASan/UBSan runtimes are unavailable in this toolchain. "
            "Use a Linux GCC/Clang toolchain (or the CI job) for sanitizer runs.")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

if(ETHSDK_INJECT_BUGS)
    add_compile_definitions(ETHSDK_INJECT_BUGS=1)
endif()

# ---------------------------------------------------------------------------
# Part 1: the simulated silicon. No Linux headers are used here, so the same
# source builds on Linux and under the local MinGW toolchain.
# ---------------------------------------------------------------------------
add_library(ethsim STATIC
    src/silicon/regs.c
    src/silicon/ring.c
    src/silicon/intr.c
    src/silicon/phy.c
    src/silicon/offload.c
    src/silicon/device.c)
target_include_directories(ethsim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# ---------------------------------------------------------------------------
# Tests: vendored Unity (MIT, see tests/unity/LICENSE), one binary per module.
# ---------------------------------------------------------------------------
if(ETHSDK_BUILD_TESTS)
    enable_testing()
    add_library(unity STATIC tests/unity/unity.c)
    target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity)

    set(ETHSDK_TESTS regs ring intr phy offload device)
    foreach(test_name IN LISTS ETHSDK_TESTS)
        add_executable(test_${test_name} tests/test_${test_name}.c)
        target_link_libraries(test_${test_name} PRIVATE ethsim unity)
        add_test(NAME ${test_name} COMMAND test_${test_name})
    endforeach()
endif()
