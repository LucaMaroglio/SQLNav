add_executable(sqlnav main.cpp)

target_link_libraries(sqlnav PRIVATE
    sqlnav_ui
    KF6::CoreAddons
    KF6::I18n
    KF6::WidgetsAddons
)
target_compile_definitions(sqlnav PRIVATE SQLNAV_UPDATE_URL="${SQLNAV_UPDATE_URL}")

if(APPLE)
    # Le cartelle .lproj dichiarano le lingue: senza, macOS lascia in inglese
    # le sue voci di menu e le sue finestre.
    foreach(language en it)
        set(strings "${CMAKE_SOURCE_DIR}/packaging/macos/${language}.lproj/InfoPlist.strings")
        target_sources(sqlnav PRIVATE "${strings}")
        set_source_files_properties("${strings}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${language}.lproj")
    endforeach()
    set_target_properties(sqlnav PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in"
    )
    file(GLOB_RECURSE icon_files CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/icons/macos/SQLNav.icon/*")
    set_target_properties(sqlnav PROPERTIES LINK_DEPENDS
        "${icon_files};${CMAKE_SOURCE_DIR}/packaging/macos/build-icon.sh")
    add_custom_command(TARGET sqlnav POST_BUILD
        COMMAND "${CMAKE_SOURCE_DIR}/packaging/macos/build-icon.sh"
            "$<TARGET_BUNDLE_CONTENT_DIR:sqlnav>/Resources" "${CMAKE_OSX_DEPLOYMENT_TARGET}"
        COMMENT "Icona dell'app"
        VERBATIM)
endif()

install(TARGETS sqlnav ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
