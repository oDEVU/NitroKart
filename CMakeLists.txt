cmake_minimum_required(VERSION 3.16)
project(nitro_kart CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-variable)
add_compile_options($<$<CONFIG:Debug>:-O0 -g>)
add_compile_options($<$<CONFIG:RelWithDebInfo>:-O2 -g>)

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
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 -O ${V_SRC} -o ${V_SPIV}
    DEPENDS ${V_SRC} ${GLSLANG_VALIDATOR}
    COMMENT "Compiling ${NAME}.vert"
  )
  add_custom_command(
    OUTPUT ${F_SPIV}
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 -O ${F_SRC} -o ${F_SPIV}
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

add_dependencies(nitro-kart shaders_scene shaders_sky shaders_hud)

target_link_libraries(nitro-kart PRIVATE
  Vulkan::Vulkan
  SDL3::SDL3
)

# ---------------------------------------------------------------------------
# Install (optional)
# ---------------------------------------------------------------------------
install(TARGETS nitro-kart RUNTIME DESTINATION bin)