cmake_minimum_required(VERSION 3.25)
project(BlueSentinelOwnedFuzz LANGUAGES C CXX)
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "This local harness requires the verified Windows x64 MSVC libFuzzer/ASan toolchain.")
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
foreach(language C CXX)
  string(REPLACE "/O2" "/O1" CMAKE_${language}_FLAGS_RELEASE "${CMAKE_${language}_FLAGS_RELEASE}")
endforeach()
get_filename_component(BS_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_library(rf_fuzz_legacy STATIC "${BS_SOURCE_ROOT}/src/legacy/defense_core.c")
target_include_directories(rf_fuzz_legacy PRIVATE "${BS_SOURCE_ROOT}/include")
# Keep preserved C code at its existing warning policy. New C++ harnesses and
# current policies remain /W4 /WX; both targets still carry coverage and ASan.
target_compile_options(rf_fuzz_legacy PRIVATE /W3 /utf-8 /Zi /fsanitize=fuzzer /fsanitize=address)
add_executable(rf_policy_fuzzer
  "${BS_SOURCE_ROOT}/tests/fuzz/policy_fuzzer.cpp"
  "${BS_SOURCE_ROOT}/tests/message_contract_baseline.cpp"
  "${BS_SOURCE_ROOT}/tests/message_contract_npc_baseline.cpp"
  "${BS_SOURCE_ROOT}/src/defense_kernel.cpp"
  "${BS_SOURCE_ROOT}/src/message_contracts.cpp"
  "${BS_SOURCE_ROOT}/src/npc_batch_parser.cpp"
  "${BS_SOURCE_ROOT}/src/contract_journal.cpp"
  "${BS_SOURCE_ROOT}/src/cheat_reasons.cpp")
target_link_libraries(rf_policy_fuzzer PRIVATE rf_fuzz_legacy)
add_executable(rf_replay_fuzzer
  "${BS_SOURCE_ROOT}/tests/fuzz/replay_fuzzer.cpp"
  "${BS_SOURCE_ROOT}/src/contract_replay.cpp"
  "${BS_SOURCE_ROOT}/src/stream_replay.cpp")
foreach(target rf_policy_fuzzer rf_replay_fuzzer)
  target_include_directories(${target} PRIVATE "${BS_SOURCE_ROOT}/include" "${BS_SOURCE_ROOT}/src")
  target_compile_options(${target} PRIVATE /utf-8 /Zi /fsanitize=fuzzer /fsanitize=address /W4 /WX /EHsc)
  target_link_options(${target} PRIVATE /INCREMENTAL:NO /DEBUG)
  get_filename_component(BS_FUZZ_COMPILER_DIRECTORY "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(BS_FUZZ_ASAN_RUNTIME "${BS_FUZZ_COMPILER_DIRECTORY}/clang_rt.asan_dynamic-x86_64.dll")
  if(EXISTS "${BS_FUZZ_ASAN_RUNTIME}")
    add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${BS_FUZZ_ASAN_RUNTIME}" "$<TARGET_FILE_DIR:${target}>" VERBATIM)
  endif()
endforeach()
