configure_file(version.h.in version.h @ONLY)
add_executable(imadoko WIN32 main.cpp alerts.cpp alert_map.cpp jlog_dialog.cpp jlog_link.cpp lan_link.cpp receiver.cpp ports.cpp spot_download.cpp theme.cpp wsjtx_link.cpp app.rc)
set_source_files_properties(app.rc PROPERTIES OBJECT_DEPENDS ${PROJECT_SOURCE_DIR}/data/l1s_map.bin)
target_compile_definitions(imadoko PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 APP_VERSION="${PROJECT_VERSION}")
target_include_directories(imadoko PRIVATE ${CMAKE_CURRENT_BINARY_DIR})  # version.h
target_link_libraries(imadoko PRIVATE imdk comctl32 comdlg32 setupapi shell32 gdi32 advapi32 uxtheme dwmapi ws2_32 iphlpapi bcrypt winhttp)
if(MINGW)
  target_link_options(imadoko PRIVATE -municode)
endif()
if(MSVC)
  # The manifest comes from app.rc.
  target_link_options(imadoko PRIVATE /MANIFEST:NO)
endif()
