add_library(gvfg_osd SHARED gvfg_osd.def include/gvfg_osd.h
    src/gvfg_osd_api.cpp src/gvfg_osd.cpp src/gvfg_osd_core.h
    src/gvfg_gpu_osd.cpp src/gvfg_gpu_osd.h)
set_target_properties(gvfg_osd PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_include_directories(gvfg_osd PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/gvfg/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/gvfg/src)
target_compile_definitions(gvfg_osd PRIVATE GVFG_OSD_BUILD)
target_link_libraries(gvfg_osd PRIVATE gvfg d2d1 dwrite windowscodecs ole32 d3d11 D3DCompiler)
if(MSVC)
  target_compile_options(gvfg_osd PRIVATE /utf-8 /EHsc)
endif()
if(MSVC AND GVFG_MINGW_DLLTOOL)
  add_custom_command(TARGET gvfg_osd POST_BUILD
    COMMAND "${GVFG_MINGW_DLLTOOL}"
      -d "${CMAKE_CURRENT_SOURCE_DIR}/gvfg_osd.def"
      -D gvfg_osd.dll -l libgvfg_osd.dll.a
    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    COMMENT "Generating MinGW import library for gvfg_osd.dll"
    VERBATIM
  )
  install(FILES "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/libgvfg_osd.dll.a"
    DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()
install(TARGETS gvfg_osd
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/gvfg_osd.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
