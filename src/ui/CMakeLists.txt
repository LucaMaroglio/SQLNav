add_library(sqlnav_ui STATIC
    connection/connectiondialog.cpp
    connection/connectiondialog.h
    connection/connectionmanager.cpp
    connection/connectionmanager.h
    connection/connectionui.cpp
    connection/connectionui.h
    icons.cpp
    icons.h
    navigator/navigator.cpp
    navigator/navigator.h
    mainwindow/mainwindow.cpp
    mainwindow/mainwindow.h
)

# Il file .rc di KXmlGui è incorporato come risorsa Qt: KXmlGui lo cerca in
# ":/kxmlgui5/<componente>/", così l'app funziona anche senza installazione.
qt_add_resources(sqlnav_ui "sqlnav_kxmlgui"
    PREFIX "/kxmlgui5/sqlnav"
    BASE "${CMAKE_SOURCE_DIR}/data"
    FILES "${CMAKE_SOURCE_DIR}/data/sqlnavui.rc"
)

# Icone proprie (temporanee): ":/sqlnav-icons/<nome>.svg".
file(GLOB SQLNAV_ICON_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/icons/sqlnav/*.svg")
qt_add_resources(sqlnav_ui "sqlnav_icons"
    PREFIX "/sqlnav-icons"
    BASE "${CMAKE_SOURCE_DIR}/icons/sqlnav"
    FILES ${SQLNAV_ICON_FILES}
)

target_link_libraries(sqlnav_ui
    PUBLIC
        sqlnav_core
        Qt6::Widgets
        KF6::XmlGui
    PRIVATE
        Qt6::Concurrent
        KF6::WidgetsAddons
        KF6::I18n
        KF6::ConfigCore
        KF6::CoreAddons
        KF6::IconThemes
)
