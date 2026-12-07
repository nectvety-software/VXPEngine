cmake_minimum_required (VERSION 3.10)

project("pixelorama_lab")

# ---------------------------------------------------------------------------
# Dự án TRỐNG do VXPEngine sinh ra (template_blank):
#   - Không tài nguyên, không SFX; thêm từ Thư viện của VXPEngine khi cần.
#   - App ID riêng do engine cấp khi tạo dự án (set(APPID ...) được patch).
#   - Không chứa khóa ký: bản signed do VXPEngine build bằng khóa của engine.
# ---------------------------------------------------------------------------
set(APP_NAME "pixelorama_lab")
set(DEVELOPER_NAME "VXPstore")
set(RAM "800")
set(IMSI "91234567890" CACHE STRING "Imsi of first SIM-card (Nokia needs a leading 9)")
set(API "File Audio ProMng")
set(APPID "9821907" CACHE STRING "App id")
add_definitions(-DVXPE_APP_ID=${APPID})
set(CERTID "1" CACHE STRING "Cert id")
set(CERT "none" CACHE STRING "Path to cert")
option(BACKGROUND "App can work background" OFF)

set(MRE_SDK "$ENV{MRE_SDK}" CACHE STRING "MRE SDK dir")
set(VXPE_PYTHON "$ENV{VXPE_PYTHON}" CACHE FILEPATH "Python used by VXPEngine SDK tools")
set(VXPE_SDK_TOOLS "$ENV{VXPE_SDK_TOOLS}" CACHE PATH "VXPEngine SDK tools directory")
if(NOT VXPE_PYTHON)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(VXPE_PYTHON "${Python3_EXECUTABLE}")
endif()
if(NOT EXISTS "${VXPE_SDK_TOOLS}/vxp_pack.py")
    message(FATAL_ERROR "Thieu VXPEngine SDK tools: truyen -DVXPE_SDK_TOOLS=<engine/coremre/tools>")
endif()

if(BACKGROUND)
    add_definitions(-DSUPPORT_BG)
endif()

include(.vxpe/cmake/MreUtils.cmake)

# --- VXPEngine core: coremre (core duy nhất, gộp từ vxpstore/corevxp) ---
# Core dùng chung: ưu tiên gói coremre đã ký do VXPEngine truyền qua
# -DCOREMRE_PACKAGE_DIR; project cũ còn engine/ trong cây thì dùng tại chỗ.
if(DEFINED COREMRE_PACKAGE_DIR AND EXISTS "${COREMRE_PACKAGE_DIR}/cmake/UseCoremre.cmake")
    include("${COREMRE_PACKAGE_DIR}/cmake/UseCoremre.cmake")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/coremre/CMakeLists.txt")
    add_subdirectory(engine/coremre)
else()
    # This sample lives inside the engine tree, so it must build against the
    # working core rather than the last packaged one: PixeloramaLab exercises
    # the seven Pixelorama effect modules (VxpBlend2D, VxpDitherPattern,
    # VxpToneMap2D, VxpPosterize2D, VxpOutline2D, VxpReplace2D, VxpAnim2D),
    # which only exist in engine/coremre at the repo root.
    get_filename_component(VXPE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    if(EXISTS "${VXPE_ROOT}/engine/coremre/CMakeLists.txt")
        add_subdirectory("${VXPE_ROOT}/engine/coremre" "${CMAKE_BINARY_DIR}/coremre")
    else()
        message(FATAL_ERROR "Thieu core coremre: chay qua VXPEngine hoac truyen -DCOREMRE_PACKAGE_DIR=<goi core>")
    endif()
endif()

add_subdirectory(.vxpe/platform/resources resources)
add_subdirectory(.vxpe/platform/mreapi mreapi)
add_subdirectory(.vxpe/platform/run run)
add_subdirectory(.vxpe/platform/main main)
