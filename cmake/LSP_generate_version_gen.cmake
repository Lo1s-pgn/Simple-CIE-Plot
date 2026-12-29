# Writes version_gen.h from repo-root VERSION (first line), matching Makefile logic.
function(lsp_cie_plot_write_version_gen header_path version_file_path)
  if(NOT EXISTS "${version_file_path}")
    message(FATAL_ERROR "VERSION file not found: ${version_file_path}")
  endif()
  file(STRINGS "${version_file_path}" _lines LIMIT_COUNT 1 ENCODING UTF-8)
  if(_lines STREQUAL "")
    message(FATAL_ERROR "VERSION file is empty: ${version_file_path}")
  endif()
  list(GET _lines 0 _line)
  string(STRIP "${_line}" _line)
  string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)[ \t]*(.*)$" _m "${_line}")
  if(NOT _m)
    message(FATAL_ERROR "Bad VERSION first line (expected MAJ.MIN.PATCH [optional suffix]): ${_line}")
  endif()
  set(_maj "${CMAKE_MATCH_1}")
  set(_min "${CMAKE_MATCH_2}")
  set(_pat "${CMAKE_MATCH_3}")
  set(_suffix "${CMAKE_MATCH_4}")
  string(STRIP "${_suffix}" _suffix)
  set(_numeric "${_maj}.${_min}.${_pat}")
  if(_suffix STREQUAL "")
    set(_display "${_numeric}")
  else()
    set(_display "${_numeric} ${_suffix}")
  endif()
  set(_ofxid "com.LSP.CiePlot.${_numeric}")
  file(WRITE "${header_path}"
    "/* Generated from VERSION (first line) — do not edit */\n"
    "#ifndef VERSION_GEN_H\n"
    "#define VERSION_GEN_H\n"
    "#define PLUGIN_VERSION_STR \"${_display}\"\n"
    "#define PLUGIN_VERSION_MAJOR ${_maj}\n"
    "#define PLUGIN_VERSION_MINOR ${_min}\n"
    "#define PLUGIN_VERSION_PATCH ${_pat}\n"
    "#define PLUGIN_OFX_IDENTIFIER \"${_ofxid}\"\n"
    "#endif\n")
endfunction()
