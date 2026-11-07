# PC-s unit tesztek a platformfüggetlen részekhez (szöveg/szám formázás, pool tároló)
#   cmake -B build && cmake --build build && ./build/vt_tests
cmake_minimum_required(VERSION 3.16)
project(vt_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(MAIN_DIR ${CMAKE_CURRENT_LIST_DIR}/../main)
add_executable(vt_tests test_main.cpp ${MAIN_DIR}/vt_text.cpp ${MAIN_DIR}/vt_storage.cpp ${MAIN_DIR}/vt_aux.cpp)
target_include_directories(vt_tests PRIVATE ${MAIN_DIR})
target_compile_options(vt_tests PRIVATE -Wall -Wextra)
