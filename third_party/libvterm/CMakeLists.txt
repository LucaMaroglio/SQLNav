add_library(sqlnav_vterm STATIC
    src/encoding.c
    src/keyboard.c
    src/mouse.c
    src/parser.c
    src/pen.c
    src/screen.c
    src/state.c
    src/unicode.c
    src/vterm.c
)
target_include_directories(sqlnav_vterm SYSTEM PUBLIC include)
set_target_properties(sqlnav_vterm PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
# Codice di terzi: gli avvisi del compilatore non riguardano SQLNav.
target_compile_options(sqlnav_vterm PRIVATE -w)
# La licenza MIT va distribuita con il programma (macOS: scripts/macos-package.sh).
if(NOT APPLE)
    install(FILES LICENSE DESTINATION ${KDE_INSTALL_DATADIR}/licenses/sqlnav RENAME libvterm.txt)
endif()
