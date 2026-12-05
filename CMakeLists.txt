cmake_minimum_required(VERSION 3.16)
project(neoblue VERSION 0.1 LANGUAGES CXX)

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/data)
foreach(book period-repertoire period-theory-repertoire period-gm-extended)
  configure_file(data/${book}.book ${CMAKE_BINARY_DIR}/data/${book}.book COPYONLY)
endforeach()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(neoblue_asic STATIC src/asic.cpp)
add_executable(neoblue src/main.cpp src/sp_sim.cpp)
add_executable(neoblue-asic src/asic_cli.cpp tests/asic_core.cpp)
target_include_directories(neoblue_asic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
foreach(target neoblue_asic neoblue neoblue-asic)
  if(MSVC)
    target_compile_options(${target} PRIVATE /O2 /W4)
  else()
    target_compile_options(${target} PRIVATE -O3 -Wall -Wextra -Wpedantic)
  endif()
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(neoblue PRIVATE neoblue_asic Threads::Threads)
target_link_libraries(neoblue-asic PRIVATE neoblue_asic)

enable_testing()
add_test(NAME sp_scheduler COMMAND neoblue --sp-suite)
add_test(NAME perft COMMAND neoblue --perft-suite)
add_test(NAME search COMMAND neoblue --search-suite)
add_test(NAME rook_files COMMAND neoblue --rook-file-suite)
add_test(NAME search_control COMMAND neoblue --search-control-suite)
add_test(NAME historical_host COMMAND neoblue --historical-host-suite)
add_test(NAME draw_endgame COMMAND neoblue --draw-endgame-suite)
add_test(NAME asic_core COMMAND neoblue-asic --self-test)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME asic_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/asic_protocol.py $<TARGET_FILE:neoblue-asic>)
  add_test(NAME chip_evaluation COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/chip_evaluation.py $<TARGET_FILE:neoblue>)
  add_test(NAME uci_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/uci_smoke.py $<TARGET_FILE:neoblue>)
  add_test(NAME deterministic COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/determinism.py $<TARGET_FILE:neoblue>)
  add_test(NAME sp_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/sp_benchmark.py $<TARGET_FILE:neoblue> --smoke)
  add_test(NAME opening_import COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/opening_import.py)
  add_test(NAME accuracy_benchmark COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy_benchmark.py $<TARGET_FILE:neoblue>
    --reference-games --stride 260 --depths 1 2 --score-depth 2 --rank-depth 1 --repeat
    --book-through 2 --nodes 15000 --trace-nodes 20000
    --ibm-telemetry ${CMAKE_CURRENT_SOURCE_DIR}/data/ibm-1997-history.json.gz
    --jobs 2 --require-behavior-checks)
  add_test(NAME historical_data COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/historical_data.py)
  set_tests_properties(opening_import accuracy_benchmark historical_data sp_protocol PROPERTIES SKIP_RETURN_CODE 77)
endif()
