include("${CMAKE_CURRENT_LIST_DIR}/../box_apps.cmake")
set(main_requires
        bsp_extra
        espressif__esp_lvgl_adapter
        rtc_service
        Settings
        storage_service
        system_status
        ui_diagnostics
        usb_storage
        box_service
        box_config
        box_power
        VoiceApp
        UsageApp
        ServerApp
        MeetingApp
        HistoryApp
)
list(REMOVE_ITEM main_requires ${BOX_DISABLED_APPS})

idf_component_register(
    SRCS
        "main.cpp"
        "voice_commands.cpp"
        "touch_feed.c"
        "assets/img_boot_kiste.c"
    INCLUDE_DIRS "."
    REQUIRES ${main_requires}
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${BOX_APP_DEFINES})

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)

set(STORAGE_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../spiffs")
set(STORAGE_STAGING_DIR "${CMAKE_BINARY_DIR}/storage_spiffs")
set(STORAGE_STAGING_STAMP "${CMAKE_BINARY_DIR}/storage_spiffs.stamp")
set(STORAGE_SOURCE_MANIFEST "${CMAKE_BINARY_DIR}/storage_spiffs_sources.txt")

file(GLOB_RECURSE STORAGE_SOURCE_FILES CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${STORAGE_SOURCE_DIR}/*")
list(SORT STORAGE_SOURCE_FILES)

# A newly added asset can carry an old timestamp (for example when it is copied
# from a reference firmware), in which case a timestamp-only dependency check
# can incorrectly leave the existing SPIFFS image untouched.  Track the full
# resource list in a generated manifest so additions/removals always restage
# the directory even when the asset mtimes predate the staging stamp.
string(JOIN "\n" STORAGE_SOURCE_MANIFEST_CONTENT ${STORAGE_SOURCE_FILES})
file(GENERATE
    OUTPUT "${STORAGE_SOURCE_MANIFEST}"
    CONTENT "${STORAGE_SOURCE_MANIFEST_CONTENT}\n"
)

# The font for names of Wi-Fi networks, which can contain any letter (app_fonts). It is too large for the application image
idf_component_get_property(font_dir 78__xiaozhi-fonts COMPONENT_DIR)
set(NAMES_FONT "${font_dir}/cbin/font_puhui_common_20_4.bin")

add_custom_command(
    OUTPUT "${STORAGE_STAGING_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${STORAGE_SOURCE_DIR}" "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${STORAGE_STAGING_DIR}/fonts"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${NAMES_FONT}" "${STORAGE_STAGING_DIR}/fonts/font20.bin"
    COMMAND "${CMAKE_COMMAND}" -E touch "${STORAGE_STAGING_STAMP}"
    DEPENDS
        ${STORAGE_SOURCE_FILES}
        "${STORAGE_SOURCE_MANIFEST}"
        "${NAMES_FONT}"
    COMMENT "Staging Brookesia SPIFFS resources"
    VERBATIM
)
add_custom_target(storage_spiffs_stage DEPENDS "${STORAGE_STAGING_STAMP}")

spiffs_create_partition_image(
    storage "${STORAGE_STAGING_DIR}"
    FLASH_IN_PROJECT
    DEPENDS storage_spiffs_stage
)
