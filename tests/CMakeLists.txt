ecm_add_tests(
    core/buildinfotest.cpp
    core/catalogtest.cpp
    core/connectionprofiletest.cpp
    core/drivertest.cpp
    core/sshtunneltest.cpp
    LINK_LIBRARIES sqlnav_core Qt6::Test
)

# I test che usano i DB di prova leggono i file generati in dev/data/.
foreach(t catalogtest connectionprofiletest drivertest sshtunneltest)
    target_compile_definitions(${t} PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/core)
endforeach()
set_tests_properties(catalogtest drivertest sshtunneltest PROPERTIES TIMEOUT 120)

# Test dell'interfaccia (piattaforma offscreen, nessun DB di prova richiesto).
ecm_add_tests(
    ui/connectionmanagertest.cpp
    LINK_LIBRARIES sqlnav_ui Qt6::Test
)
set_tests_properties(connectionmanagertest PROPERTIES TIMEOUT 60)
