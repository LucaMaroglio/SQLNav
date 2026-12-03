add_executable(sqlnav main.cpp)

target_link_libraries(sqlnav PRIVATE
    sqlnav_ui
    KF6::CoreAddons
    KF6::I18n
)

install(TARGETS sqlnav ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
