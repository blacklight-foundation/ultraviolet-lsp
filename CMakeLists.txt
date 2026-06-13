cmake_minimum_required(VERSION 4.0.1)

project(ultraviolet-lsp LANGUAGES CXX)

include(GNUInstallDirs)

set(ULTRAVIOLET_REPO
    "${CMAKE_CURRENT_SOURCE_DIR}/../ultraviolet"
    CACHE PATH
    "Path to the sibling blacklight-foundation/ultraviolet checkout")

set(ULTRAVIOLET_BUILD_DIR
    "${ULTRAVIOLET_REPO}/Bootstrap/Ultraviolet/build/windows"
    CACHE PATH
    "Path to a configured Ultraviolet compiler build directory")

get_filename_component(ULTRAVIOLET_REPO "${ULTRAVIOLET_REPO}" REALPATH)
get_filename_component(ULTRAVIOLET_BUILD_DIR "${ULTRAVIOLET_BUILD_DIR}" REALPATH)

set(ULTRAVIOLET_BOOTSTRAP_DIR "${ULTRAVIOLET_REPO}/Bootstrap/Ultraviolet")
set(ULTRAVIOLET_BOOTSTRAP_SRC_DIR "${ULTRAVIOLET_BOOTSTRAP_DIR}/src")
set(ULTRAVIOLET_BOOTSTRAP_INCLUDE_DIR "${ULTRAVIOLET_BOOTSTRAP_DIR}/include")
set(ULTRAVIOLET_EXTERN_DIR "${ULTRAVIOLET_REPO}/Bootstrap/extern")

if(NOT EXISTS "${ULTRAVIOLET_REPO}/Docs/SPECIFICATION.md")
  message(FATAL_ERROR
      "ULTRAVIOLET_REPO does not point at an Ultraviolet checkout: "
      "${ULTRAVIOLET_REPO}")
endif()

if(NOT EXISTS "${ULTRAVIOLET_BUILD_DIR}/CMakeCache.txt")
  message(FATAL_ERROR
      "ULTRAVIOLET_BUILD_DIR is not a configured Ultraviolet build: "
      "${ULTRAVIOLET_BUILD_DIR}")
endif()

if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(CMAKE_CONFIGURATION_TYPES)
  foreach(config ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER "${config}" config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config_upper} "${CMAKE_BINARY_DIR}/out/${config}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${config_upper} "${CMAKE_BINARY_DIR}/lib/${config}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${config_upper} "${CMAKE_BINARY_DIR}/lib/${config}")
  endforeach()
endif()

function(uv_lsp_require_file path description)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "${description} not found: ${path}")
  endif()
endfunction()

function(uv_lsp_import_ultraviolet_library target_name library_name)
  add_library(${target_name} STATIC IMPORTED GLOBAL)

  if(WIN32)
    set(debug_path "${ULTRAVIOLET_BUILD_DIR}/Debug/${library_name}.lib")
    set(release_path "${ULTRAVIOLET_BUILD_DIR}/Release/${library_name}.lib")
    uv_lsp_require_file("${release_path}" "${library_name} release library")
    set_target_properties(${target_name} PROPERTIES
      IMPORTED_CONFIGURATIONS "DEBUG;RELEASE;RELWITHDEBINFO;MINSIZEREL"
      IMPORTED_LOCATION_DEBUG "${debug_path}"
      IMPORTED_LOCATION_RELEASE "${release_path}"
      IMPORTED_LOCATION_RELWITHDEBINFO "${release_path}"
      IMPORTED_LOCATION_MINSIZEREL "${release_path}"
    )
  else()
    set(library_path "${ULTRAVIOLET_BUILD_DIR}/lib${library_name}.a")
    uv_lsp_require_file("${library_path}" "${library_name} library")
    set_target_properties(${target_name} PROPERTIES
      IMPORTED_LOCATION "${library_path}"
    )
  endif()
endfunction()

uv_lsp_import_ultraviolet_library(uv_compiler_tooling uv_tooling)
uv_lsp_import_ultraviolet_library(uv_compiler_analysis uv_analysis)
uv_lsp_import_ultraviolet_library(uv_compiler_comptime uv_comptime)
uv_lsp_import_ultraviolet_library(uv_compiler_source uv_source)
uv_lsp_import_ultraviolet_library(uv_compiler_project uv_project)
uv_lsp_import_ultraviolet_library(uv_compiler_core uv_core)

set(LLVM_ROOT "" CACHE PATH "Path to the LLVM root used by the Ultraviolet compiler build")
if(NOT LLVM_ROOT)
  if(EXISTS "${ULTRAVIOLET_EXTERN_DIR}/llvm/llvm-21.1.8-x86_64/lib/cmake/llvm")
    set(LLVM_ROOT "${ULTRAVIOLET_EXTERN_DIR}/llvm/llvm-21.1.8-x86_64")
  elseif(EXISTS "${ULTRAVIOLET_EXTERN_DIR}/llvm/llvm-21.1.8-x86_64-sysv/lib/cmake/llvm")
    set(LLVM_ROOT "${ULTRAVIOLET_EXTERN_DIR}/llvm/llvm-21.1.8-x86_64-sysv")
  endif()
endif()

if(NOT LLVM_ROOT)
  message(FATAL_ERROR "LLVM_ROOT was not provided and no vendored LLVM root was found")
endif()

set(LLVM_DIR "${LLVM_ROOT}/lib/cmake/llvm")
find_package(LLVM REQUIRED CONFIG)
llvm_map_components_to_libnames(LLVM_SUPPORT_LIBS Support)

set(UV_LSP_ICU_LIBS)
set(UV_LSP_ICU_INCLUDE_DIRS)
set(UV_LSP_RUNTIME_FILES)
if(WIN32)
  set(UV_LSP_ICU_ROOT "${ULTRAVIOLET_EXTERN_DIR}/icu/win64")
  set(UV_LSP_ICU_INCLUDE_DIRS "${UV_LSP_ICU_ROOT}/include")
  set(UV_LSP_ICU_LIB_DIR "${UV_LSP_ICU_ROOT}/lib64")
  set(UV_LSP_RUNTIME_DLLS)
  foreach(icu_library IN ITEMS icudt icuin icuuc)
    set(icu_path "${UV_LSP_ICU_LIB_DIR}/${icu_library}.lib")
    uv_lsp_require_file("${icu_path}" "${icu_library} import library")
    list(APPEND UV_LSP_ICU_LIBS "${icu_path}")
  endforeach()
  foreach(icu_runtime IN ITEMS icudt72.dll icuin72.dll icuuc72.dll)
    set(icu_runtime_path "${UV_LSP_ICU_ROOT}/bin64/${icu_runtime}")
    uv_lsp_require_file("${icu_runtime_path}" "${icu_runtime} runtime")
    list(APPEND UV_LSP_RUNTIME_DLLS "${icu_runtime_path}")
  endforeach()
  set(UV_LSP_RUNTIME_FILES ${UV_LSP_RUNTIME_DLLS})
elseif(APPLE)
  set(UV_LSP_ICU_ROOT "${ULTRAVIOLET_EXTERN_DIR}/icu/macos")
  set(UV_LSP_ICU_INCLUDE_DIRS "${UV_LSP_ICU_ROOT}/include")
  set(UV_LSP_ICU_LIB_DIR "${UV_LSP_ICU_ROOT}/lib")
  set(UV_LSP_MACOS_ICUI18N_DYLIB_NAME "libicui18n.72.dylib")
  set(UV_LSP_MACOS_ICUUC_DYLIB_NAME "libicuuc.72.dylib")
  set(UV_LSP_MACOS_ICUDATA_DYLIB_NAME "libicudata.72.dylib")
  set(UV_LSP_MACOS_ICUI18N_DYLIB
      "${UV_LSP_ICU_LIB_DIR}/${UV_LSP_MACOS_ICUI18N_DYLIB_NAME}")
  set(UV_LSP_MACOS_ICUUC_DYLIB
      "${UV_LSP_ICU_LIB_DIR}/${UV_LSP_MACOS_ICUUC_DYLIB_NAME}")
  set(UV_LSP_MACOS_ICUDATA_DYLIB
      "${UV_LSP_ICU_LIB_DIR}/${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}")
  set(UV_LSP_MACOS_ICU_STAGE_DIR "${CMAKE_BINARY_DIR}/lib")
  set(UV_LSP_MACOS_ICUI18N_DYLIB_STAGE
      "${UV_LSP_MACOS_ICU_STAGE_DIR}/${UV_LSP_MACOS_ICUI18N_DYLIB_NAME}")
  set(UV_LSP_MACOS_ICUUC_DYLIB_STAGE
      "${UV_LSP_MACOS_ICU_STAGE_DIR}/${UV_LSP_MACOS_ICUUC_DYLIB_NAME}")
  set(UV_LSP_MACOS_ICUDATA_DYLIB_STAGE
      "${UV_LSP_MACOS_ICU_STAGE_DIR}/${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}")
  set(UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT
      "${ULTRAVIOLET_BOOTSTRAP_DIR}/cmake/normalize_macos_dylib.cmake")
  set(UV_LSP_MACOS_ICUI18N_DEPENDENCIES
      "${UV_LSP_MACOS_ICUUC_DYLIB_NAME},${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}")

  foreach(required_icu_path IN ITEMS
      "${UV_LSP_ICU_INCLUDE_DIRS}"
      "${UV_LSP_MACOS_ICUI18N_DYLIB}"
      "${UV_LSP_MACOS_ICUUC_DYLIB}"
      "${UV_LSP_MACOS_ICUDATA_DYLIB}"
      "${UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT}")
    if(NOT EXISTS "${required_icu_path}")
      message(FATAL_ERROR
          "Required prebuilt macOS ICU payload is missing: "
          "${required_icu_path}")
    endif()
  endforeach()

  add_custom_command(
    OUTPUT
      "${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${UV_LSP_MACOS_ICU_STAGE_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${UV_LSP_MACOS_ICUI18N_DYLIB}"
            "${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
    COMMAND "${CMAKE_COMMAND}"
            "-DUV_DYLIB_PATH=${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
            "-DUV_DYLIB_ID=@rpath/${UV_LSP_MACOS_ICUI18N_DYLIB_NAME}"
            "-DUV_DYLIB_DEPENDENCY_NAMES=${UV_LSP_MACOS_ICUI18N_DEPENDENCIES}"
            -P "${UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${UV_LSP_MACOS_ICUUC_DYLIB}"
            "${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
    COMMAND "${CMAKE_COMMAND}"
            "-DUV_DYLIB_PATH=${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
            "-DUV_DYLIB_ID=@rpath/${UV_LSP_MACOS_ICUUC_DYLIB_NAME}"
            "-DUV_DYLIB_DEPENDENCY_NAMES=${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}"
            -P "${UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${UV_LSP_MACOS_ICUDATA_DYLIB}"
            "${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}"
    COMMAND "${CMAKE_COMMAND}"
            "-DUV_DYLIB_PATH=${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}"
            "-DUV_DYLIB_ID=@rpath/${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}"
            -P "${UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT}"
    DEPENDS
      "${UV_LSP_NORMALIZE_MACOS_DYLIB_SCRIPT}"
      "${UV_LSP_MACOS_ICUI18N_DYLIB}"
      "${UV_LSP_MACOS_ICUUC_DYLIB}"
      "${UV_LSP_MACOS_ICUDATA_DYLIB}"
    VERBATIM
  )
  add_custom_target(uv_lsp_macos_icu_sidecars
    DEPENDS
      "${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}"
  )

  add_library(uv_lsp_macos_icui18n SHARED IMPORTED GLOBAL)
  set_target_properties(uv_lsp_macos_icui18n PROPERTIES
    IMPORTED_LOCATION "${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
    IMPORTED_SONAME "@rpath/${UV_LSP_MACOS_ICUI18N_DYLIB_NAME}"
  )
  add_dependencies(uv_lsp_macos_icui18n uv_lsp_macos_icu_sidecars)

  add_library(uv_lsp_macos_icuuc SHARED IMPORTED GLOBAL)
  set_target_properties(uv_lsp_macos_icuuc PROPERTIES
    IMPORTED_LOCATION "${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
    IMPORTED_SONAME "@rpath/${UV_LSP_MACOS_ICUUC_DYLIB_NAME}"
  )
  add_dependencies(uv_lsp_macos_icuuc uv_lsp_macos_icu_sidecars)

  add_library(uv_lsp_macos_icudata SHARED IMPORTED GLOBAL)
  set_target_properties(uv_lsp_macos_icudata PROPERTIES
    IMPORTED_LOCATION "${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}"
    IMPORTED_SONAME "@rpath/${UV_LSP_MACOS_ICUDATA_DYLIB_NAME}"
  )
  add_dependencies(uv_lsp_macos_icudata uv_lsp_macos_icu_sidecars)

  set(UV_LSP_ICU_LIBS
      uv_lsp_macos_icui18n
      uv_lsp_macos_icuuc
      uv_lsp_macos_icudata)
  set(UV_LSP_RUNTIME_FILES
      "${UV_LSP_MACOS_ICUI18N_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUUC_DYLIB_STAGE}"
      "${UV_LSP_MACOS_ICUDATA_DYLIB_STAGE}")
else()
  set(UV_LSP_ICU_LIBS
      "${ULTRAVIOLET_EXTERN_DIR}/icu/linux/lib/libicui18n.so.72"
      "${ULTRAVIOLET_EXTERN_DIR}/icu/linux/lib/libicuuc.so.72"
      "${ULTRAVIOLET_EXTERN_DIR}/icu/linux/lib/libicudata.so.72")
  set(UV_LSP_ICU_DATA_FILE
      "${ULTRAVIOLET_EXTERN_DIR}/icu/linux/lib/icudt72l.dat")
  uv_lsp_require_file("${UV_LSP_ICU_DATA_FILE}" "Linux ICU data file")
  set(UV_LSP_RUNTIME_FILES ${UV_LSP_ICU_LIBS} "${UV_LSP_ICU_DATA_FILE}")
endif()

add_library(uv_lsp_core STATIC
  src/lsp/diagnostic_adapter.cpp
  src/lsp/json_rpc.cpp
  src/lsp/protocol.cpp
  src/lsp/semantic_tokens.cpp
  src/lsp/server.cpp
)

target_compile_features(uv_lsp_core PUBLIC cxx_std_20)
target_include_directories(uv_lsp_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${ULTRAVIOLET_BOOTSTRAP_INCLUDE_DIR}"
  "${ULTRAVIOLET_REPO}/Bootstrap"
  "${ULTRAVIOLET_EXTERN_DIR}/tomlplusplus/include"
)
target_include_directories(uv_lsp_core SYSTEM PUBLIC
  "${LLVM_INCLUDE_DIRS}"
)

if(UV_LSP_ICU_INCLUDE_DIRS)
  target_include_directories(uv_lsp_core PRIVATE "${UV_LSP_ICU_INCLUDE_DIRS}")
endif()

target_compile_definitions(uv_lsp_core PRIVATE ${LLVM_DEFINITIONS})
target_link_libraries(uv_lsp_core PUBLIC
  uv_compiler_tooling
  uv_compiler_analysis
  uv_compiler_comptime
  uv_compiler_source
  uv_compiler_project
  uv_compiler_core
  ${LLVM_SUPPORT_LIBS}
  ${UV_LSP_ICU_LIBS}
)

if(WIN32)
  target_link_libraries(uv_lsp_core PUBLIC dbghelp)
elseif(APPLE)
  add_dependencies(uv_lsp_core uv_lsp_macos_icu_sidecars)
endif()

add_executable(uv-lsp
  src/lsp/main.cpp
  "${ULTRAVIOLET_BOOTSTRAP_SRC_DIR}/06_driver/version.cpp"
)

target_compile_features(uv-lsp PRIVATE cxx_std_20)
target_include_directories(uv-lsp PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${ULTRAVIOLET_BOOTSTRAP_INCLUDE_DIR}"
  "${ULTRAVIOLET_REPO}/Bootstrap"
)
target_include_directories(uv-lsp SYSTEM PRIVATE
  "${LLVM_INCLUDE_DIRS}"
)
target_compile_definitions(uv-lsp PRIVATE ${LLVM_DEFINITIONS})
target_link_libraries(uv-lsp PRIVATE uv_lsp_core)

if(APPLE)
  set_target_properties(uv-lsp PROPERTIES
    BUILD_RPATH "@loader_path/../lib;@loader_path/../../lib"
    INSTALL_RPATH "@executable_path/../${CMAKE_INSTALL_LIBDIR}"
  )
elseif(UNIX)
  set_target_properties(uv-lsp PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
  )
endif()

if(WIN32)
  add_custom_command(TARGET uv-lsp POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            ${UV_LSP_RUNTIME_DLLS}
            "$<TARGET_FILE_DIR:uv-lsp>"
    COMMAND_EXPAND_LISTS
  )
endif()

install(TARGETS uv-lsp
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

if(WIN32 AND UV_LSP_RUNTIME_FILES)
  install(FILES ${UV_LSP_RUNTIME_FILES}
    DESTINATION "${CMAKE_INSTALL_BINDIR}"
  )
elseif(UNIX AND UV_LSP_RUNTIME_FILES)
  install(FILES ${UV_LSP_RUNTIME_FILES}
    DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  )
endif()

install(FILES README.md LICENSE.md
  DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)

set(CPACK_PACKAGE_NAME "ultraviolet-lsp")
set(CPACK_PACKAGE_VENDOR "The Blacklight Foundation")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Language Server Protocol implementation for Ultraviolet")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "ultraviolet-lsp")
include(CPack)

enable_testing()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME uv-lsp-version
    COMMAND $<TARGET_FILE:uv-lsp> --version)
  add_test(NAME uv-lsp-protocol
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/lsp_protocol_driver.py"
            "$<TARGET_FILE:uv-lsp>")
endif()
