# -----------------------------------------------------------------------------
#
# Desktop Samples
#
# -----------------------------------------------------------------------------

## Add a sample target and setup their properties.
function(add_sample dirname)
  set(SAMPLE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${dirname})
  get_filename_component(target "${dirname}" NAME)

  file(GLOB Source
    ${SAMPLE_PATH}/*.cc
    ${SAMPLE_PATH}/*.h
  )

  # (work for both, but currently only used for desktop target)
  if(ANDROID)
    add_library(${target} MODULE ${Source})
  else()
    add_executable(${target} ${Source})
  endif()

  set_target_output_directory(${target} ${PROJECT_BINARY_DIR})

  set(SAMPLE_SPIRV_DIR
    "${FRAMEWORK_COMPILED_SHADERS_DIR}/samples/${dirname}/"
      # "${SAMPLE_PATH}/shaders/spirv/"
  )

  helpers_setupTarget(
    TARGET
      ${target}
    INCLUDE_DIRECTORIES
      ${SAMPLE_PATH}
    LIBRARIES
      aer::framework
    DEFINITIONS
      SAMPLE_SPIRV_DIR="${SAMPLE_SPIRV_DIR}"
  )

  # Compile shaders dependencies.
  compile_sample_shaders(
    # SHADERS_ROOT_DIRECTORY
      ${SAMPLE_PATH}/shaders
    # SPIRV_ROOT_DIRECTORY
      ${SAMPLE_SPIRV_DIR}
    # OUTPUT_BINARIES
      shaders_bin
      shaders_src
    # EXTRA_INLCUDE_DIRECTORY
    ${FRAMEWORK_SHADERS_DIR}
  )

  set(BuildShaderTarget BuildSampleShaders_${target})
  add_custom_target(${BuildShaderTarget} ALL
    DEPENDS
      ${shaders_bin}
      ${shaders_src}
  )
  add_dependencies(${target} ${BuildShaderTarget})
endfunction(add_sample)

# -----------------------------------------------------------------------------

add_sample(00_hello)
add_sample(01_triangle)
add_sample(02_push_constant)
add_sample(03_descriptor_set)
add_sample(04_texturing)
add_sample(05_stencil_op)
add_sample(06_blend_op)
add_sample(07_compute)
add_sample(08_hdr_envmap)
add_sample(09_post_process)
add_sample(10_material)
add_sample(11_ray_tracing)
add_sample(12_font)
add_sample(13_gaussian_splatting)
add_sample(14_marching_cubes)
add_sample(15_skinning)
add_sample(16_physics)
add_sample(17_ragdoll)

add_sample(_WIP_/debug_test)

# -----------------------------------------------------------------------------