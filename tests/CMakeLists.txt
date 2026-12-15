ecm_add_tests(
    core/buildinfotest.cpp
    core/catalogtest.cpp
    core/connectionfiletest.cpp
    core/connectionprofiletest.cpp
    core/drivertest.cpp
    core/sqlscripttest.cpp
    core/querybuildertest.cpp
    core/sqldumptest.cpp
    core/sshtunneltest.cpp
    core/tabledatatest.cpp
    core/tabledesigntest.cpp
    core/tablecopytest.cpp
    core/datatransfertest.cpp
    core/servermonitortest.cpp
    core/useradmintest.cpp
    core/databaseadmintest.cpp
    core/structuresynctest.cpp
    core/erdiagramtest.cpp
    LINK_LIBRARIES sqlnav_core Qt6::Test
)

# Aggiornamenti, con un server HTTP locale al posto di GitHub.
ecm_add_tests(
    core/updatertest.cpp
    LINK_LIBRARIES sqlnav_core Qt6::Test Qt6::Network
)
ecm_add_tests(
    ui/updatedialogtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test Qt6::Network
)
target_include_directories(updatedialogtest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/core)
set_tests_properties(updatertest updatedialogtest PROPERTIES TIMEOUT 60)

# I test che usano i DB di prova leggono i file generati in dev/data/.
foreach(t databaseadmintest catalogtest connectionprofiletest drivertest sqldumptest sshtunneltest tabledatatest tabledesigntest tablecopytest datatransfertest servermonitortest useradmintest structuresynctest erdiagramtest)
    target_compile_definitions(${t} PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/core)
endforeach()
target_link_libraries(datatransfertest KF6::Archive)
set_tests_properties(databaseadmintest catalogtest drivertest sqldumptest sshtunneltest tabledatatest tabledesigntest tablecopytest datatransfertest servermonitortest useradmintest structuresynctest erdiagramtest PROPERTIES TIMEOUT 300)
# La copia fra motori (5 server) dura ~150 s da sola, di più con ctest -j.
set_tests_properties(tablecopytest PROPERTIES TIMEOUT 600)

# Test dell'interfaccia (piattaforma offscreen, nessun DB di prova richiesto).
ecm_add_tests(
    ui/connectionmanagertest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test
)
set_tests_properties(connectionmanagertest PROPERTIES TIMEOUT 60)

# Importazione ed esportazione delle connessioni dal menu File.
ecm_add_tests(
    ui/connectiontransfertest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::XmlGui
)
set_tests_properties(connectiontransfertest PROPERTIES TIMEOUT 60)

# Griglia dati su un file SQLite temporaneo.
ecm_add_tests(
    ui/datagridtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::ConfigCore KF6::WidgetsAddons
)
set_tests_properties(datagridtest PROPERTIES TIMEOUT 60)

# Scheda Query (editor SQL) su un file SQLite temporaneo.
ecm_add_tests(
    ui/queryviewtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::ConfigCore KF6::I18n KF6::TextEditor KF6::XmlGui
)
set_tests_properties(queryviewtest PROPERTIES TIMEOUT 120)

# Modalità chiara/scura, icone e logo.
ecm_add_tests(
    ui/appearancetest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test
)
set_tests_properties(appearancetest PROPERTIES TIMEOUT 60)

# Finestre di dump ed esecuzione di file SQL, su file SQLite temporanei.
ecm_add_tests(
    ui/transferdialogtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n
)
target_compile_definitions(transferdialogtest PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_tests_properties(transferdialogtest PROPERTIES TIMEOUT 120)

# Chiusura della finestra principale con un messaggio di errore aperto.
ecm_add_tests(
    ui/mainwindowclosetest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::XmlGui
)
set_tests_properties(mainwindowclosetest PROPERTIES TIMEOUT 60)

# Menu Modifica: comandi inoltrati al controllo con il fuoco.
ecm_add_tests(
    ui/editmenutest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::XmlGui KF6::TextEditor
)
set_tests_properties(editmenutest PROPERTIES TIMEOUT 60)

# Procedure di export e import dei dati su file SQLite temporanei.
ecm_add_tests(
    ui/datawizardtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n
)
target_compile_definitions(datawizardtest PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_tests_properties(datawizardtest PROPERTIES TIMEOUT 120)

# Designer di tabelle su un file SQLite temporaneo.
ecm_add_tests(
    ui/tabledesignertest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::WidgetsAddons KF6::TextEditor
)
set_tests_properties(tabledesignertest PROPERTIES TIMEOUT 60)

# Monitor del server sui DB di prova (salta senza SQLNAV_TEST_DB=1).
ecm_add_tests(
    ui/servermonitorviewtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n KF6::ConfigCore
)
target_compile_definitions(servermonitorviewtest PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_tests_properties(servermonitorviewtest PROPERTIES TIMEOUT 120)

# Elenco ed editor degli utenti sui DB di prova (salta senza SQLNAV_TEST_DB=1).
ecm_add_tests(
    ui/usereditortest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n
)
target_compile_definitions(usereditortest PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_tests_properties(usereditortest PROPERTIES TIMEOUT 120)

# Menu e finestra dei database; creazione ed eliminazione sui DB di prova
# (salta senza SQLNAV_TEST_DB=1).
ecm_add_tests(
    ui/databasedialogtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n KF6::XmlGui KF6::TextEditor
)
target_compile_definitions(databasedialogtest PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_tests_properties(databasedialogtest PROPERTIES TIMEOUT 120)

# Sincronizzazione della struttura fra due file SQLite.
ecm_add_tests(
    ui/structuresyncdialogtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n
)
set_tests_properties(structuresyncdialogtest PROPERTIES TIMEOUT 120)

# Vista ER della scheda Oggetti su un file SQLite.
ecm_add_tests(
    ui/erdiagramviewtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n
)
set_tests_properties(erdiagramviewtest PROPERTIES TIMEOUT 120)

# Query builder su un file SQLite.
ecm_add_tests(
    ui/querybuilderdialogtest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::I18n KF6::TextEditor
)
set_tests_properties(querybuilderdialogtest PROPERTIES TIMEOUT 120)

# Pannello Console: terminale con una shell vera (/bin/sh).
ecm_add_tests(
    ui/consoletest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test KF6::XmlGui KF6::WidgetsAddons KF6::TextEditor
)
set_tests_properties(consoletest PROPERTIES TIMEOUT 60)

# Filtro di LeakSanitizer per le perdite delle librerie esterne (vedi il file).
# Su macOS LeakSanitizer non è supportato.
if(NOT APPLE)
    get_property(sqlnav_tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${sqlnav_tests} PROPERTIES ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp:print_suppressions=0")
endif()
