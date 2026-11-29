cmake_minimum_required(VERSION 3.16)

project(EthSDK-Lab
    VERSION 0.6.0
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
option(ETHSDK_BUILD_CPP_DEMO "Build the single C++ RAII demo" ON)
option(ETHSDK_ENABLE_SANITIZERS "Build with ASan + UBSan" OFF)
option(ETHSDK_INJECT_BUGS "Compile the five deliberate customer bugs (Part 4)" OFF)

# Generate the standard CTest/Dart configuration. The valgrind job invokes
# valgrind directly instead of `ctest -T memcheck`, which depends on a resolved
# MemoryCheckCommand path that is not portable across CI runners.
include(CTest)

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
# Part 4: FAE logging and dump helpers. dbglog is deliberately tiny and PIC so
# it can be linked into both the static tools and the shared SDK library.
# ---------------------------------------------------------------------------
add_library(dbglog STATIC src/common/debug_log.c)
target_include_directories(dbglog PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(dbglog PROPERTIES POSITION_INDEPENDENT_CODE ON)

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
target_link_libraries(ethsim PUBLIC dbglog)
# ethsim is also linked into the shared SDK library: it must be PIC.
set_target_properties(ethsim PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(ethdump STATIC src/debug/dump.c)
target_link_libraries(ethdump PUBLIC ethsim dbglog)
target_include_directories(ethdump PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# ---------------------------------------------------------------------------
# Part 2: the customer SDK. Static for apps/tests, shared for ctypes.
# ---------------------------------------------------------------------------
add_library(ethsdk STATIC src/sdk/sdk.c)
target_link_libraries(ethsdk PUBLIC ethsim)
set_target_properties(ethsdk PROPERTIES OUTPUT_NAME ethsdk_static)

add_library(ethsdk_shared SHARED src/sdk/sdk.c)
target_link_libraries(ethsdk_shared PRIVATE ethsim)
target_compile_definitions(ethsdk_shared PRIVATE ETHSDK_BUILD_SHARED=1)
set_target_properties(ethsdk_shared PROPERTIES OUTPUT_NAME ethsdk)

# ---------------------------------------------------------------------------
# Part 3: the pcap/live analyzer. It reuses ethsim's checksum helpers rather
# than duplicating them, so parser and NIC offloads cannot drift apart.
# Linux-only AF_PACKET code is guarded inside live_linux.c.
# ---------------------------------------------------------------------------
add_library(ethanalyzer STATIC
    src/analyzer/parser.c
    src/analyzer/pcap.c
    src/analyzer/flow.c
    src/analyzer/live_linux.c)
target_link_libraries(ethanalyzer PUBLIC ethsim)
target_include_directories(ethanalyzer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(ethanalyzer PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_executable(pcap_analyzer tools/pcap_analyzer.c)
target_link_libraries(pcap_analyzer PRIVATE ethanalyzer)

add_executable(fae_debug tools/fae_debug.c)
target_link_libraries(fae_debug PRIVATE ethdump ethsdk ethsim dbglog)

# ---------------------------------------------------------------------------
# Part 5: benchmark support (nearest-rank percentiles + monotonic clock) and
# the C measurement backend used by the Python/Bash harness.
# ---------------------------------------------------------------------------
add_library(perfsupport STATIC src/perf/stats.c src/perf/timer.c)
target_include_directories(perfsupport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(perf_bench tools/perf_bench.c)
target_link_libraries(perf_bench PRIVATE ethsdk perfsupport)

# ---------------------------------------------------------------------------
# Sample applications: both are deterministic so CTest can smoke-test them.
# ---------------------------------------------------------------------------
add_executable(eth_l2_echo apps/l2_echo_poll.c)
target_link_libraries(eth_l2_echo PRIVATE ethsdk)

add_executable(eth_irq_counter apps/irq_counter.c)
target_link_libraries(eth_irq_counter PRIVATE ethsdk)

# ---------------------------------------------------------------------------
# Tests: vendored Unity (MIT, see tests/unity/LICENSE), one binary per module.
# ---------------------------------------------------------------------------
if(ETHSDK_BUILD_TESTS)
    enable_testing()
    add_library(unity STATIC tests/unity/unity.c)
    target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity)

    set(ETHSDK_TESTS regs ring intr phy offload device sdk
                     parser pcap flow live debug dump cases perf)
    foreach(test_name IN LISTS ETHSDK_TESTS)
        add_executable(test_${test_name} tests/test_${test_name}.c)
        target_link_libraries(test_${test_name} PRIVATE ethanalyzer ethsim
                              ethsdk ethdump dbglog perfsupport unity)
        add_test(NAME ${test_name} COMMAND test_${test_name})
    endforeach()

    add_test(NAME app_l2_echo COMMAND eth_l2_echo --frames 3 --size 64)
    add_test(NAME app_irq_counter COMMAND eth_irq_counter --frames 6
             --coalesce-pkts 2 --coalesce-us 1000)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME py_ctypes COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/bindings/python/ethsdk_ctypes.py)
        set_tests_properties(py_ctypes PROPERTIES
            ENVIRONMENT "ETHSDK_LIB=$<TARGET_FILE:ethsdk_shared>")

        if(ETHSDK_ENABLE_SANITIZERS)
            # Python itself is not instrumented, so loading the ASan-instrumented
            # shared library fails with "ASan runtime does not come first" unless
            # the runtime is preloaded. Leak checks are disabled for this one
            # test because CPython's interpreter teardown is outside this SDK.
            execute_process(
                COMMAND ${CMAKE_C_COMPILER} -print-file-name=libasan.so
                OUTPUT_VARIABLE _ethsdk_asan_hint
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
            # GCC reports a linker script named libasan.so; LD_PRELOAD needs the
            # versioned ELF object next to it (libasan.so.N).
            get_filename_component(_ethsdk_asan_dir "${_ethsdk_asan_hint}" DIRECTORY)
            if(_ethsdk_asan_dir)
                file(GLOB _ethsdk_asan_candidates "${_ethsdk_asan_dir}/libasan.so.*")
            endif()
            if(_ethsdk_asan_candidates)
                list(GET _ethsdk_asan_candidates 0 ETHSDK_ASAN_RUNTIME)
            elseif(EXISTS "${_ethsdk_asan_hint}")
                set(ETHSDK_ASAN_RUNTIME "${_ethsdk_asan_hint}")
            else()
                execute_process(
                    COMMAND ${CMAKE_C_COMPILER} -print-file-name=libclang_rt.asan-x86_64.so
                    OUTPUT_VARIABLE ETHSDK_ASAN_RUNTIME
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
            endif()
            if(EXISTS "${ETHSDK_ASAN_RUNTIME}")
                set_tests_properties(py_ctypes PROPERTIES ENVIRONMENT
                    "ETHSDK_LIB=$<TARGET_FILE:ethsdk_shared>;LD_PRELOAD=${ETHSDK_ASAN_RUNTIME};ASAN_OPTIONS=detect_leaks=0:halt_on_error=1")
            else()
                message(WARNING
                    "ASan runtime not found; py_ctypes cannot run in this sanitizer build")
                set_tests_properties(py_ctypes PROPERTIES DISABLED TRUE)
            endif()
        endif()

        add_test(NAME sample_pcap COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_sample_pcap.py
                 --check $<TARGET_FILE:pcap_analyzer>
                 ${CMAKE_CURRENT_BINARY_DIR}/sample.pcap)
    endif()

    add_test(NAME analyzer_help COMMAND pcap_analyzer --help)
    add_test(NAME fae_debug_help COMMAND fae_debug --help)
    add_test(NAME fae_debug_smoke COMMAND fae_debug --frames 2 --state)
    add_test(NAME perf_bench_smoke COMMAND perf_bench --frames 8 --batch 4
             --mode poll --json)
    add_test(NAME perf_bench_irq COMMAND perf_bench --frames 16 --batch 4
             --mode irq --coalesce-pkts 4 --coalesce-us 100 --json)
endif()

# ---------------------------------------------------------------------------
# The one C++ file: RAII demo. Skipped cleanly if no C++ compiler is present.
# ---------------------------------------------------------------------------
if(ETHSDK_BUILD_CPP_DEMO)
    include(CheckLanguage)
    check_language(CXX)
    if(CMAKE_CXX_COMPILER)
        enable_language(CXX)
        set(CMAKE_CXX_STANDARD 11)
        set(CMAKE_CXX_STANDARD_REQUIRED ON)
        add_executable(cpp_raii_demo bindings/cpp/raii_demo.cpp)
        target_link_libraries(cpp_raii_demo PRIVATE ethsdk)
        if(ETHSDK_BUILD_TESTS)
            add_test(NAME cpp_raii COMMAND cpp_raii_demo)
        endif()
    else()
        message(STATUS "No C++ compiler found; skipping RAII demo")
    endif()
endif()
