cmake_minimum_required(VERSION 3.16)

project(VulkanEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Vulkan REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_program(GLSLC_EXECUTABLE NAMES glslc)

if(NOT GLSLC_EXECUTABLE)
    message(FATAL_ERROR "glslc was not found. Install the Vulkan SDK or add glslc to PATH.")
endif()

set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(ALL_SPV "")

function(add_glsl SRC OUT)
    set(OUTPATH "${SHADER_OUTPUT_DIR}/${OUT}")
    add_custom_command(
        OUTPUT "${OUTPATH}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SHADER_OUTPUT_DIR}"
        COMMAND "${GLSLC_EXECUTABLE}" --target-env=vulkan1.3
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SRC}" -o "${OUTPATH}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SRC}"
        VERBATIM
    )
    set(ALL_SPV ${ALL_SPV} "${OUTPATH}" PARENT_SCOPE)
endfunction()

add_glsl(shader.vert vert.spv)
add_glsl(shader.frag frag.spv)
add_glsl(particle.vert particle_vert.spv)
add_glsl(particle.frag particle_frag.spv)
add_glsl(clear.comp clear_comp.spv)
add_glsl(count.comp count_comp.spv)
add_glsl(scan.comp scan_comp.spv)
add_glsl(addsums.comp addsums_comp.spv)
add_glsl(scatter.comp scatter_comp.spv)
add_glsl(sortcells.comp sortcells_comp.spv)
add_glsl(physics.comp physics_comp.spv)

add_custom_target(VulkanEngineShaders DEPENDS ${ALL_SPV})

add_executable(VulkanEngine src/main.cpp)
add_dependencies(VulkanEngine VulkanEngineShaders)

target_include_directories(VulkanEngine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(VulkanEngine PRIVATE
    VULKAN_ENGINE_SHADER_DIR="${SHADER_OUTPUT_DIR}"
    VULKAN_ENGINE_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resource files"
)
target_link_libraries(VulkanEngine PRIVATE Vulkan::Vulkan glfw glm::glm)

add_executable(headless_test test/headless_test.cpp)
add_dependencies(headless_test VulkanEngineShaders)
target_include_directories(headless_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(headless_test PRIVATE Vulkan::Vulkan)
