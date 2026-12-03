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
