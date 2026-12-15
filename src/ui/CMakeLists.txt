add_library(sqlnav_ui STATIC
    appearance.cpp
    appearance.h
    catalog/catalogui.cpp
    catalog/catalogui.h
    connection/connectiondialog.cpp
    connection/connectiondialog.h
    connection/connectionexportdialog.cpp
    connection/connectionexportdialog.h
    connection/connectionmanager.cpp
    connection/connectionmanager.h
    connection/connectionui.cpp
    connection/connectionui.h
    data/dataview.cpp
    data/dataview.h
    data/filterpanel.cpp
    data/filterpanel.h
    data/formview.cpp
    data/formview.h
    data/gridcopy.cpp
    data/gridcopy.h
    data/tabledatamodel.cpp
    data/tabledatamodel.h
    data/valueeditor.cpp
    data/valueeditor.h
    design/designlistmodel.cpp
    design/designlistmodel.h
    design/editortab.h
    design/objecteditor.cpp
    design/objecteditor.h
    design/tabledesigner.cpp
    design/structuresyncdialog.cpp
    design/tabledesigner.h
    highlight.cpp
    highlight.h
    icons.cpp
    icons.h
    localization.cpp
    localization.h
    navigator/navigator.cpp
    navigator/navigator.h
    objects/objectlist.cpp
    objects/erdiagramview.cpp
    query/queryview.cpp
    query/querybuilderdialog.cpp
    settings/settingsdialog.cpp
    transfer/dumpdialog.cpp
    transfer/tablecopydialog.cpp
    transfer/executesqlfiledialog.cpp
    transfer/transferwizard.cpp
    admin/databasedialog.cpp
    admin/databasedialog.h
    admin/servermonitorview.cpp
    admin/userlist.cpp
    admin/usereditor.cpp
    transfer/exportwizard.cpp
    transfer/importwizard.cpp
    settings/settingsdialog.h
    query/queryview.h
    query/querybuilderdialog.h
    query/sqlcompletionmodel.cpp
    query/sqlcompletionmodel.h
    objects/objectlist.h
    info/infopane.cpp
    info/infopane.h
    terminal/consolepanel.cpp
    terminal/consolepanel.h
    terminal/shellprocess.cpp
    terminal/shellprocess.h
    terminal/terminalwidget.cpp
    terminal/terminalwidget.h
    update/updatedialog.cpp
    update/updatedialog.h
    mainwindow/editmenu.cpp
    mainwindow/editmenu.h
    mainwindow/mainwindow.cpp
    mainwindow/mainwindow.h
    ../platform/uiplatform.h
    ../platform/${SQLNAV_PLATFORM}/uiplatform.cpp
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

# Icona e logo dell'applicazione: ":/sqlnav-app/icon.svg", ":/sqlnav-app/logo.png".
qt_add_resources(sqlnav_ui "sqlnav_app"
    PREFIX "/sqlnav-app"
    BASE "${CMAKE_SOURCE_DIR}/icons"
    FILES "${CMAKE_SOURCE_DIR}/icons/icon.svg" "${CMAKE_SOURCE_DIR}/icons/logo.png"
)

target_link_libraries(sqlnav_ui
    PUBLIC
        sqlnav_core
        sqlnav_vterm
        Qt6::Widgets
        KF6::XmlGui
    PRIVATE
        Qt6::Concurrent
        Qt6::Svg
        KF6::ColorScheme
        KF6::WidgetsAddons
        KF6::I18n
        KF6::ConfigCore
        KF6::CoreAddons
        KF6::IconThemes
        KF6::SyntaxHighlighting
        KF6::TextEditor
)

# Usato da initLocalization() per trovare i cataloghi .mo nella cartella di build.
set_source_files_properties(localization.cpp PROPERTIES COMPILE_DEFINITIONS SQLNAV_BUILD_DIR="${CMAKE_BINARY_DIR}")
if(APPLE)
    # Cataloghi di KDE Frameworks durante lo sviluppo (nel bundle: Resources/locale).
    find_path(SQLNAV_FRAMEWORK_LOCALE_DIR it/LC_MESSAGES/ktexteditor6.mo PATH_SUFFIXES share/locale)
    set_source_files_properties(../platform/mac/uiplatform.cpp PROPERTIES COMPILE_DEFINITIONS
        "SQLNAV_BUILD_DIR=\"${CMAKE_BINARY_DIR}\";SQLNAV_FRAMEWORK_LOCALE_DIR=\"${SQLNAV_FRAMEWORK_LOCALE_DIR}\"")
endif()
target_compile_definitions(sqlnav_ui PRIVATE TRANSLATION_DOMAIN="sqlnav")
