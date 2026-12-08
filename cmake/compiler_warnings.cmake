# SPDX-License-Identifier: Apache-2.0
include(CheckCCompilerFlag)
include(CheckCXXCompilerFlag)
include(CMakePushCheckState)

function(odx_apply_c_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(ODX_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
            -Wshadow
            -fno-common
        )
        if(ODX_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

function(odx_apply_core_stack_guard target)
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND NOT ODX_ENABLE_SANITIZERS AND NOT ODX_ENABLE_TSAN AND NOT ODX_ENABLE_FUZZER)
        target_compile_options(${target} PRIVATE -Wstack-usage=384)
    endif()
endfunction()

function(odx_apply_cxx_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(ODX_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
            -Wshadow
            $<$<COMPILE_LANGUAGE:CXX>:-Wold-style-cast>
        )
        if(ODX_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

function(odx_detect_sanitizers)
    if(DEFINED ODX_RESOLVED_SAN_FLAGS)
        return()
    endif()

    set(_resolved "")
    set(_is_msvc OFF)
    cmake_push_check_state(RESET)

    if(MSVC)
        set(CMAKE_REQUIRED_FLAGS "/fsanitize=address")
        check_c_compiler_flag("/fsanitize=address" ODX_HAS_MSVC_ASAN_C)
        check_cxx_compiler_flag("/fsanitize=address" ODX_HAS_MSVC_ASAN_CXX)
        if(ODX_HAS_MSVC_ASAN_C AND ODX_HAS_MSVC_ASAN_CXX)
            set(_resolved "/fsanitize=address")
            set(_is_msvc ON)
        else()
            message(WARNING "Ordatrix: requested ODX_ENABLE_SANITIZERS=ON, but MSVC /fsanitize=address is unavailable; continuing without sanitizers.")
        endif()
    else()
        set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined -fno-sanitize-recover=all")
        set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
        check_c_compiler_flag("-fsanitize=address,undefined -fno-sanitize-recover=all" ODX_HAS_ASAN_UBSAN_C)
        check_cxx_compiler_flag("-fsanitize=address,undefined -fno-sanitize-recover=all" ODX_HAS_ASAN_UBSAN_CXX)

        if(ODX_HAS_ASAN_UBSAN_C AND ODX_HAS_ASAN_UBSAN_CXX)
            set(_resolved "-fsanitize=address,undefined;-fno-sanitize-recover=all")
        else()
            set(CMAKE_REQUIRED_FLAGS "-fsanitize=undefined -fsanitize-trap=all")
            set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=undefined")
            check_c_compiler_flag("-fsanitize=undefined -fsanitize-trap=all" ODX_HAS_UBSAN_TRAP_C)
            check_cxx_compiler_flag("-fsanitize=undefined -fsanitize-trap=all" ODX_HAS_UBSAN_TRAP_CXX)

            if(ODX_HAS_UBSAN_TRAP_C AND ODX_HAS_UBSAN_TRAP_CXX)
                set(_resolved "-fsanitize=undefined;-fsanitize-trap=all")
            else()
                set(CMAKE_REQUIRED_FLAGS "-fsanitize=undefined -fsanitize-undefined-trap-on-error")
                set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=undefined")
                check_c_compiler_flag("-fsanitize=undefined -fsanitize-undefined-trap-on-error" ODX_HAS_GCC_UBSAN_TRAP_C)
                check_cxx_compiler_flag("-fsanitize=undefined -fsanitize-undefined-trap-on-error" ODX_HAS_GCC_UBSAN_TRAP_CXX)

                if(ODX_HAS_GCC_UBSAN_TRAP_C AND ODX_HAS_GCC_UBSAN_TRAP_CXX)
                    set(_resolved "-fsanitize=undefined;-fsanitize-undefined-trap-on-error")
                else()
                    message(WARNING "Ordatrix: requested ODX_ENABLE_SANITIZERS=ON, but no linkable sanitizer runtime was found for this toolchain; continuing without sanitizers.")
                endif()
            endif()
        endif()
    endif()

    cmake_pop_check_state()
    set(ODX_RESOLVED_SAN_FLAGS "${_resolved}" CACHE INTERNAL "Resolved sanitizer flags")
    set(ODX_RESOLVED_SAN_MSVC "${_is_msvc}" CACHE INTERNAL "Whether resolved sanitizer is MSVC ASan")
endfunction()

function(odx_enable_sanitizers target)
    if(NOT ODX_ENABLE_SANITIZERS)
        return()
    endif()

    odx_detect_sanitizers()
    if(ODX_RESOLVED_SAN_FLAGS)
        if(ODX_RESOLVED_SAN_MSVC)
            target_compile_options(${target} PRIVATE ${ODX_RESOLVED_SAN_FLAGS})
            target_link_options(${target} PUBLIC /INCREMENTAL:NO)
        else()
            target_compile_options(${target} PRIVATE ${ODX_RESOLVED_SAN_FLAGS} -fno-omit-frame-pointer)
            target_link_options(${target} PUBLIC ${ODX_RESOLVED_SAN_FLAGS})
        endif()
    endif()
endfunction()

function(odx_detect_tsan)
    if(DEFINED ODX_RESOLVED_TSAN_FLAGS)
        return()
    endif()

    set(_resolved "")
    if(MSVC)
        message(WARNING "Ordatrix: ODX_ENABLE_TSAN=ON is not supported with MSVC; continuing without TSan.")
    else()
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_FLAGS "-fsanitize=thread")
        set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=thread")
        check_c_compiler_flag("-fsanitize=thread" ODX_HAS_TSAN_C)
        check_cxx_compiler_flag("-fsanitize=thread" ODX_HAS_TSAN_CXX)
        cmake_pop_check_state()
        if(ODX_HAS_TSAN_C AND ODX_HAS_TSAN_CXX)
            set(_resolved "-fsanitize=thread")
        else()
            message(WARNING "Ordatrix: requested ODX_ENABLE_TSAN=ON, but linkable -fsanitize=thread runtime was not found; continuing without TSan.")
        endif()
    endif()

    set(ODX_RESOLVED_TSAN_FLAGS "${_resolved}" CACHE INTERNAL "Resolved TSan flags")
endfunction()

function(odx_enable_tsan target)
    if(NOT ODX_ENABLE_TSAN)
        return()
    endif()

    odx_detect_tsan()
    if(ODX_RESOLVED_TSAN_FLAGS)
        target_compile_options(${target} PRIVATE ${ODX_RESOLVED_TSAN_FLAGS} -fno-omit-frame-pointer)
        target_link_options(${target} PUBLIC ${ODX_RESOLVED_TSAN_FLAGS})
    endif()
endfunction()

function(odx_enable_coverage target)
    if(NOT ODX_ENABLE_COVERAGE)
        return()
    endif()

    if(CMAKE_C_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(${target} PRIVATE -fprofile-instr-generate -fcoverage-mapping -O0 -g)
        target_link_options(${target} PUBLIC -fprofile-instr-generate -fcoverage-mapping)
    elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${target} PRIVATE --coverage -O0 -g)
        target_link_options(${target} PUBLIC --coverage)
    else()
        message(WARNING "Ordatrix: ODX_ENABLE_COVERAGE=ON is only supported for GCC and Clang toolchains.")
    endif()
endfunction()

function(odx_resolve_fuzzer_arch out_var)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _proc)
    if(_proc MATCHES "^(amd64|x86_64|x64)$")
        set(_arch "x86_64")
    elseif(_proc MATCHES "^(arm64|aarch64)$")
        set(_arch "aarch64")
    elseif(_proc MATCHES "^(i386|i686|x86)$")
        set(_arch "i386")
    else()
        set(_arch "${_proc}")
    endif()
    set(${out_var} "${_arch}" PARENT_SCOPE)
endfunction()

function(odx_detect_fuzzer)
    if(DEFINED ODX_FUZZER_MODE)
        return()
    endif()

    set(_mode "NONE")
    set(_lib "")
    if(NOT MSVC)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all")
        set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer,address,undefined")
        check_c_compiler_flag("-fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all" ODX_HAS_FUZZER_ASAN_UBSAN)
        cmake_pop_check_state()

        if(ODX_HAS_FUZZER_ASAN_UBSAN)
            set(_mode "NATIVE_SAN")
        else()
            cmake_push_check_state(RESET)
            set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
            set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer")
            check_c_compiler_flag("-fsanitize=fuzzer" ODX_HAS_NATIVE_LIBFUZZER)
            cmake_pop_check_state()

            if(ODX_HAS_NATIVE_LIBFUZZER)
                set(_mode "NATIVE")
            elseif(CMAKE_C_COMPILER_ID MATCHES "Clang")
                execute_process(
                    COMMAND "${CMAKE_C_COMPILER}" -print-resource-dir
                    OUTPUT_VARIABLE _res_dir
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET
                )
                odx_resolve_fuzzer_arch(_fuz_arch)
                find_library(_fuz_rt
                    NAMES
                        "clang_rt.fuzzer-${_fuz_arch}"
                        "libclang_rt.fuzzer-${_fuz_arch}.a"
                        clang_rt.fuzzer
                        libclang_rt.fuzzer.a
                    PATHS
                        "${_res_dir}/lib/windows"
                        "${_res_dir}/lib/linux"
                        "${_res_dir}/lib/darwin"
                    NO_DEFAULT_PATH
                )
                if(_fuz_rt)
                    set(_mode "MINGW_RT")
                    set(_lib "${_fuz_rt}")
                endif()
            endif()
        endif()
    endif()

    set(ODX_FUZZER_MODE "${_mode}" CACHE INTERNAL "Detected libFuzzer integration mode")
    set(ODX_FUZZER_RT_LIB "${_lib}" CACHE INTERNAL "Detected libFuzzer static runtime")
endfunction()

function(odx_enable_fuzzer_instrumentation target)
    if(NOT ODX_ENABLE_FUZZER)
        return()
    endif()
    odx_detect_fuzzer()
    if(ODX_FUZZER_MODE STREQUAL "NATIVE_SAN")
        target_compile_options(${target} PRIVATE
            -fsanitize=fuzzer-no-link,address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
        if(NOT ODX_ENABLE_SANITIZERS)
            target_link_options(${target} PUBLIC -fsanitize=address,undefined)
        endif()
    elseif(ODX_FUZZER_MODE STREQUAL "NATIVE")
        target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link -fno-omit-frame-pointer)
        target_link_options(${target} PUBLIC -fsanitize=fuzzer-no-link)
    elseif(ODX_FUZZER_MODE STREQUAL "MINGW_RT")
        target_compile_options(${target} PRIVATE
            -fsanitize-coverage=inline-8bit-counters,pc-table,indirect-calls,trace-cmp
            -fno-omit-frame-pointer
        )
    endif()
endfunction()

function(odx_enable_fuzzer target)
    odx_detect_fuzzer()
    if(ODX_FUZZER_MODE STREQUAL "NATIVE_SAN")
        target_compile_options(${target} PRIVATE
            -fsanitize=fuzzer,address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
        target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
    elseif(ODX_FUZZER_MODE STREQUAL "NATIVE")
        target_compile_options(${target} PRIVATE -fsanitize=fuzzer -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=fuzzer)
    elseif(ODX_FUZZER_MODE STREQUAL "MINGW_RT")
        set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)
        target_compile_options(${target} PRIVATE
            -fsanitize-coverage=inline-8bit-counters,pc-table,indirect-calls,trace-cmp
            -fno-omit-frame-pointer
        )
        target_link_libraries(${target} PRIVATE "${ODX_FUZZER_RT_LIB}")
        if(WIN32)
            target_link_libraries(${target} PRIVATE ws2_32 psapi dbghelp)
        endif()
    else()
        message(FATAL_ERROR "ODX_ENABLE_FUZZER=ON requested, but libFuzzer runtime was not found for this toolchain.")
    endif()
endfunction()
