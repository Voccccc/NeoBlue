cmake_minimum_required(VERSION 3.16)
project(neoblue VERSION 2.2.0 LANGUAGES CXX)
option(NEOBLUE_PIN_TRIAL "Test defended pins and net pressure in the chip evaluator" OFF)

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/data)
foreach(book period-repertoire period-theory-repertoire period-gm-extended period-reviewed-repertoire)
  configure_file(data/${book}.book ${CMAKE_BINARY_DIR}/data/${book}.book COPYONLY)
endforeach()
configure_file(data/period-endgames.nbe ${CMAKE_BINARY_DIR}/data/period-endgames.nbe COPYONLY)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(neoblue_asic STATIC src/asic.cpp)
add_executable(neoblue src/main.cpp src/sp_sim.cpp)
target_compile_definitions(neoblue PRIVATE NEOBLUE_VERSION="${PROJECT_VERSION}")
add_executable(neoblue-asic src/asic_cli.cpp tests/asic_core.cpp)
target_include_directories(neoblue_asic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(NEOBLUE_PIN_TRIAL)
  target_compile_definitions(neoblue_asic PUBLIC NEOBLUE_PIN_TRIAL)
endif()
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

install(TARGETS neoblue neoblue-asic RUNTIME DESTINATION .)
if(WIN32 AND MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
  if(EXISTS "${compiler_bin}/libc++.dll" AND EXISTS "${compiler_bin}/libunwind.dll")
    install(FILES "${compiler_bin}/libc++.dll" "${compiler_bin}/libunwind.dll" DESTINATION .)
    install(FILES "${compiler_bin}/../LICENSE.TXT" DESTINATION . RENAME LICENSE-LLVM.txt OPTIONAL)
  endif()
endif()
install(FILES README.md LICENSE RELEASE.md RESEARCH.md ROADMAP.md FIDELITY.md BENCHMARKS.md
              AGREEMENT.md BOUNDARY.md FORCED.md SEARCH-STARTS.md MEMORY.md
              MILESTONE-1.md MILESTONE-2.md MILESTONE-3.md MILESTONE-4.md
              MILESTONE-5.md MILESTONE-6.md MILESTONE-7.md MILESTONE-8.md DESTINATION .)
install(DIRECTORY docs/ DESTINATION docs)
install(FILES data/release-211.json.gz data/release-220.json.gz
              data/agreement-control.json.gz data/agreement-followup.json.gz data/agreement-recheck.json.gz
              data/boundary-study.json.gz data/boundary-seven.json.gz data/boundary-checks-off.json.gz
              data/boundary-pin.json.gz data/pin-replay.json.gz data/pin-pairs.json.gz data/ponder-pairs.json.gz
              data/search-starts.json.gz data/memory-study.json.gz data/memory-pairs.json.gz
              data/forced-study.json.gz data/quiet-replay.json.gz data/quiet-timing.json.gz
              data/period-repertoire.book data/period-theory-repertoire.book
              data/period-gm-extended.book data/period-reviewed-repertoire.book data/neoblue-2.0-profiles.json
              data/milestone-8-calibration.json.gz data/period-endgames.nbe
              data/period-endgames.json data/endgame-opening-validation.json.gz
              data/chip-extension-comparison.json.gz DESTINATION data)
install(FILES tests/agreement_report.py tests/ponder_pairs.py tests/release_report.py tests/release_replay.py tests/book_forecast.py tests/search_memory.py tests/memory_study.py
              tests/memory_pairs.py tests/forced_study.py tests/boundary_study.py tests/agreement_study.py
              tools/research.py tests/accuracy_benchmark.py tests/evaluation_benchmark.py
              tests/deep_blue_traces.py tests/match_controller_replay.py tests/sp_benchmark.py
              tools/build_endgame_pack.py tools/prepare_opening.py DESTINATION research)
install(FILES data/ibm-1997-history.json.gz data/ibm-junior-depths.json data/ibm-1997-archive.json
              data/ibm-book-decisions.json data/ibm-match-log-excerpts.json
              data/kasparov-deep-blue-1997.pgn data/kasparov-deep-blue-1996.pgn
              data/deep-blue-jr-1997.pgn data/deep-blue-prototype-1995.pgn DESTINATION data)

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
  add_test(NAME book_forecast COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/book_forecast.py $<TARGET_FILE:neoblue>)
  set_tests_properties(book_forecast PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
  add_test(NAME search_memory COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/search_memory.py $<TARGET_FILE:neoblue>)
  set_tests_properties(search_memory PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
  add_test(NAME forced_replies COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/forced_replies.py $<TARGET_FILE:neoblue>)
  set_tests_properties(forced_replies PROPERTIES TIMEOUT 90)
  if(NEOBLUE_PIN_TRIAL)
    add_test(NAME pin_trial COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/pin_trial.py $<TARGET_FILE:neoblue>)
  endif()
  add_test(NAME asic_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/asic_protocol.py $<TARGET_FILE:neoblue-asic>)
  add_test(NAME endgame_knowledge COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/endgame_knowledge.py
    $<TARGET_FILE:neoblue> $<TARGET_FILE:neoblue-asic> ${CMAKE_CURRENT_SOURCE_DIR}/data/period-endgames.nbe)
  set_tests_properties(endgame_knowledge PROPERTIES TIMEOUT 30)
  add_test(NAME chip_evaluation COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/chip_evaluation.py $<TARGET_FILE:neoblue>)
  add_test(NAME uci_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/uci_smoke.py $<TARGET_FILE:neoblue>)
  add_test(NAME uci_gui_clock_game COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/uci_gui_clock_game.py $<TARGET_FILE:neoblue>)
  set_tests_properties(uci_gui_clock_game PROPERTIES TIMEOUT 120)
  add_test(NAME deterministic COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/determinism.py $<TARGET_FILE:neoblue>)
  add_test(NAME match_controller_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/match_controller_protocol.py $<TARGET_FILE:neoblue>)
  add_test(NAME sp_protocol COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/sp_benchmark.py $<TARGET_FILE:neoblue> --smoke)
  add_test(NAME opening_import COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/opening_import.py)
  add_test(NAME opening_preparation COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/opening_preparation.py $<TARGET_FILE:neoblue>)
  set_tests_properties(opening_preparation PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 100)
  add_test(NAME accuracy_benchmark COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy_benchmark.py $<TARGET_FILE:neoblue>
    --reference-games --stride 260 --depths 1 2 --score-depth 2 --rank-depth 1 --repeat
    --book-through 2 --nodes 15000 --trace-nodes 20000
    --ibm-telemetry ${CMAKE_CURRENT_SOURCE_DIR}/data/ibm-1997-history.json.gz
    --jobs 2 --require-behavior-checks)
  add_test(NAME historical_data COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/historical_data.py)
  set_tests_properties(opening_import accuracy_benchmark historical_data sp_protocol match_controller_protocol PROPERTIES SKIP_RETURN_CODE 77)
endif()
