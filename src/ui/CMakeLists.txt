add_library(sqlnav_ui STATIC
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

target_link_libraries(sqlnav_ui
    PUBLIC
        sqlnav_core
        Qt6::Widgets
        KF6::XmlGui
    PRIVATE
        KF6::I18n
        KF6::ConfigCore
        KF6::CoreAddons
        KF6::IconThemes
)
