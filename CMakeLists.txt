cmake_minimum_required(VERSION 3.16)
project(nitro_kart CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-variable)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
find_package(Vulkan REQUIRED)
find_package(SDL3 CONFIG REQUIRED)

find_program(GLSLANG_VALIDATOR NAMES glslangValidator REQUIRED)
find_program(NODE_EXECUTABLE NAMES node nodejs REQUIRED)

# ---------------------------------------------------------------------------
# Shader compilation: GLSL -> SPIR-V -> C header
# ---------------------------------------------------------------------------
set(SHADER_DIR ${CMAKE_SOURCE_DIR}/shaders)
set(GEN_DIR ${CMAKE_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN_DIR})

# add_shader_pair(<name>) -> compiles shaders/<name>.vert + <name>.frag,
# generates ${GEN_DIR}/<name>_vert.h and <name>_frag.h with symbols
# <name>_vert_spv / <name>_vert_spv_len etc.
function(add_shader_pair NAME)
  set(V_SRC ${SHADER_DIR}/${NAME}.vert)
  set(F_SRC ${SHADER_DIR}/${NAME}.frag)
  set(V_SPIV ${GEN_DIR}/${NAME}_vert.spv)
  set(F_SPIV ${GEN_DIR}/${NAME}_frag.spv)
  set(V_HDR ${GEN_DIR}/${NAME}_vert.h)
  set(F_HDR ${GEN_DIR}/${NAME}_frag.h)

  add_custom_command(
    OUTPUT ${V_SPIV}
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 ${V_SRC} -o ${V_SPIV}
    DEPENDS ${V_SRC} ${GLSLANG_VALIDATOR}
    COMMENT "Compiling ${NAME}.vert"
  )
  add_custom_command(
    OUTPUT ${F_SPIV}
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 ${F_SRC} -o ${F_SPIV}
    DEPENDS ${F_SRC} ${GLSLANG_VALIDATOR}
    COMMENT "Compiling ${NAME}.frag"
  )
  add_custom_command(
    OUTPUT ${V_HDR}
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs ${V_SPIV} ${NAME}_vert ${V_HDR}
    DEPENDS ${V_SPIV} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs
    COMMENT "Generating ${NAME}_vert.h"
  )
  add_custom_command(
    OUTPUT ${F_HDR}
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs ${F_SPIV} ${NAME}_frag ${F_HDR}
    DEPENDS ${F_SPIV} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs
    COMMENT "Generating ${NAME}_frag.h"
  )
  # Aggregate into one custom target so the headers exist before compiling.
  add_custom_target(shaders_${NAME} DEPENDS ${V_HDR} ${F_HDR})
  set(SHADER_TARGET shaders_${NAME} PARENT_SCOPE)
endfunction()

add_shader_pair(scene)
add_shader_pair(sky)
add_shader_pair(hud)

# ---------------------------------------------------------------------------
# Post-process shaders: one shared fullscreen-triangle vertex shader
# (post.vert) + bright / blur / composite fragment shaders. The bloom chain
# (bright -> blur H -> blur V -> composite) all share post.vert.
# ---------------------------------------------------------------------------
set(POST_V_SRC ${SHADER_DIR}/post.vert)
set(POST_V_SPIV ${GEN_DIR}/post_vert.spv)
set(POST_V_HDR ${GEN_DIR}/post_vert.h)
add_custom_command(
  OUTPUT ${POST_V_SPIV}
  COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 ${POST_V_SRC} -o ${POST_V_SPIV}
  DEPENDS ${POST_V_SRC} ${GLSLANG_VALIDATOR}
  COMMENT "Compiling post.vert"
)
add_custom_command(
  OUTPUT ${POST_V_HDR}
  COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs ${POST_V_SPIV} post_vert ${POST_V_HDR}
  DEPENDS ${POST_V_SPIV} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs
  COMMENT "Generating post_vert.h"
)
set(POST_HDRS ${POST_V_HDR})
foreach(POST_F bright blur composite ssao)
  set(F_SRC ${SHADER_DIR}/${POST_F}.frag)
  set(F_SPIV ${GEN_DIR}/${POST_F}_frag.spv)
  set(F_HDR ${GEN_DIR}/${POST_F}_frag.h)
  add_custom_command(
    OUTPUT ${F_SPIV}
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 ${F_SRC} -o ${F_SPIV}
    DEPENDS ${F_SRC} ${GLSLANG_VALIDATOR}
    COMMENT "Compiling ${POST_F}.frag"
  )
  add_custom_command(
    OUTPUT ${F_HDR}
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs ${F_SPIV} ${POST_F}_frag ${F_HDR}
    DEPENDS ${F_SPIV} ${CMAKE_SOURCE_DIR}/tools/spv2h.cjs
    COMMENT "Generating ${POST_F}_frag.h"
  )
  list(APPEND POST_HDRS ${F_HDR})
endforeach()
add_custom_target(shaders_post DEPENDS ${POST_HDRS})

# ---------------------------------------------------------------------------
# Embedded models: OBJ(+MTL) -> C header via tools/obj2h.cjs
# All assets are CC0 — sources and licenses in assets/README.md.
# add_model(<name> <asset-relative.obj> [extra obj2h flags...])
# ---------------------------------------------------------------------------
set(ASSET_DIR ${CMAKE_SOURCE_DIR}/assets)
function(add_model NAME OBJ)
  set(OBJ_SRC ${ASSET_DIR}/${OBJ})
  set(HDR ${GEN_DIR}/${NAME}.h)
  add_custom_command(
    OUTPUT ${HDR}
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/obj2h.cjs
            ${OBJ_SRC} ${HDR} ${NAME} ${ARGN}
    DEPENDS ${OBJ_SRC} ${CMAKE_SOURCE_DIR}/tools/obj2h.cjs
    COMMENT "Generating ${NAME}.h"
  )
  add_custom_target(models_${NAME} DEPENDS ${HDR})
endfunction()

# Kart: 0.55 scale, wheels anchored at y=0 (lift = 0.31 * 0.55).
add_model(kart_model kart/kart.obj --scale 0.55 --lift 0.1705)
# Trees: model base sits at y=-0.5 (root flare) -> lift to ground level.
add_model(tree_model_1 nature/Tree_01.obj --lift 0.5)
add_model(tree_model_2 nature/Tree_02.obj --lift 0.5)
# Rocks / grass / plants: bases already at y=0.
add_model(rock_model_1 nature/Rock_1_01.obj)
add_model(rock_model_3 nature/Rock_3_01.obj)
add_model(tallrock_model nature/Tall_Rock_1_01.obj)
add_model(grass_model nature/Grass_01.obj)
add_model(plant_model_2 nature/Plant_2_01.obj)
add_model(plant_model_3 nature/Plant_3_01.obj)

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
add_executable(nitro-kart
  src/main.cpp
  src/engine/vulkan_context.cpp
  src/engine/renderer.cpp
  src/engine/mesh.cpp
  src/engine/font.cpp
  src/engine/audio.cpp
  src/game/track.cpp
  src/game/kart.cpp
  src/game/ai.cpp
  src/game/race.cpp
  src/game/game.cpp
)

target_include_directories(nitro-kart PRIVATE
  ${CMAKE_SOURCE_DIR}/src
  ${GEN_DIR}
)

add_dependencies(nitro-kart
  shaders_scene shaders_sky shaders_hud shaders_post
  models_kart_model models_tree_model_1 models_tree_model_2
  models_rock_model_1 models_rock_model_3 models_tallrock_model
  models_grass_model models_plant_model_2 models_plant_model_3)

target_link_libraries(nitro-kart PRIVATE
  Vulkan::Vulkan
  SDL3::SDL3
)

# ---------------------------------------------------------------------------
# Install (optional)
# ---------------------------------------------------------------------------
install(TARGETS nitro-kart RUNTIME DESTINATION bin)