# ui_menu: a document and its stylesheet drawn by the UI module, moved through by the arrow keys and the mouse, for the
# desktop and for the web platform (main.cpp says more). Built from BRITE's own tree with the other examples.
add_executable(ui_menu main.cpp)
target_link_libraries(ui_menu PRIVATE BRITE::Raylib BRITE::UI)

# Its files: the document and stylesheet here, and raylib's own example face (Anonymous Pro, SIL Open Font License,
# carried in the file's name table). Read through PhysicsFS from where they are on the desktop; packed into the page's
# file system on the web, at the same two mount points.
set(UI_MENU_FONT_DIR "${raylib_SOURCE_DIR}/examples/text/resources")
if(EMSCRIPTEN)
    set_target_properties(ui_menu PROPERTIES SUFFIX ".html")
    target_compile_definitions(ui_menu PRIVATE UI_MENU_DOCUMENTS="/menu" UI_MENU_FONTS="/fonts")
    target_link_options(ui_menu PRIVATE -sALLOW_MEMORY_GROWTH=1
        "SHELL:--preload-file \"${CMAKE_CURRENT_SOURCE_DIR}/ui@/menu\""
        "SHELL:--preload-file \"${UI_MENU_FONT_DIR}/anonymous_pro_bold.ttf@/fonts/anonymous_pro_bold.ttf\"")
    set_property(TARGET ui_menu APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ui/menu.rml"
                 "${CMAKE_CURRENT_SOURCE_DIR}/ui/menu.rcss")
else()
    target_compile_definitions(ui_menu PRIVATE UI_MENU_DOCUMENTS="${CMAKE_CURRENT_SOURCE_DIR}/ui"
                                               UI_MENU_FONTS="${UI_MENU_FONT_DIR}")
endif()
