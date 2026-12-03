# Strumenti di sviluppo (non installati).
add_executable(sqlnav-icongallery icongallery.cpp)
target_link_libraries(sqlnav-icongallery PRIVATE sqlnav_ui)

add_executable(sqlnav-snapshots snapshots.cpp)
target_link_libraries(sqlnav-snapshots PRIVATE sqlnav_ui KF6::CoreAddons KF6::I18n KF6::TextEditor)
target_compile_definitions(sqlnav-snapshots PRIVATE SQLNAV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
