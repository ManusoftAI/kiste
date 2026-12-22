cmake_minimum_required(VERSION 3.16)

# Use the same Brookesia runtime as the standalone launcher example.
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../vendor/waveshare/examples/esp-idf/03_esp-brookesia/components/brookesia_core"
)

include("${CMAKE_CURRENT_LIST_DIR}/box_apps.cmake")

# The version is in version.txt (written by build.sh); configure again when it changes
set(VERSION_FILE "${CMAKE_CURRENT_LIST_DIR}/version.txt")
if(EXISTS "${VERSION_FILE}")
    file(STRINGS "${VERSION_FILE}" PROJECT_VER LIMIT_COUNT 1)
else()
    set(PROJECT_VER "dev")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VERSION_FILE}")
set(EXCLUDE_COMPONENTS ${BOX_DISABLED_APPS})

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kiste)

# IDF already remaps __FILE__ in the project directory. Brookesia lives
# outside that directory, so give its log messages a stable relative path.
idf_component_get_property(core_dir brookesia_core COMPONENT_DIR)
idf_component_get_property(core_target brookesia_core COMPONENT_LIB)
target_compile_options(${core_target} PRIVATE "-fmacro-prefix-map=${core_dir}=brookesia_core")

# Kiste: otherwise WireGuard allows only ONE address range per peer; that is automatically its own
# tunnel address /32, so the home network did not fit in and all data was dropped.
idf_component_get_property(wg_target esphome__wireguard COMPONENT_LIB)
target_compile_definitions(${wg_target} PRIVATE CONFIG_WIREGUARD_MAX_SRC_IPS=4)

# esp-boost 0.3.x Proto sources require C++23 on the IDF 6.1 compiler.
if(TARGET __idf_espressif__esp-boost)
    target_compile_options(__idf_espressif__esp-boost PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:-std=gnu++23>")
endif()

