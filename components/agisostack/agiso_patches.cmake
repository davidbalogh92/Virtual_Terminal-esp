# Kis javítások az AgIsoStack++ forráson (a submodule érintetlen marad: a javított fájl a build
# könyvtárba kerül, és azt fordítjuk az eredeti helyett). Ha egy minta nem található (új
# AgIsoStack verzió), a fordítás hibával leáll, hogy a javítást felül kelljen vizsgálni.
#
#  1. VT szerver: mindenkinek szóló (broadcast) üzenetre nem küld NACK-ot egy még nem kapcsolódott
#     kliensnek. A joystick az AUX Maintenance üzenetet broadcast küldi már a kapcsolódás előtt;
#     a NACK-ra bontja a kapcsolatot és újrakezdi (végtelen újrakapcsolódás). ISO 11783-3: globális
#     üzenetre nem jár NACK.
#  2. Change Child Location: a relatív elmozdulás -127..+128 (nyers érték - 127). Az eredeti kód
#     int8-ra alakított, így a 255 (+128) -128 lett: a jobbra 128-cal tolt objektum balra ment
#     (Müller permetező: a jobb szélszóró a keret közepén maradt). int16 számolás, saját ciklus.

# Egy szövegrész cseréje; ha nincs meg, a fordítás leáll
macro(_agiso_replace OLD NEW)
  string(FIND "${_text}" "${OLD}" _position)
  if(_position EQUAL -1)
    message(FATAL_ERROR "AgIsoStack javítás: a minta nem található: ${OLD}")
  endif()
  string(REPLACE "${OLD}" "${NEW}" _text "${_text}")
endmacro()

function(agiso_apply_patches AGISO_ROOT OUT_DIR SOURCES_VAR)
  set(_sources ${${SOURCES_VAR}})
  set(_server ${AGISO_ROOT}/isobus/src/isobus_virtual_terminal_server.cpp)
  file(READ ${_server} _text)

  # 1.
  _agiso_replace("if (!isManaged && !responseSent)" "if (!isManaged && !responseSent && !message.is_broadcast())")

  # 2.
  _agiso_replace("auto xRelativeChange = static_cast<std::int8_t>(static_cast<std::int16_t>(data[5]) - 127);"
                 "auto xRelativeChange = static_cast<std::int16_t>(static_cast<std::int16_t>(data[5]) - 127);")
  _agiso_replace("auto yRelativeChange = static_cast<std::int8_t>(static_cast<std::int16_t>(data[6]) - 127);"
                 "auto yRelativeChange = static_cast<std::int16_t>(static_cast<std::int16_t>(data[6]) - 127);")
  _agiso_replace("bool anyObjectMatched = parentObject->offset_all_children_with_id(objectID, xRelativeChange, yRelativeChange);"
                 "bool anyObjectMatched = false;
						for (std::uint16_t childIndex = 0; childIndex < parentObject->get_number_children(); childIndex++)
						{
							if (objectID == parentObject->get_child_id(childIndex))
							{
								parentObject->set_child_x(childIndex, static_cast<std::int16_t>(parentObject->get_child_x(childIndex) + xRelativeChange));
								parentObject->set_child_y(childIndex, static_cast<std::int16_t>(parentObject->get_child_y(childIndex) + yRelativeChange));
								anyObjectMatched = true;
							}
						}")

  file(MAKE_DIRECTORY ${OUT_DIR})
  file(WRITE ${OUT_DIR}/isobus_virtual_terminal_server.cpp "${_text}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_server})
  list(REMOVE_ITEM _sources ${_server})
  list(APPEND _sources ${OUT_DIR}/isobus_virtual_terminal_server.cpp)
  set(${SOURCES_VAR} ${_sources} PARENT_SCOPE)
endfunction()
