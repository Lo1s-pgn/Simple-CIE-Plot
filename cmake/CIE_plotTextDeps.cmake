include_guard(GLOBAL)

include(CMakeParseArguments)
include(ExternalProject)

set(CIE_PLOT_TEXT_DEPS_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

set(CIE_PLOT_FREETYPE_URL
  "https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz")
set(CIE_PLOT_FREETYPE_URL_HASH
  "SHA256=bc5c898e4756d373e0d991bab053036c5eb2aa7c0d5c67e8662ddc6da40c4103")

function(_cie_plot_append_cmake_cache_arg out_var cache_type variable_name)
  set(_args "${${out_var}}")
  if(DEFINED ${variable_name} AND NOT "${${variable_name}}" STREQUAL "")
    set(_value "${${variable_name}}")
    string(REPLACE ";" "|" _value "${_value}")
    list(APPEND _args "-D${variable_name}:${cache_type}=${_value}")
  endif()
  set(${out_var} "${_args}" PARENT_SCOPE)
endfunction()

function(_cie_plot_get_apple_flag_string out_var)
  set(_apple_flags)
  if(APPLE)
    if(DEFINED CMAKE_OSX_ARCHITECTURES AND NOT CMAKE_OSX_ARCHITECTURES STREQUAL "")
      foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
        list(APPEND _apple_flags "-arch" "${_arch}")
      endforeach()
    endif()
    if(DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND NOT CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
      list(APPEND _apple_flags "-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
  endif()

  if(_apple_flags)
    string(JOIN " " _apple_flag_string ${_apple_flags})
  else()
    set(_apple_flag_string "")
  endif()
  set(${out_var} "${_apple_flag_string}" PARENT_SCOPE)
endfunction()

function(_cie_plot_text_lib_filename out_var base_name)
  if(WIN32)
    set(${out_var} "${base_name}.lib" PARENT_SCOPE)
  else()
    set(${out_var} "lib${base_name}.a" PARENT_SCOPE)
  endif()
endfunction()

function(cie_plot_configure_text_deps)
  set(options)
  set(one_value_args OUT_TARGET OUT_EXTERNAL_TARGET)
  cmake_parse_arguments(ARG "${options}" "${one_value_args}" "" ${ARGN})

  if(NOT ARG_OUT_TARGET)
    message(FATAL_ERROR "cie_plot_configure_text_deps requires OUT_TARGET.")
  endif()

  if(CIE_PLOT_USE_BUNDLED_TEXT_DEPS)
    if(CMAKE_MAKE_PROGRAM AND EXISTS "${CMAKE_MAKE_PROGRAM}")
      set(_cie_plot_ninja "${CMAKE_MAKE_PROGRAM}")
    else()
      find_program(_cie_plot_ninja NAMES ninja ninja-build)
    endif()

    set(_text_root "${CMAKE_BINARY_DIR}/text-deps")
    set(_text_install_prefix "${_text_root}/install")
    file(MAKE_DIRECTORY "${_text_install_prefix}")

    set(_freetype_cmake_args
      -DCMAKE_INSTALL_PREFIX:PATH=<INSTALL_DIR>
      -DCMAKE_INSTALL_LIBDIR:STRING=lib
      -DCMAKE_BUILD_TYPE:STRING=Release
      -DCMAKE_POSITION_INDEPENDENT_CODE:BOOL=ON
      -DBUILD_SHARED_LIBS:BOOL=OFF
      -DFT_DISABLE_ZLIB:BOOL=ON
      -DFT_DISABLE_BZIP2:BOOL=ON
      -DFT_DISABLE_PNG:BOOL=ON
      -DFT_DISABLE_HARFBUZZ:BOOL=ON
      -DFT_DISABLE_BROTLI:BOOL=ON)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args FILEPATH CMAKE_C_COMPILER)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args FILEPATH CMAKE_CXX_COMPILER)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args FILEPATH CMAKE_MAKE_PROGRAM)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args FILEPATH CMAKE_TOOLCHAIN_FILE)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args STRING CMAKE_OSX_ARCHITECTURES)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args STRING CMAKE_OSX_DEPLOYMENT_TARGET)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args PATH CMAKE_OSX_SYSROOT)
    _cie_plot_append_cmake_cache_arg(_freetype_cmake_args STRING CMAKE_MSVC_RUNTIME_LIBRARY)
    if(APPLE)
      _cie_plot_get_apple_flag_string(_freetype_apple_flag_string)
      if(NOT _freetype_apple_flag_string STREQUAL "")
        list(APPEND _freetype_cmake_args
          "-DCMAKE_C_FLAGS:STRING=${_freetype_apple_flag_string}"
          "-DCMAKE_CXX_FLAGS:STRING=${_freetype_apple_flag_string}"
          "-DCMAKE_ASM_FLAGS:STRING=${_freetype_apple_flag_string}")
      endif()
    endif()

    set(_freetype_generator_args CMAKE_GENERATOR "${CMAKE_GENERATOR}")
    if(DEFINED CMAKE_GENERATOR_PLATFORM AND NOT CMAKE_GENERATOR_PLATFORM STREQUAL "")
      list(APPEND _freetype_generator_args CMAKE_GENERATOR_PLATFORM "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(DEFINED CMAKE_GENERATOR_TOOLSET AND NOT CMAKE_GENERATOR_TOOLSET STREQUAL "")
      list(APPEND _freetype_generator_args CMAKE_GENERATOR_TOOLSET "${CMAKE_GENERATOR_TOOLSET}")
    endif()
    _cie_plot_text_lib_filename(_freetype_library_name "freetype")
    set(_freetype_library "${_text_install_prefix}/lib/${_freetype_library_name}")

    ExternalProject_Add(cie_plot_freetype_ep
      LIST_SEPARATOR |
      URL "${CIE_PLOT_FREETYPE_URL}"
      URL_HASH "${CIE_PLOT_FREETYPE_URL_HASH}"
      DOWNLOAD_EXTRACT_TIMESTAMP FALSE
      PREFIX "${_text_root}/freetype"
      INSTALL_DIR "${_text_install_prefix}"
      BUILD_BYPRODUCTS "${_freetype_library}"
      PATCH_COMMAND ${CMAKE_COMMAND} -DFT_SOURCE_DIR=<SOURCE_DIR> -P "${CIE_PLOT_TEXT_DEPS_CMAKE_DIR}/PatchFreeTypeCMake.cmake"
      ${_freetype_generator_args}
      CMAKE_ARGS ${_freetype_cmake_args}
      BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release
      INSTALL_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --target install
      USES_TERMINAL_CONFIGURE TRUE
      USES_TERMINAL_BUILD TRUE
      USES_TERMINAL_INSTALL TRUE)

    add_library(cie_plot_freetype STATIC IMPORTED GLOBAL)
    set_target_properties(cie_plot_freetype PROPERTIES
      IMPORTED_LOCATION "${_freetype_library}"
      INTERFACE_INCLUDE_DIRECTORIES "${_text_install_prefix}/include/freetype2")

    add_custom_target(CIE_plotTextDepsExternal)
    add_dependencies(CIE_plotTextDepsExternal cie_plot_freetype_ep)
    add_dependencies(cie_plot_freetype cie_plot_freetype_ep)

    add_library(CIE_plotTextDeps INTERFACE)
    target_link_libraries(CIE_plotTextDeps INTERFACE cie_plot_freetype)
    target_include_directories(CIE_plotTextDeps INTERFACE
      "${_text_install_prefix}/include/freetype2")
    if(UNIX AND NOT APPLE)
      target_link_libraries(CIE_plotTextDeps INTERFACE Threads::Threads m)
    endif()

    set(CIE_PLOT_TEXT_DEPS_PROVIDER "bundled" CACHE INTERNAL "CIE_plot text dependency provider" FORCE)
    set(${ARG_OUT_TARGET} CIE_plotTextDeps PARENT_SCOPE)
    if(ARG_OUT_EXTERNAL_TARGET)
      set(${ARG_OUT_EXTERNAL_TARGET} CIE_plotTextDepsExternal PARENT_SCOPE)
    endif()
    return()
  endif()

  if(NOT CIE_PLOT_TEXT_DEPS_ALLOW_SYSTEM)
    message(FATAL_ERROR
      "CIE_plot text dependencies are configured to avoid system packages.\n"
      "Use the default bundled path, or explicitly enable system packages with:\n"
      "  -DCIE_PLOT_TEXT_DEPS_ALLOW_SYSTEM=ON")
  endif()

  find_package(Freetype REQUIRED)

  add_library(CIE_plotTextDeps INTERFACE)
  target_link_libraries(CIE_plotTextDeps INTERFACE Freetype::Freetype)
  set(CIE_PLOT_TEXT_DEPS_PROVIDER "system" CACHE INTERNAL "CIE_plot text dependency provider" FORCE)
  set(${ARG_OUT_TARGET} CIE_plotTextDeps PARENT_SCOPE)
  if(ARG_OUT_EXTERNAL_TARGET)
    set(${ARG_OUT_EXTERNAL_TARGET} "" PARENT_SCOPE)
  endif()
endfunction()

function(cie_plot_attach_text_assets target_name)
  set(options)
  set(one_value_args)
  set(multi_value_args ASSETS DESTINATIONS)
  cmake_parse_arguments(ARG "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})

  foreach(_font_asset IN LISTS ARG_ASSETS)
    if(EXISTS "${_font_asset}")
      foreach(_destination IN LISTS ARG_DESTINATIONS)
        add_custom_command(TARGET ${target_name} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E make_directory "${_destination}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_font_asset}" "${_destination}"
          VERBATIM)
      endforeach()
    endif()
  endforeach()
endfunction()
