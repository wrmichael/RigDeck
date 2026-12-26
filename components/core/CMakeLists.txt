# New source files are picked up without a manual reconfigure (CONFIGURE_DEPENDS); ESP-IDF also reads this file in
# CMake script mode to collect requirements, where that option is not allowed.
if(CMAKE_SCRIPT_MODE_FILE)
    file(GLOB CORE_SRCS "*.cpp")
else()
    file(GLOB CORE_SRCS CONFIGURE_DEPENDS "*.cpp")
endif()
idf_component_register(SRCS ${CORE_SRCS} INCLUDE_DIRS "." REQUIRES ft8_lib cwdec PRIV_REQUIRES lwip)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-format)
# Not time-critical, compiled for size: the factory partition (3 MB, written by USB / the web flasher) is nearly full.
# Compiled for size (the 7B image must fit the 3 MB factory partition). Not the per-sample signal processing
# (aprs.cpp demodulator, ftx, psk31, cwx, dsp) nor mapdata (the map drawing): those stay at the speed setting.
set_source_files_properties(dxhours.cpp bbs.cpp cat.cpp settings.cpp adif.cpp app.cpp ax25.cpp worked.cpp qso.cpp
    peers.cpp civ.cpp nmea.cpp netlog.cpp repeater.cpp parks.cpp PROPERTIES COMPILE_OPTIONS "-Os")
