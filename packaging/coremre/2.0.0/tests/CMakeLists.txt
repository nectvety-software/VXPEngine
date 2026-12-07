cmake_minimum_required(VERSION 3.16)
project(vxpgdx_regressions LANGUAGES C CXX)

enable_testing()

set(CORE_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
if(EXISTS "${CORE_DIR}/tools/vxpgdx_pack_tiled.py")
    set(VXPGDX_PACK_TILED "${CORE_DIR}/tools/vxpgdx_pack_tiled.py")
else()
    set(VXPGDX_PACK_TILED "${CORE_DIR}/../../tools/vxpgdx_pack_tiled.py")
endif()
if(EXISTS "${CORE_DIR}/tools/vxp_import_sprite_forge.py")
    set(VXPE_SPRITE_FORGE "${CORE_DIR}/tools/vxp_import_sprite_forge.py")
else()
    set(VXPE_SPRITE_FORGE "${CORE_DIR}/../../tools/vxp_import_sprite_forge.py")
endif()

add_library(vxpgdx_test_runtime STATIC
    "${CORE_DIR}/src/graphics/VxpColorGrade.cpp"
    "${CORE_DIR}/src/graphics/VxpRender2D.cpp"
    "${CORE_DIR}/src/graphics/VxpAnim2D.cpp"
    "${CORE_DIR}/src/graphics/VxpPalette2D.cpp"
    "${CORE_DIR}/src/graphics/VxpPosterize2D.cpp"
    "${CORE_DIR}/src/graphics/VxpBlend2D.cpp"
    "${CORE_DIR}/src/graphics/VxpDitherPattern.cpp"
    "${CORE_DIR}/src/graphics/VxpToneMap2D.cpp"
    "${CORE_DIR}/src/graphics/VxpOutline2D.cpp"
    "${CORE_DIR}/src/graphics/VxpReplace2D.cpp"
    "${CORE_DIR}/src/graphics/VxpSubpix2D.cpp"
    "${CORE_DIR}/src/graphics/VxpSurface2D.cpp"
    "${CORE_DIR}/src/graphics/VxpSpriteFx.cpp"
    "${CORE_DIR}/src/graphics/VxpSoft3D.cpp"
    "${CORE_DIR}/src/graphics/VxpActorSprite2D.cpp"
    "${CORE_DIR}/src/graphics/VxpStory2D.cpp"
    "${CORE_DIR}/src/graphics/VxpPixelFont.cpp"
    "${CORE_DIR}/src/graphics/VxpStage2D.cpp"
    "${CORE_DIR}/src/graphics/VxpScene25D.cpp"
    "${CORE_DIR}/src/graphics/VxpArtStyle.cpp"
    "${CORE_DIR}/src/graphics/VxpToon3D.cpp"
    "${CORE_DIR}/src/graphics/VxpRaycast3D.cpp"
    "${CORE_DIR}/src/graphics/VxpSuperScaler.cpp"
    "${CORE_DIR}/src/graphics/VxpDungeonFx.cpp"
    "${CORE_DIR}/src/action2d/VxpTilemap2D.cpp"
    "${CORE_DIR}/src/action2d/VxpCamera2D.cpp"
    "${CORE_DIR}/src/action2d/VxpBody2D.cpp"
    "${CORE_DIR}/src/action2d/VxpCombat2D.cpp"
    "${CORE_DIR}/src/action2d/VxpInputMap2D.cpp"
    "${CORE_DIR}/src/action2d/VxpHud2D.cpp"
    "${CORE_DIR}/src/graphics/VxpFixedQ14.cpp"
    "${CORE_DIR}/src/graphics/VxpHomestead2D.cpp"
    "${CORE_DIR}/src/platforms/VxpPower.cpp"
)
target_include_directories(vxpgdx_test_runtime PUBLIC "${CORE_DIR}/include")
target_compile_features(vxpgdx_test_runtime PUBLIC cxx_std_17)

# Indexed-colour pixel-art layer. The C file is the compile gate that keeps the
# header usable from the default C game template.
add_executable(vxpe_palette2d_regression vxpe_palette2d_regression.cpp)
target_link_libraries(vxpe_palette2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_palette2d_runtime COMMAND vxpe_palette2d_regression)
add_executable(vxpe_palette2d_c_api vxpe_palette2d_c_api.c)
set_target_properties(vxpe_palette2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_palette2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_palette2d_c_api COMMAND vxpe_palette2d_c_api)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_palette2d_regression PRIVATE -Wall -Wextra)
endif()

# The screen-space Bayer lattice: the blitter, the overlay fade and the gradient
# must threshold against one matrix, or overlapping dithered layers beat into
# noise. Cell-by-cell rather than by counter, because a counter passes on a
# pattern that is visibly wrong.
add_executable(vxpe_dither2d_regression vxpe_dither2d_regression.cpp)
target_link_libraries(vxpe_dither2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_dither2d_runtime COMMAND vxpe_dither2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_dither2d_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_dither2d_c_api vxpe_dither2d_c_api.c)
set_target_properties(vxpe_dither2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_dither2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_dither2d_c_api COMMAND vxpe_dither2d_c_api)

# Pixelorama's layer blend modes as integer RGB565 math. The gate grades every
# separable mode against the shader's float formula for every pair of channel
# values, not a sample, and pins the four legacy modes to the blitter's historic
# bit patterns. The guard-band case is what proves the clipping: an unclipped
# layer writes past the framebuffer, which no assertion inside it can observe.
add_executable(vxpe_blend2d_regression vxpe_blend2d_regression.cpp)
target_link_libraries(vxpe_blend2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_blend2d_runtime COMMAND vxpe_blend2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_blend2d_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_blend2d_c_api vxpe_blend2d_c_api.c)
set_target_properties(vxpe_blend2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_blend2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_blend2d_c_api COMMAND vxpe_blend2d_c_api)

# Pixelorama's dither-matrix library as byte thresholds. The four shipped tables
# are compared against a literal transcribed from the decoded PNGs, the tile is
# graded cell by cell rather than by counter, and the ownership rule is the
# shader's `value >= threshold` step - a tie moved to the lower level changes one
# pixel in 256 at every cell, which reads as a shifted dither edge. The C file is
# the gate that keeps VxpeDitherPattern usable as a hand-filled stack struct from
# the default C game template.
add_executable(vxpe_dither_pattern_regression vxpe_dither_pattern_regression.cpp)
target_link_libraries(vxpe_dither_pattern_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_dither_pattern_runtime COMMAND vxpe_dither_pattern_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_dither_pattern_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_dither_pattern_c_api vxpe_dither_pattern_c_api.c)
set_target_properties(vxpe_dither_pattern_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_dither_pattern_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_dither_pattern_c_api COMMAND vxpe_dither_pattern_c_api)

# Pixelorama's Gradient Map and Posterize as integer RGB565 tone ops. The LUT rows
# are golden literals emitted from the shader's own rationals (tmp/golden_emit.py),
# the ramp index is graded by the cross-multiplied band law rather than by the
# core's divide, and the RGB565-grid laws - colors + 1 bands, the differing-cell
# counts, the non-fixed-point counts that are band aliasing - are the measured
# numbers from tmp/tm_law.py rather than a sample. The two files restate the same
# reference with different arithmetic on purpose, so a mutation has to fool both.
add_executable(vxpe_tonemap2d_regression vxpe_tonemap2d_regression.cpp)
target_link_libraries(vxpe_tonemap2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_tonemap2d_runtime COMMAND vxpe_tonemap2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_tonemap2d_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_tonemap2d_c_api vxpe_tonemap2d_c_api.c)
set_target_properties(vxpe_tonemap2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_tonemap2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_tonemap2d_c_api COMMAND vxpe_tonemap2d_c_api)

# Pixelorama's Outline and Drop Shadow as blits. The differential is a literal
# transcription of the shader's two boolean tests over a padded shape array, with
# the kernel half-extent from the float formula and the offset running on the axis
# the core does not use, so a transposed table or a dropped body test disagrees.
# The ring around one pixel (4, 8, 8, 12, 20, 24), the 16-pixel eaten border of a
# solid block and the 221/349/441 sample counts are arithmetic from the tables, not
# screenshots. Guard bands matter more here than anywhere else in the suite: the
# destination rectangle is inflated by the width on all four sides.
add_executable(vxpe_outline2d_regression vxpe_outline2d_regression.cpp)
target_link_libraries(vxpe_outline2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_outline2d_runtime COMMAND vxpe_outline2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_outline2d_regression PRIVATE -Wall -Wextra)
endif()
# The C twin: the same two blits graded by a counting neighbour test instead of the
# core's early-exit scan, a rebased composite, /-and-% mask indexing and the circle
# brush proven by cross multiplication rather than by a square-root loop. It also
# names all fourteen VxpeOutlineOp fields positionally and pins sizeof/offsetof,
# which is the contract a hand-filled stack struct in a C game depends on. Codes name
# the law; the arm that broke is written to stderr.
add_executable(vxpe_outline2d_c_api vxpe_outline2d_c_api.c)
set_target_properties(vxpe_outline2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_outline2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_outline2d_c_api COMMAND vxpe_outline2d_c_api)

# Pixelorama's "find this colour within a tolerance, write another one": the four
# abs() terms of DrawingAlgos.gd:754-764 and ColorSelect.gdshader:10-17, ported to
# widened 0..255 channels and resolved once into three half-open code ranges so the
# pixel test is shifts, subtracts and compares. The regression scans all 65536
# colours against literal widening tables, hand-counts the accepted cells of its own
# fixture (10 accepted, 7 changed, 9 holes, 5 stale on the index plane), re-derives
# the band by brute force at every one of the 256 slider settings, and proves the
# stride, aliasing, repeated-pass and refused-destination laws. Tolerance 100 is the
# editor's own tool default, so the arms recolour something real instead of nothing.
add_executable(vxpe_replace2d_regression vxpe_replace2d_regression.cpp)
target_link_libraries(vxpe_replace2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_replace2d_runtime COMMAND vxpe_replace2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_replace2d_regression PRIVATE -Wall -Wextra)
endif()
# The C twin: the same recolour graded by SOLVING the band (ceil/floor of the
# inverted widening) instead of scanning the 32 or 64 candidates, a quotient-split
# widening (8c + (7c+15)/31) instead of the core's (c*255+15)/31, and a different
# slope fixture, so a mutation has to fool two derivations at once. It also fills the
# ten struct fields positionally and reads the result back as bytes, which is the
# contract a hand-filled stack VxpeReplaceColor565 in a C game depends on. Codes name
# the law; the arm that broke is printed on stdout.
add_executable(vxpe_replace2d_c_api vxpe_replace2d_c_api.c)
set_target_properties(vxpe_replace2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_replace2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_replace2d_c_api COMMAND vxpe_replace2d_c_api)

# Pixelorama's timeline: named frame regions, a per-frame duration multiplier, the
# three cursor modes the loop button cycles through and afterimage layers with the
# opacity/i falloff. The regression walks every mode over every region of a six-tag,
# eight-frame table against a forward-summing reference cursor - 2488 compared arms,
# 2758 invariant observations - and checks the region the cursor stays inside, the
# one-tick floor, the 65535 saturations, the snap on a region switch and the exact
# ghost rectangle drawn through vxpe2d_blit. The four appended clip fields all default
# to "no change", so a clip written before this module plays byte for byte as before;
# vxpe2d_anim_update only hands off to the new step when a mode or a scale is named.
add_executable(vxpe_anim2d_regression vxpe_anim2d_regression.cpp)
target_link_libraries(vxpe_anim2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_anim2d_runtime COMMAND vxpe_anim2d_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_anim2d_regression PRIVATE -Wall -Wextra)
endif()
# The C twin: the same cursor reached by feeding one exact duration per call instead
# of accumulating deltas, a triangle-wave visit order with no carried direction, a
# quotient-split duration scale rather than a shifted wide product, a period solved as
# 2n-2 and proved minimal, the falloff as a count of subtractions plus the two-sided
# floor identity, the onion offset walked frame by frame, and the tints parsed back
# into their three fields. It also builds VxpeAnimClip positionally and compares the
# new fields' offsets, which is what a C atlas table depends on. Codes name the law;
# the arm that broke is printed on stdout.
add_executable(vxpe_anim2d_c_api vxpe_anim2d_c_api.c)
set_target_properties(vxpe_anim2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_anim2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_anim2d_c_api COMMAND vxpe_anim2d_c_api)

# Sub-pixel motion quantised to whole destination pixels. The exactness of the
# carry and the evenness of the step cadence are both sequence assertions, so a
# walker that truncates or drops the remainder shows up immediately.
add_executable(vxpe_subpix2d_regression vxpe_subpix2d_regression.cpp)
target_link_libraries(vxpe_subpix2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_subpix2d_runtime COMMAND vxpe_subpix2d_regression)
add_executable(vxpe_subpix2d_c_api vxpe_subpix2d_c_api.c)
set_target_properties(vxpe_subpix2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_subpix2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_subpix2d_c_api COMMAND vxpe_subpix2d_c_api)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_subpix2d_regression PRIVATE -Wall -Wextra)
endif()

add_executable(vxpe_surface2d_regression vxpe_surface2d_regression.cpp)
target_link_libraries(vxpe_surface2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_surface2d_runtime COMMAND vxpe_surface2d_regression)
add_executable(vxpe_surface2d_c_api vxpe_surface2d_c_api.c)
set_target_properties(vxpe_surface2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_surface2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_surface2d_c_api COMMAND vxpe_surface2d_c_api)

add_executable(vxpe_story2d_regression vxpe_story2d_regression.cpp)
target_link_libraries(vxpe_story2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_story2d_runtime COMMAND vxpe_story2d_regression)
add_executable(vxpe_story2d_c_api vxpe_story2d_c_api.c)
set_target_properties(vxpe_story2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_story2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_story2d_c_api COMMAND vxpe_story2d_c_api)
add_executable(vxpe_sprite_fast_regression vxpe_sprite_fast_regression.cpp)
target_link_libraries(vxpe_sprite_fast_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_sprite_fast_runtime COMMAND vxpe_sprite_fast_regression)
add_executable(vxpe_toon3d_regression vxpe_toon3d_regression.cpp)
target_link_libraries(vxpe_toon3d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_toon3d_runtime COMMAND vxpe_toon3d_regression)
add_executable(vxpe_toon3d_c_api vxpe_toon3d_c_api.c)
set_target_properties(vxpe_toon3d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_toon3d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_toon3d_c_api COMMAND vxpe_toon3d_c_api)
add_executable(vxpe_raycast3d_regression vxpe_raycast3d_regression.cpp)
target_link_libraries(vxpe_raycast3d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_raycast3d_runtime COMMAND vxpe_raycast3d_regression)
add_executable(vxpe_superscaler_regression vxpe_superscaler_regression.cpp)
target_link_libraries(vxpe_superscaler_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_superscaler_runtime COMMAND vxpe_superscaler_regression)
add_executable(vxpe_actor_sprite_regression vxpe_actor_sprite_regression.cpp)
target_link_libraries(vxpe_actor_sprite_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_actor_sprite_runtime COMMAND vxpe_actor_sprite_regression)
add_executable(vxpe_color_grade_regression vxpe_color_grade_regression.cpp)
target_link_libraries(vxpe_color_grade_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_color_grade_runtime COMMAND vxpe_color_grade_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpgdx_test_runtime PRIVATE -Wall -Wextra)
endif()

add_executable(vxpgdx_vxtm3_regression
    vxpgdx_vxtm3_regression.cpp
)
target_link_libraries(vxpgdx_vxtm3_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpgdx_vxtm3_runtime COMMAND vxpgdx_vxtm3_regression)

add_executable(vxpgdx_ui_arm_regression
    vxpgdx_ui_arm_regression.cpp
)
target_link_libraries(vxpgdx_ui_arm_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpgdx_ui_runtime COMMAND vxpgdx_ui_arm_regression)

add_executable(vxpe_scene25d_regression
    vxpe_scene25d_regression.cpp
)
target_link_libraries(vxpe_scene25d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_scene25d_runtime COMMAND vxpe_scene25d_regression)

add_executable(vxpe_scene25d_c_api vxpe_scene25d_c_api.c)
set_target_properties(vxpe_scene25d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_scene25d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_scene25d_c_api COMMAND vxpe_scene25d_c_api)

add_executable(vxpe_stage2d_regression
    vxpe_stage2d_regression.cpp
)
target_link_libraries(vxpe_stage2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_stage2d_runtime COMMAND vxpe_stage2d_regression)

add_executable(vxpe_artstyle_regression
    vxpe_artstyle_regression.cpp
)
target_link_libraries(vxpe_artstyle_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_artstyle_runtime COMMAND vxpe_artstyle_regression)

add_executable(vxpgdx_strategy_rpg_regression
    vxpgdx_strategy_rpg_regression.cpp
)
target_link_libraries(vxpgdx_strategy_rpg_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpgdx_strategy_rpg_runtime COMMAND vxpgdx_strategy_rpg_regression)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpgdx_vxtm3_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpgdx_ui_arm_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpe_scene25d_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpe_stage2d_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpe_artstyle_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpgdx_strategy_rpg_regression PRIVATE -Wall -Wextra)
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(
    NAME vxpgdx_vxtm3_packer
    COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/test_vxtm3_packer.py"
        "${VXPGDX_PACK_TILED}"
)

add_executable(vxpe_dungeonfx_regression vxpe_dungeonfx_regression.cpp)
target_link_libraries(vxpe_dungeonfx_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_dungeonfx_runtime COMMAND vxpe_dungeonfx_regression)

add_executable(vxpe_pixel_font_regression vxpe_pixel_font_regression.cpp)
target_link_libraries(vxpe_pixel_font_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_pixel_font_runtime COMMAND vxpe_pixel_font_regression)

add_executable(vxpe_scatter_regression vxpe_scatter_regression.cpp)
target_include_directories(vxpe_scatter_regression PRIVATE "${CORE_DIR}/include")
add_test(NAME vxpe_scatter_runtime COMMAND vxpe_scatter_regression)

add_executable(vxpe_soft3d_regression vxpe_soft3d_regression.cpp)
target_link_libraries(vxpe_soft3d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_soft3d_runtime COMMAND vxpe_soft3d_regression)

# action2d core: tilemap + camera + platformer body, and the identity-scale blit
# fast path that makes a 16 px tile affordable on ARMv5TE.
add_executable(vxpe_action2d_regression vxpe_action2d_regression.cpp)
target_link_libraries(vxpe_action2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_action2d_runtime COMMAND vxpe_action2d_regression)
add_executable(vxpe_action2d_c_api vxpe_action2d_c_api.c)
set_target_properties(vxpe_action2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_action2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_action2d_c_api COMMAND vxpe_action2d_c_api)

# Combat layer on top of the bodies: swing windows, i-frames, hit-stop, the
# per-swing hit mask and the projectile pool.
add_executable(vxpe_combat2d_regression vxpe_combat2d_regression.cpp)
target_link_libraries(vxpe_combat2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_combat2d_runtime COMMAND vxpe_combat2d_regression)
add_executable(vxpe_combat2d_c_api vxpe_combat2d_c_api.c)
set_target_properties(vxpe_combat2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_combat2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_combat2d_c_api COMMAND vxpe_combat2d_c_api)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_combat2d_regression PRIVATE -Wall -Wextra)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_action2d_regression PRIVATE -Wall -Wextra)
endif()

# Action-game furniture: named key bindings with edges and auto-repeat, then the
# zero-allocation HUD (plates, gauges with a damage ghost, icon rows, boss plate,
# fog-of-war minimap) drawn straight into the game's RGB565 buffer.
add_executable(vxpe_input2d_regression vxpe_input2d_regression.cpp)
target_link_libraries(vxpe_input2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_input2d_runtime COMMAND vxpe_input2d_regression)
add_executable(vxpe_input2d_c_api vxpe_input2d_c_api.c)
set_target_properties(vxpe_input2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_input2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_input2d_c_api COMMAND vxpe_input2d_c_api)
add_executable(vxpe_hud2d_regression vxpe_hud2d_regression.cpp)
target_link_libraries(vxpe_hud2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_hud2d_runtime COMMAND vxpe_hud2d_regression)
add_executable(vxpe_hud2d_c_api vxpe_hud2d_c_api.c)
set_target_properties(vxpe_hud2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_hud2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_hud2d_c_api COMMAND vxpe_hud2d_c_api)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_input2d_regression PRIVATE -Wall -Wextra)
    target_compile_options(vxpe_hud2d_regression PRIVATE -Wall -Wextra)
endif()

# Sprite-forge bridge. The vendored skills emit transparent PNG frames;
# tools/vxp_import_sprite_forge.py bakes them into the RGB565 + 1-bit-mask
# tables the core draws. The C file reads the committed fixtures back through
# the real blit and animation paths, so an importer change that shifts a mask
# bit, pads an atlas row or drops a per-frame duration fails here rather than
# on a handset. The Python file re-bakes those fixtures byte for byte and drives
# every gate, so the shipped art can never drift from the tool that made it.
add_executable(vxpe_sprite_forge_c_api vxpe_sprite_forge_c_api.c)
set_target_properties(vxpe_sprite_forge_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_include_directories(vxpe_sprite_forge_c_api PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(vxpe_sprite_forge_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_sprite_forge_c_api COMMAND vxpe_sprite_forge_c_api)
add_test(
    NAME vxpe_sprite_forge_importer
    COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/test_sprite_forge_importer.py"
        "${VXPE_SPRITE_FORGE}"
        "${CMAKE_CURRENT_LIST_DIR}"
)

# Opt-in profiler for 2.5D billboard and 3D triangle paths. It intentionally
# stays out of CTest so timing noise never affects the regression suite.
add_executable(vxpe_graphics_benchmark vxpe_graphics_benchmark.cpp)
target_link_libraries(vxpe_graphics_benchmark PRIVATE vxpgdx_test_runtime)

# Pixel-art contact sheet. Out of CTest like the benchmark, because it writes an
# image; reports/harness_pixelart_sheet.py builds and runs it and converts the
# PPM to PNG, and its own assertions still gate it with a non-zero exit.
add_executable(vxpe_pixelart_sheet vxpe_pixelart_sheet.cpp)
target_link_libraries(vxpe_pixelart_sheet PRIVATE vxpgdx_test_runtime)
target_compile_options(vxpe_pixelart_sheet PRIVATE -Wall -Wextra)

# Pixelorama module contact sheet (A-F). Same deal as the pixel-art sheet: out of
# CTest because it writes an image, and reports/harness_pixelorama_sheet.py owns
# the build, the run, the PPM-to-PNG conversion and the invariants in its own log.
add_executable(vxpe_pixelorama_sheet vxpe_pixelorama_sheet.cpp)
target_link_libraries(vxpe_pixelorama_sheet PRIVATE vxpgdx_test_runtime)
target_compile_options(vxpe_pixelorama_sheet PRIVATE -Wall -Wextra)

add_executable(vxpe_posterize2d_regression vxpe_posterize2d_regression.cpp)
target_link_libraries(vxpe_posterize2d_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_posterize2d_runtime COMMAND vxpe_posterize2d_regression)
add_executable(vxpe_posterize2d_c_api vxpe_posterize2d_c_api.c)
set_target_properties(vxpe_posterize2d_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_posterize2d_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_posterize2d_c_api COMMAND vxpe_posterize2d_c_api)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_posterize2d_regression PRIVATE -Wall -Wextra)
endif()

add_executable(vxpe_posterize2d_lab vxpe_posterize2d_lab.cpp)
target_link_libraries(vxpe_posterize2d_lab PRIVATE vxpgdx_test_runtime)

# Integer Q14 trigonometry and 3x3 matrices, the math a no-FPU renderer needs and
# the table three call sites used to hand-roll. The runtime gate re-derives the
# five-term series, measures it against libm, and also rebuilds the rejected
# three-term variant to prove the accuracy bound still bites.
add_executable(vxpe_q14_regression vxpe_q14_regression.cpp)
target_link_libraries(vxpe_q14_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_q14_runtime COMMAND vxpe_q14_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_q14_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_q14_c_api vxpe_q14_c_api.c)
set_target_properties(vxpe_q14_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_q14_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_q14_c_api COMMAND vxpe_q14_c_api)

# Keep-screen-on policy around vm_switch_power_saving_mode. The platform call is
# a recording fake, so the gate pins the event sequence (CREATE, INACTIVE,
# ACTIVE resend, QUIT restore), the one-call-per-change rule and the idle
# release with its input re-arm - including the 32-bit clock wrap.
add_executable(vxpe_power_regression vxpe_power_regression.cpp)
target_link_libraries(vxpe_power_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_power_runtime COMMAND vxpe_power_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_power_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_power_c_api vxpe_power_c_api.c)
set_target_properties(vxpe_power_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_power_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_power_c_api COMMAND vxpe_power_c_api)

# Living-scene readability: water surface + float + rod line, crop growth with
# the one-watering clock, and campfire flame/steam/doneness. The gate checks
# geometry bounds, the 55 s/15 s/47 s watering example and the exact browning
# endpoints, not just that some pixels changed.
add_executable(vxpe_homestead_regression vxpe_homestead_regression.cpp)
target_link_libraries(vxpe_homestead_regression PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_homestead_runtime COMMAND vxpe_homestead_regression)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vxpe_homestead_regression PRIVATE -Wall -Wextra)
endif()
add_executable(vxpe_homestead_c_api vxpe_homestead_c_api.c)
set_target_properties(vxpe_homestead_c_api PROPERTIES C_STANDARD 99 LINKER_LANGUAGE CXX)
target_link_libraries(vxpe_homestead_c_api PRIVATE vxpgdx_test_runtime)
add_test(NAME vxpe_homestead_c_api COMMAND vxpe_homestead_c_api)
