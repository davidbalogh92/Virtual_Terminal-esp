# AgIsoStack++ ESP-IDF komponensként.
# A forrás git submodule-ként van rögzítve (AgIsoStack-plus-plus/), így a VT szerver
# API pontosan az a verzió, amire a kód íródott.
set(AGISO_ROOT ${CMAKE_CURRENT_LIST_DIR}/AgIsoStack-plus-plus)

if(NOT EXISTS ${AGISO_ROOT}/isobus/src)
  message(FATAL_ERROR "Hiányzik az AgIsoStack-plus-plus submodule. Futtasd: git submodule update --init --recursive")
endif()

file(GLOB AGISO_ISOBUS_SRCS ${AGISO_ROOT}/isobus/src/*.cpp)
file(GLOB AGISO_UTILITY_SRCS ${AGISO_ROOT}/utility/src/*.cpp)
include(${CMAKE_CURRENT_LIST_DIR}/agiso_patches.cmake)
agiso_apply_patches(${AGISO_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/agiso_patched AGISO_ISOBUS_SRCS)

set(AGISO_REQUIRES driver esp_timer pthread freertos log)

# ESP-IDF 5.5-ben a TWAI meghajtó külön komponensben van
idf_build_get_property(_build_components BUILD_COMPONENTS)
if("esp_driver_twai" IN_LIST _build_components)
  list(APPEND AGISO_REQUIRES esp_driver_twai)
endif()

idf_component_register(
  SRCS ${AGISO_ISOBUS_SRCS}
       ${AGISO_UTILITY_SRCS}
       ${AGISO_ROOT}/hardware_integration/src/can_hardware_interface.cpp
       ${AGISO_ROOT}/hardware_integration/src/twai_plugin.cpp
  INCLUDE_DIRS ${AGISO_ROOT}/isobus/include
               ${AGISO_ROOT}/utility/include
               ${AGISO_ROOT}/hardware_integration/include
  REQUIRES ${AGISO_REQUIRES})

target_compile_options(${COMPONENT_LIB} PRIVATE
  -Wno-error
  -Wno-missing-field-initializers
  -Wno-unused-parameter
  -Wno-deprecated-declarations)
