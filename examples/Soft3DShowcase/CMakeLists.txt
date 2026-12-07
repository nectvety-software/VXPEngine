cmake_minimum_required(VERSION 3.10)
project(soft3d_showcase)
set(APP_NAME "soft3d_showcase")
set(DEVELOPER_NAME "VXPstore")
set(RAM "900")
set(IMSI "91234567890" CACHE STRING "IMSI")
set(API "File ProMng")
set(APPID "6053401" CACHE STRING "App id")
set(CERTID "1" CACHE STRING "Certificate id")
set(CERT "none" CACHE STRING "Certificate")
option(BACKGROUND "Background mode" OFF)
set(MRE_SDK "$ENV{MRE_SDK}" CACHE STRING "MRE SDK")
set(VXPE_PYTHON "$ENV{VXPE_PYTHON}" CACHE FILEPATH "Python")
set(VXPE_SDK_TOOLS "$ENV{VXPE_SDK_TOOLS}" CACHE PATH "VXPEngine SDK tools")
if(NOT VXPE_PYTHON)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(VXPE_PYTHON "${Python3_EXECUTABLE}")
endif()
if(NOT EXISTS "${VXPE_SDK_TOOLS}/vxp_pack.py")
  message(FATAL_ERROR "Missing VXPEngine SDK tools; set -DVXPE_SDK_TOOLS=<engine/coremre/tools>")
endif()
if(BACKGROUND)
  add_definitions(-DSUPPORT_BG)
endif()
include(.vxpe/cmake/MreUtils.cmake)
if(DEFINED COREMRE_PACKAGE_DIR AND EXISTS "${COREMRE_PACKAGE_DIR}/cmake/UseCoremre.cmake")
  include("${COREMRE_PACKAGE_DIR}/cmake/UseCoremre.cmake")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/coremre/CMakeLists.txt")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../engine/coremre" "${CMAKE_BINARY_DIR}/coremre")
else()
  message(FATAL_ERROR "Missing coremre package")
endif()

# The core header and the core library have to come from the same tree. This
# project lives inside the engine repo, so .vxpe/platform/main/CMakeLists.txt puts
# ../../engine/coremre/include on the include path while the `coremre` target
# linked here is the packaged one. When that package predates the in-tree core the
# build compiles against the new header and then dies at LINK time with
# "undefined reference" naming a function that is plainly declared in the header
# it just used -- which reads like a core defect and is not one. Compare the two
# header sets at configure time and name the real cause instead.
if(DEFINED COREMRE_PACKAGE_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/coremre/include")
  set(_core_tree_inc "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/coremre/include")
  file(GLOB_RECURSE _core_tree_hdrs RELATIVE "${_core_tree_inc}" "${_core_tree_inc}/*.h")
  set(_core_skew "")
  set(_core_skew_count 0)
  foreach(_core_h IN LISTS _core_tree_hdrs)
    set(_core_pkg_h "${COREMRE_PACKAGE_DIR}/include/${_core_h}")
    set(_core_same FALSE)
    if(EXISTS "${_core_pkg_h}")
      file(SHA256 "${_core_tree_inc}/${_core_h}" _core_hash_tree)
      file(SHA256 "${_core_pkg_h}" _core_hash_pkg)
      if(_core_hash_tree STREQUAL _core_hash_pkg)
        set(_core_same TRUE)
      endif()
    endif()
    if(NOT _core_same)
      math(EXPR _core_skew_count "${_core_skew_count} + 1")
      if(_core_skew_count LESS_EQUAL 5)
        string(APPEND _core_skew "\n    ${_core_h}")
      endif()
    endif()
  endforeach()
  if(_core_skew_count GREATER 0)
    message(FATAL_ERROR
      "Lệch phiên bản coremre: ${_core_skew_count} header trong cây nguồn khác gói core đang link."
      "\n  Gói đang dùng: ${COREMRE_PACKAGE_DIR}"
      "\n  Header lệch:${_core_skew}"
      "\n  Dự án biên dịch bằng header trong cây nguồn nhưng link thư viện của gói,"
      "\n  nên symbol mới sẽ báo 'undefined reference' ngay ở bước link."
      "\n  Sửa: chạy tools/pack_core.py để đóng gói lại, rồi cập nhật thư mục"
      "\n  packaging/coremre/<version> của bản IDE đang build (bản cài đặt).")
  endif()
endif()

add_subdirectory(.vxpe/platform/resources resources)
add_subdirectory(.vxpe/platform/mreapi mreapi)
add_subdirectory(.vxpe/platform/run run)
add_subdirectory(.vxpe/platform/main main)
