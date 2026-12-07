cmake_minimum_required(VERSION 3.16)
project(soft3d_showcase_host LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CORE "${CMAKE_CURRENT_SOURCE_DIR}/../../../engine/coremre")

add_executable(soft3d_showcase_regression
  showcase_test.cpp
  ../src/showcase.cpp
  ../src/mesh.cpp
  ${CORE}/src/graphics/VxpSoft3D.cpp
  ${CORE}/src/graphics/VxpRender2D.cpp
  ${CORE}/src/graphics/VxpSpriteFx.cpp
  ${CORE}/src/graphics/VxpBlend2D.cpp
  ${CORE}/src/graphics/VxpAnim2D.cpp
  ${CORE}/src/graphics/VxpDitherPattern.cpp
  ${CORE}/src/graphics/VxpPalette2D.cpp
)
target_include_directories(soft3d_showcase_regression PRIVATE
  ../src
  ${CORE}/include)

enable_testing()
add_test(NAME soft3d_showcase_regression COMMAND soft3d_showcase_regression)
