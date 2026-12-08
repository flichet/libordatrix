# SPDX-License-Identifier: Apache-2.0
if(NOT DEFINED MIN_LINE_COV)
    set(MIN_LINE_COV "98.0")
endif()
if(NOT DEFINED MIN_BRANCH_COV)
    set(MIN_BRANCH_COV "95.0")
endif()

function(odx_pct_to_bp pct_str out_var)
    string(STRIP "${pct_str}" _clean)
    string(REPLACE "%" "" _clean "${_clean}")
    if(NOT _clean MATCHES "^([0-9]+)(\\.([0-9]+))?$")
        message(FATAL_ERROR "Unable to parse coverage percentage: '${pct_str}'")
    endif()
    set(_whole "${CMAKE_MATCH_1}")
    set(_frac "${CMAKE_MATCH_3}")
    string(SUBSTRING "${_frac}00" 0 2 _frac2)
    string(REGEX REPLACE "^0+([0-9]+)$" "\\1" _whole_dec "${_whole}")
    string(REGEX REPLACE "^0+([0-9]+)$" "\\1" _frac_dec "${_frac2}")
    math(EXPR _bp "(${_whole_dec} * 100) + ${_frac_dec}")
    set(${out_var} "${_bp}" PARENT_SCOPE)
endfunction()

file(GLOB PROFRAWS "${COV_DIR}/*.profraw")
list(FILTER PROFRAWS EXCLUDE REGEX "test_crc32c_small_table|test_user_config_max_bounds|test_user_config_utf8")
if(NOT PROFRAWS)
    message(FATAL_ERROR "No .profraw files found in ${COV_DIR}")
endif()

list(SORT PROFRAWS)
set(PROFRAW_LIST "${COV_DIR}/profraw_list.txt")
string(JOIN "\n" _profraw_lines ${PROFRAWS})
file(WRITE "${PROFRAW_LIST}" "${_profraw_lines}\n")

set(PROFDATA "${COV_DIR}/ordatrix.profdata")
execute_process(
    COMMAND "${PROFDATA_EXE}" merge -sparse -f "${PROFRAW_LIST}" -o "${PROFDATA}"
    RESULT_VARIABLE merge_rc
)
if(NOT merge_rc EQUAL 0)
    message(FATAL_ERROR "llvm-profdata merge failed with exit code ${merge_rc}")
endif()

if(DEFINED BINARIES_FILE)
    file(STRINGS "${BINARIES_FILE}" BINARIES)
endif()
list(FILTER BINARIES EXCLUDE REGEX "test_crc32c_small_table|test_user_config_max_bounds|test_user_config_utf8")
list(LENGTH BINARIES bin_count)
if(bin_count EQUAL 0)
    message(FATAL_ERROR "No instrumented binaries specified")
endif()

list(GET BINARIES 0 primary_bin)
list(SUBLIST BINARIES 1 -1 extra_bins)

set(OBJ_RSP "${COV_DIR}/llvm_cov_objs.rsp")
set(_rsp_lines "")
foreach(b IN LISTS extra_bins)
    file(TO_CMAKE_PATH "${b}" _b_norm)
    string(APPEND _rsp_lines "\"-object=${_b_norm}\"\n")
endforeach()
file(WRITE "${OBJ_RSP}" "${_rsp_lines}")

set(_cov_paths "${SRC_DIR}/src" "${SRC_DIR}/include/ordatrix")
foreach(_mod IN ITEMS router arq rs485 scope persist ota)
    if(DEFINED ODX_BUILD_${_mod}_FLAG AND NOT ODX_BUILD_${_mod}_FLAG)
        continue()
    endif()
    if(EXISTS "${SRC_DIR}/adapters/${_mod}/src")
        list(APPEND _cov_paths "${SRC_DIR}/adapters/${_mod}/src")
    endif()
    if(EXISTS "${SRC_DIR}/adapters/${_mod}/include/ordatrix")
        list(APPEND _cov_paths "${SRC_DIR}/adapters/${_mod}/include/ordatrix")
    endif()
endforeach()

execute_process(
    COMMAND "${COV_EXE}" report
        "${primary_bin}"
        "@${OBJ_RSP}"
        "-instr-profile=${PROFDATA}"
        --show-branch-summary
        "-ignore-filename-regex=.*\\.hpp$"
        ${_cov_paths}
    OUTPUT_VARIABLE cov_out
    RESULT_VARIABLE cov_rc
)
message("${cov_out}")
if(NOT cov_rc EQUAL 0)
    message(FATAL_ERROR "llvm-cov report failed with exit code ${cov_rc}")
endif()

execute_process(
    COMMAND "${COV_EXE}" report
        "${primary_bin}"
        "@${OBJ_RSP}"
        "-instr-profile=${PROFDATA}"
        --show-branch-summary
        "-ignore-filename-regex=.*\\.(c|h)$"
        ${_cov_paths}
    OUTPUT_VARIABLE hpp_cov_out
    RESULT_VARIABLE hpp_cov_rc
)
set(_hpp_info "")
if(hpp_cov_rc EQUAL 0)
    string(REPLACE "\r\n" "\n" _hpp_norm "${hpp_cov_out}")
    string(REGEX MATCH "(^|\n)TOTAL[ \t]+[^\n]+" _hpp_total "${_hpp_norm}")
    if(_hpp_total)
        string(REGEX MATCHALL "[0-9]+\\.[0-9]+%" _hpp_pcts "${_hpp_total}")
        list(LENGTH _hpp_pcts _hpp_cnt)
        if(NOT _hpp_cnt LESS 4)
            list(GET _hpp_pcts 2 _hpp_line_pct)
            list(GET _hpp_pcts 3 _hpp_br_pct)
            set(_hpp_info ", cpp20_hpp_lines=${_hpp_line_pct}, cpp20_hpp_branches=${_hpp_br_pct} (info)")
        endif()
    endif()
endif()

execute_process(
    COMMAND "${COV_EXE}" show
        "${primary_bin}"
        "@${OBJ_RSP}"
        "-instr-profile=${PROFDATA}"
        --format=text
        --show-branches=count
        "${SRC_DIR}/src"
        "${SRC_DIR}/include/ordatrix"
        "${SRC_DIR}/adapters"
    OUTPUT_FILE "${COV_DIR}/llvm-cov-show.txt"
    RESULT_VARIABLE show_rc
)
if(NOT show_rc EQUAL 0)
    message(FATAL_ERROR "llvm-cov show failed with exit code ${show_rc}")
endif()

string(REPLACE "\r\n" "\n" cov_norm "${cov_out}")
string(REGEX MATCH "(^|\n)TOTAL[ \t]+[^\n]+" total_line "${cov_norm}")
if(NOT total_line)
    message(FATAL_ERROR "Could not locate TOTAL summary line in llvm-cov report")
endif()

string(REGEX MATCHALL "[0-9]+\\.[0-9]+%" pct_matches "${total_line}")
list(LENGTH pct_matches pct_count)
if(pct_count LESS 4)
    message(FATAL_ERROR "Expected 4 percentage columns in TOTAL line, got: '${total_line}'")
endif()

list(GET pct_matches 2 line_pct_str)
list(GET pct_matches 3 branch_pct_str)

odx_pct_to_bp("${line_pct_str}" line_bp)
odx_pct_to_bp("${branch_pct_str}" branch_bp)
odx_pct_to_bp("${MIN_LINE_COV}" min_line_bp)
odx_pct_to_bp("${MIN_BRANCH_COV}" min_branch_bp)

message(STATUS "Ordatrix core LLVM C11 coverage: lines=${line_pct_str} (min ${MIN_LINE_COV}%), branches=${branch_pct_str} (min ${MIN_BRANCH_COV}%)${_hpp_info}")
if(line_bp LESS min_line_bp)
    message(FATAL_ERROR "Core line coverage ${line_pct_str} is below required minimum ${MIN_LINE_COV}%")
endif()
if(branch_bp LESS min_branch_bp)
    message(FATAL_ERROR "Core branch coverage ${branch_pct_str} is below required minimum ${MIN_BRANCH_COV}%")
endif()
