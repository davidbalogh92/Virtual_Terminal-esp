# PC-s előnézet: egy mentett .iop object poolt ugyanazzal a megjelenítő kóddal rajzol ki,
# mint a kijelző, és BMP képet ment. Így a poolokat traktor és flashelés nélkül lehet ellenőrizni.
#
#   git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git ../lvgl
#   cmake -B build -DLVGL_DIR=../lvgl && cmake --build build -j
#   ./build/vt_preview pool.iop kep.bmp [maszk_id]
#   (10,1" Guition elrendezés: cmake -B build_jc8012 -DLVGL_DIR=../lvgl -DVT_PREVIEW_JC8012=ON)
cmake_minimum_required(VERSION 3.16)
project(vt_preview CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LVGL_DIR "${CMAKE_CURRENT_LIST_DIR}/../lvgl" CACHE PATH "LVGL v9.5.0 forrás")
set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
set(AGISO_ROOT "${REPO_ROOT}/components/agisostack/AgIsoStack-plus-plus")
set(MAIN_DIR "${REPO_ROOT}/main")

# ---- LVGL ----
set(LV_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE STRING "" FORCE)
set(LV_CONF_INCLUDE_SIMPLE OFF)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
add_subdirectory(${LVGL_DIR} lvgl EXCLUDE_FROM_ALL)
target_compile_definitions(lvgl PUBLIC LV_CONF_PATH="${CMAKE_CURRENT_LIST_DIR}/lv_conf.h")

# ---- AgIsoStack++ (CAN meghajtó nélkül) ----
file(GLOB AGISO_SRCS ${AGISO_ROOT}/isobus/src/*.cpp ${AGISO_ROOT}/utility/src/*.cpp)
include(${CMAKE_CURRENT_LIST_DIR}/../../components/agisostack/agiso_patches.cmake)
agiso_apply_patches(${AGISO_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/agiso_patched AGISO_SRCS)
add_library(agiso STATIC ${AGISO_SRCS} ${AGISO_ROOT}/hardware_integration/src/can_hardware_interface.cpp)
target_include_directories(agiso PUBLIC ${AGISO_ROOT}/isobus/include ${AGISO_ROOT}/utility/include ${AGISO_ROOT}/hardware_integration/include)
find_package(Threads REQUIRED)
target_link_libraries(agiso PUBLIC Threads::Threads)

# ---- Előnézet: a kijelző valódi forrásai + PC-s helyettesítők ----
add_executable(vt_preview
  preview_main.cpp
  board_host.cpp
  font_data_host.cpp
  host_stubs.cpp
  ${MAIN_DIR}/ui_shell.cpp
  ${MAIN_DIR}/ui_input.cpp
  ${MAIN_DIR}/ui_aux.cpp
  ${MAIN_DIR}/vt_text.cpp
  ${MAIN_DIR}/vt_fonts.cpp
  ${MAIN_DIR}/vt_storage.cpp
  ${MAIN_DIR}/vt_server.cpp
  ${MAIN_DIR}/vt_server_aux.cpp
  ${MAIN_DIR}/vt_aux.cpp
  ${MAIN_DIR}/vt_renderer.cpp)
target_include_directories(vt_preview PRIVATE ${MAIN_DIR})
target_compile_definitions(vt_preview PRIVATE FONT_DIR="${MAIN_DIR}/fonts")
# A Guition JC8012 (10,1", 1280x800) elrendezés előnézete: cmake -DVT_PREVIEW_JC8012=ON
option(VT_PREVIEW_JC8012 "Előnézet a Guition JC8012 lap elrendezésével (1280x800)" OFF)
if(VT_PREVIEW_JC8012)
  target_compile_definitions(vt_preview PRIVATE VT_BOARD_JC8012=1)
endif()
target_compile_options(vt_preview PRIVATE -Wall -Wextra)
target_link_libraries(vt_preview PRIVATE agiso lvgl m)

# ---- AUX-N szimuláció virtuális CAN buszon (VT szerver + gép + joystick egy folyamatban) ----
add_executable(aux_sim
  aux_sim.cpp
  board_host.cpp
  host_stubs.cpp
  ${MAIN_DIR}/vt_text.cpp
  ${MAIN_DIR}/vt_storage.cpp
  ${MAIN_DIR}/vt_server.cpp
  ${MAIN_DIR}/vt_server_aux.cpp
  ${MAIN_DIR}/vt_aux.cpp
  ${AGISO_ROOT}/hardware_integration/src/virtual_can_plugin.cpp)
target_include_directories(aux_sim PRIVATE ${MAIN_DIR})
target_link_libraries(aux_sim PRIVATE agiso lvgl m)

add_executable(upload_sim
  upload_sim.cpp
  board_host.cpp
  host_stubs.cpp
  ${MAIN_DIR}/vt_text.cpp
  ${MAIN_DIR}/vt_storage.cpp
  ${MAIN_DIR}/vt_server.cpp
  ${MAIN_DIR}/vt_server_aux.cpp
  ${MAIN_DIR}/vt_aux.cpp
  ${AGISO_ROOT}/hardware_integration/src/virtual_can_plugin.cpp)
target_include_directories(upload_sim PRIVATE ${MAIN_DIR})
target_link_libraries(upload_sim PRIVATE agiso lvgl m)
