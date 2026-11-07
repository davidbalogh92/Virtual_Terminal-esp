# Kis javítások az AgIsoStack++ forráson (a submodule érintetlen marad: a javított fájl a build
# könyvtárba kerül, és azt fordítjuk az eredeti helyett). Ha egy minta nem található (új
# AgIsoStack verzió), a fordítás hibával leáll, hogy a javítást felül kelljen vizsgálni.
#
#  1. VT szerver: mindenkinek szóló (broadcast) üzenetre nem küld NACK-ot egy még nem kapcsolódott
#     kliensnek. A joystick az AUX Maintenance üzenetet broadcast küldi már a kapcsolódás előtt;
#     a NACK-ra bontja a kapcsolatot és újrakezdi (végtelen újrakapcsolódás). ISO 11783-3: globális
#     üzenetre nem jár NACK.
function(agiso_apply_patches AGISO_ROOT OUT_DIR SOURCES_VAR)
  set(_sources ${${SOURCES_VAR}})
  set(_server ${AGISO_ROOT}/isobus/src/isobus_virtual_terminal_server.cpp)
  file(READ ${_server} _text)
  set(_old "if (!isManaged && !responseSent)")
  set(_new "if (!isManaged && !responseSent && !message.is_broadcast())")
  string(FIND "${_text}" "${_old}" _position)
  if(_position EQUAL -1)
    message(FATAL_ERROR "AgIsoStack javítás: a minta nem található: ${_old}")
  endif()
  string(REPLACE "${_old}" "${_new}" _text "${_text}")
  file(MAKE_DIRECTORY ${OUT_DIR})
  file(WRITE ${OUT_DIR}/isobus_virtual_terminal_server.cpp "${_text}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_server})
  list(REMOVE_ITEM _sources ${_server})
  list(APPEND _sources ${OUT_DIR}/isobus_virtual_terminal_server.cpp)
  set(${SOURCES_VAR} ${_sources} PARENT_SCOPE)
endfunction()
