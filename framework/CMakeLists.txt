# -----------------------------------------------------------------------------
#
# Framework
#
# -----------------------------------------------------------------------------
#
# The framework is split in modules (aer/<module>/), each one built as an OBJECT
# library, and the objects of all modules are archived together in a single
# static library (`aer` / `aer::framework`), so consumers still link one target.
#
# Module dependencies (a module only depends on the ones listed on its right) :
#
#   core
#   gpu        -> core
#   platform   -> core gpu
#   assets     -> core platform
#   extensions -> core platform assets
#   world      -> core assets
#   renderer   -> core gpu platform assets world
#   app        -> core gpu platform assets world renderer
#
# CMake rejects cycles between OBJECT libraries, so this graph is enforced.
# `app` owns the top level files (application, asset_manager, ...).
#
# -----------------------------------------------------------------------------

set(target aer)

if(ANDROID)
  # We add a suffix to avoid collision with the Desktop build.
  # This require to be also set in the framework build.gradle.
  set(target ${target}_android)
endif()

option(AER_FRAMEWORK_PCH "Use precompiled headers to build the framework modules" ON)

# -----------------------------------------------------------------------------
# Paths.
# -----------------------------------------------------------------------------

# The framework spirv directory is also used by the Android gradle build to
# migrate them to samples APK assets directory, so we need a distinct subdir for
# them not to be in conflict with others assets (shaders or otherwhise).
set(FRAMEWORK_SPIRV_ASSETS_SUBDIR framework_shaders)
set(FRAMEWORK_COMPILED_SHADERS_DIR
  ${FRAMEWORK_COMPILED_SHADERS_DIR}/${FRAMEWORK_SPIRV_ASSETS_SUBDIR}
)

# -----------------------------------------------------------------------------
# Third Parties Dependencies (FetchContent).
# -----------------------------------------------------------------------------

# --- Declarations ------------------------------------------------------------

# OpenXR calls find_package(Sanitizers): make its Find module reachable first.
aer_declare(sanitizers              arsenm/sanitizers-cmake     bcb1fc68616e9645ca5acea2992412606373ab04  SOURCE_ONLY)
if(USE_FETCH_CONTENT)
  FetchContent_MakeAvailable(sanitizers)
endif()
list(APPEND CMAKE_MODULE_PATH "${sanitizers_SOURCE_DIR}/cmake")

set(VULKAN_SDK_TAG vulkan-sdk-1.4.321.0)
aer_declare(VulkanHeaders           KhronosGroup/Vulkan-Headers             ${VULKAN_SDK_TAG})
aer_declare(VulkanUtilityLibraries  KhronosGroup/Vulkan-Utility-Libraries   ${VULKAN_SDK_TAG}             SOURCE_ONLY)
aer_declare(volk                    zeux/volk                               ${VULKAN_SDK_TAG})

aer_declare(VulkanMemoryAllocator   GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator  v3.2.0)
aer_declare(OpenXR                  KhronosGroup/OpenXR-SDK     release-1.1.52)
aer_declare(fmt                     fmtlib/fmt                  12.0.0)
aer_declare(entt                    skypjack/entt               v3.16.0)
aer_declare(cgltf                   jkuhlmann/cgltf             v1.15                                     SOURCE_ONLY)
aer_declare(imgui                   ocornut/imgui               v1.92.3-docking                           SOURCE_ONLY)
aer_declare(linalg                  sgorsten/linalg             v2.2                                      SOURCE_ONLY)
aer_declare(earcut                  mapbox/earcut.hpp           v2.2.4                                    SOURCE_ONLY)
aer_declare(utfcpp                  nemtrif/utfcpp              v4.0.8                                    SOURCE_ONLY)
aer_declare(mikktspace              mmikk/MikkTSpace            3e895b49d05ea07e4c2133156cfa94369e19e409  SOURCE_ONLY)
aer_declare(miniply                 vilya/miniply               1a235c70390fadf789695c9ccbf285ae712416b3  SOURCE_ONLY)

# meshoptimizer: only the decoders are used (EXT_meshopt_compression).
set(MESHOPT_BUILD_DEMO          OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_GLTFPACK      OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_SHARED_LIBS   OFF CACHE BOOL "" FORCE)
set(MESHOPT_INSTALL             OFF CACHE BOOL "" FORCE)
aer_declare(meshoptimizer           zeux/meshoptimizer          v1.3)

# msdfgen: core only (no FreeType/Skia/PNG/SVG, no standalone executable).
set(MSDFGEN_CORE_ONLY           ON  CACHE BOOL "" FORCE)
set(MSDFGEN_BUILD_STANDALONE    OFF CACHE BOOL "" FORCE)
set(MSDFGEN_USE_VCPKG           OFF CACHE BOOL "" FORCE)
set(MSDFGEN_USE_SKIA            OFF CACHE BOOL "" FORCE)
set(MSDFGEN_DISABLE_SVG         ON  CACHE BOOL "" FORCE)
set(MSDFGEN_DISABLE_PNG         ON  CACHE BOOL "" FORCE)
set(MSDFGEN_INSTALL             OFF CACHE BOOL "" FORCE)
aer_declare(msdfgen                 Chlumsky/msdfgen            v1.13)

# Jolt Physics (v5.7.0)
#  disable compute backends (used for hair), no warnings-as-errors,
set(JPH_USE_VK                      OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12                    OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL                     OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE             OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS             OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED                ON  CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION    OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL                  OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM            OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS          OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE   OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DISTRIBUTION        OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ${AER_WORLD_PHYSICS_DEBUG_DRAW} CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DISTRIBUTION      ${AER_WORLD_PHYSICS_DEBUG_DRAW} CACHE BOOL "" FORCE)
aer_declare(JoltPhysics             jrouwe/JoltPhysics          v5.7.0  SUBDIR Build)

set(AER_DEPENDENCIES
  VulkanHeaders
  VulkanUtilityLibraries
  volk
  VulkanMemoryAllocator
  OpenXR
  fmt
  entt
  cgltf
  meshoptimizer
  linalg
  earcut
  utfcpp
  imgui
  mikktspace
  miniply
  msdfgen
  JoltPhysics
)

# GLFW (desktop only).
if(NOT ANDROID)
  set(GLFW_BUILD_DOCS             OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES         OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS            OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_WAYLAND          OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL                OFF CACHE BOOL "" FORCE)
  aer_declare(glfw                    glfw/glfw                   3.4)
  list(APPEND AER_DEPENDENCIES glfw)
endif()

# --- Fetch -------------------------------------------------------------------

if(USE_FETCH_CONTENT)
  FetchContent_MakeAvailable(${AER_DEPENDENCIES})
endif()

# --- Targets for the dependencies we only use as sources ---------------------

# Jolt in Debug is unusable unoptimised (and huge): keep its asserts, not its -O0.
# (GCC/Clang only, MSVC's /O2 conflicts with Debug's /RTC1.)
if(AER_JOLT_OPTIMIZE_DEBUG AND TARGET Jolt AND (USE_GCC OR USE_CLANG))
  target_compile_options(Jolt PRIVATE
    "$<$<CONFIG:Debug>:-O2>"
    "$<$<CONFIG:Debug>:-g1>"
  )
endif()

# Vulkan headers are deliberately NOT marked SYSTEM: the pinned headers must stay
# ahead of any Vulkan SDK found on the include path (-I always beats -isystem),
# otherwise SDK and pinned headers get mixed (version mismatch errors).
aer_header_only(aer_vk_utility NO_SYSTEM INCLUDE_DIRS
  "${vulkanutilitylibraries_SOURCE_DIR}/include"
)

get_target_property(vk_headers_real Vulkan::Headers ALIASED_TARGET)
if(NOT vk_headers_real)
  set(vk_headers_real Vulkan::Headers)
endif()
set_target_properties(${vk_headers_real} PROPERTIES SYSTEM FALSE)

# volk needs the Vulkan headers (vk_platform.h, notably on Windows).
target_link_libraries(volk PUBLIC Vulkan::Headers)

aer_header_only(aer_cgltf  INCLUDE_DIRS ${cgltf_SOURCE_DIR})
aer_header_only(aer_linalg INCLUDE_DIRS ${linalg_SOURCE_DIR})
aer_header_only(aer_earcut INCLUDE_DIRS ${earcut_SOURCE_DIR}/include)
aer_header_only(aer_utfcpp INCLUDE_DIRS ${utfcpp_SOURCE_DIR}/source)

# Disable all warnings for the OpenXR loader target.
if(TARGET openxr_loader)
  target_compile_options(openxr_loader PRIVATE -w)
endif()

# -----------------------------------------------------------------------------
# Single file download.
# -----------------------------------------------------------------------------

set(STB_COMMIT 2c980bb59875b0d32144a71867fbdebb2f77cd20)

foreach(stb_lib truetype image image_write)
  download_file(
    ${PROJECT_THIRD_PARTY_DIR}/stb
    https://raw.githubusercontent.com/nothings/stb/${STB_COMMIT}/stb_${stb_lib}.h
  )
endforeach()

download_file(
  ${PROJECT_THIRD_PARTY_DIR}/lina
  https://raw.githubusercontent.com/tcoppex/lina/refs/heads/main/lina.h
)

# -----------------------------------------------------------------------------
# Platform specifics.
# -----------------------------------------------------------------------------

if(ANDROID)
  find_library(ANDROID_LIBRARY     NAMES android)
  find_library(ANDROID_LOG_LIBRARY NAMES log)

  list(APPEND PlatformLibs
    ${ANDROID_LIBRARY}
    ${ANDROID_LOG_LIBRARY}
  )

  # Properly add the Native App Glue dependencies to its consuming target.
  function(helpers_addNativeAppGlue consumer)
    find_path(ANDROID_NATIVE_APP_GLUE_PATH android_native_app_glue.h
      PATHS "${ANDROID_NDK}/sources/android/native_app_glue"
    )
    # [OBJECT] Android Native App Glue.
    if(NOT TARGET android_native_app_glue)
      add_library(android_native_app_glue
        OBJECT
          "${ANDROID_NATIVE_APP_GLUE_PATH}/android_native_app_glue.c"
      )
      target_include_directories(android_native_app_glue
        PUBLIC
          "${ANDROID_NATIVE_APP_GLUE_PATH}"
      )
      target_compile_options(android_native_app_glue
        PRIVATE
          -Wno-unused-parameter
      )
    endif()
    target_include_directories(${consumer} PUBLIC ${ANDROID_NATIVE_APP_GLUE_PATH})
    target_link_libraries(${consumer} PUBLIC $<TARGET_OBJECTS:android_native_app_glue>)
  endfunction()

  # (The glue is attached to the final library target, once it is created.)
  # (we might prefer to link the native app to the sample in the future)

  # (Alternatively just uncomment the following line.)
  # set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

  set(IMGUI_WM_BACKEND android)
  set(IMGUI_WM_LIBRARY ${ANDROID_LIBRARY})

  set(AER_PLATFORM_IMPL         android)
  set(AER_PLATFORM_IMPL_OTHER   desktop)
else()
  # glfw exports its own include directory.
  list(APPEND PlatformLibs glfw)

  set(IMGUI_WM_BACKEND glfw)
  set(IMGUI_WM_LIBRARY glfw)

  set(AER_PLATFORM_IMPL         desktop)
  set(AER_PLATFORM_IMPL_OTHER   android)
endif()

if(OS_LINUX)
  # Required to build imgui_glfw_impl.
  find_package(X11 REQUIRED)
endif()

# -----------------------------------------------------------------------------
# Embedded third parties libraries.
# -----------------------------------------------------------------------------

# miniply (.ply loader)
add_library(aer_miniply STATIC ${miniply_SOURCE_DIR}/miniply.cpp)
target_include_directories(aer_miniply SYSTEM PUBLIC ${miniply_SOURCE_DIR})
if(OS_LINUX)
  target_compile_options(aer_miniply PRIVATE -Wno-shadow)
endif()

# MikkTSpace (build as Static Lib).
add_library(mikktspace STATIC
  ${mikktspace_SOURCE_DIR}/mikktspace.c
  ${mikktspace_SOURCE_DIR}/mikktspace.h
)
target_include_directories(mikktspace SYSTEM PUBLIC ${mikktspace_SOURCE_DIR})

# ImGui Docking.
if(TRUE)
  set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui.h
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.h
    ${imgui_SOURCE_DIR}/backends/imgui_impl_${IMGUI_WM_BACKEND}.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_${IMGUI_WM_BACKEND}.h
    # ${imgui_SOURCE_DIR}/imgui_demo.cpp ##
  )
  source_group("Imgui" FILES ${IMGUI_SOURCES})

  add_library(aer_imgui STATIC ${IMGUI_SOURCES})
  target_include_directories(aer_imgui
    SYSTEM PUBLIC
      ${imgui_SOURCE_DIR}
      ${imgui_SOURCE_DIR}/backends
  )
  target_compile_definitions(aer_imgui
    PUBLIC
      IMGUI_IMPL_VULKAN_USE_VOLK
  )
  target_link_libraries(aer_imgui
    PUBLIC
      volk
      Vulkan::Headers
    PRIVATE
      ${IMGUI_WM_LIBRARY}
  )
  if(OS_LINUX)
    target_compile_options(aer_imgui PRIVATE -Wno-null-dereference)
  endif()
endif()

# -----------------------------------------------------------------------------
# Compile Framework shaders.
# -----------------------------------------------------------------------------

# (Declared before the modules, which depends on the shaders to be built.)

compile_shaders(
  ${FRAMEWORK_SHADERS_DIR}
  ${FRAMEWORK_COMPILED_SHADERS_DIR}
  shaders_bin
  shaders_src
  ${FRAMEWORK_SHADERS_DIR}
)
add_custom_target(
  BuildFrameworkShaders ALL
  DEPENDS
    ${shaders_bin}
    ${shaders_src}
)

# -----------------------------------------------------------------------------
# Shared usage requirements.
# -----------------------------------------------------------------------------

set(PublicLibs
  ${PlatformLibs}
  OpenXR::headers
  Vulkan::Headers
  volk
  VulkanMemoryAllocator
  fmt::fmt
  EnTT::EnTT
  aer_vk_utility
  aer_linalg
  aer_utfcpp
  aer_imgui
  aer_miniply
)

# Libraries only needed to link the final library (each module also links the
# subset of them it actually includes).
set(PrivateLibs
  OpenXR::openxr_loader
  mikktspace
  aer_cgltf
  meshoptimizer
  aer_earcut
  msdfgen::msdfgen-core
  Jolt::Jolt
)
if(NOT WIN32)
  list(APPEND PrivateLibs m)
endif()
if(OS_LINUX)
  list(APPEND PrivateLibs X11::X11)
endif()

## Public interface

add_library(aer_framework_public INTERFACE)

target_link_libraries(aer_framework_public
  INTERFACE
    ${PublicLibs}
)

target_include_directories(aer_framework_public
  INTERFACE
    ${FRAMEWORK_INCLUDE_DIR}
    ${PROJECT_THIRD_PARTY_DIR}
)

target_compile_definitions(aer_framework_public
  INTERFACE
    ${CustomDefinitions}
    # Define VK_NO_PROTOTYPES to avoid including Vulkan prototypes.
    # This is necessary because we are using volk to load Vulkan functions.
    VK_NO_PROTOTYPES=1
    # OpenXR
    USE_OPENXR=1
    XR_USE_GRAPHICS_API_VULKAN=1
)

if(ANDROID)
  # (also required by the modules which are not linked to the glue target)
  find_path(ANDROID_NATIVE_APP_GLUE_PATH android_native_app_glue.h
    PATHS "${ANDROID_NDK}/sources/android/native_app_glue"
  )
  target_include_directories(aer_framework_public
    INTERFACE
      ${ANDROID_NATIVE_APP_GLUE_PATH}
  )
  target_compile_definitions(aer_framework_public
    INTERFACE
      ASSETS_DIR=""
      FRAMEWORK_COMPILED_SHADERS_DIR="${FRAMEWORK_SPIRV_ASSETS_SUBDIR}/"
      VK_USE_PLATFORM_ANDROID_KHR=1
      XR_USE_PLATFORM_ANDROID=1
      ANDROID_NDK=1
  )
else()
  target_compile_definitions(aer_framework_public
    INTERFACE
      ASSETS_DIR="${PROJECT_ASSETS_DIR}/"
      FRAMEWORK_COMPILED_SHADERS_DIR="${FRAMEWORK_COMPILED_SHADERS_DIR}/"
  )
endif()

## Private interface

add_library(aer_framework_private INTERFACE)

target_link_libraries(aer_framework_private INTERFACE Jolt::Jolt)

target_include_directories(aer_framework_private
  INTERFACE
    ${FRAMEWORK_SHADERS_DIR}
)

target_compile_options(aer_framework_private
  INTERFACE
    "${CXX_FLAGS}"
    "$<$<CONFIG:Debug>:${CXX_FLAGS_DEBUG}>"
    "$<$<CONFIG:Release>:${CXX_FLAGS_RELEASE}>"
    "$<$<CONFIG:RelWithDebInfo>:${CXX_FLAGS_RELWITHDEBINFO}>"
)

# -----------------------------------------------------------------------------
# Modules.
# -----------------------------------------------------------------------------

# Headers pre-compiled for every module.
set(AER_FRAMEWORK_PCH_HEADERS
  <volk.h>
  <entt/entt.hpp>
  <linalg.h>
  <lina/lina.h>
)

# Collect every *.cc / *.h under the given directories, relative to aer/.
function(aer_glob out)
  set(result "")
  foreach(dir IN LISTS ARGN)
    file(GLOB_RECURSE found CONFIGURE_DEPENDS
      LIST_DIRECTORIES FALSE
      ${FRAMEWORK_SOURCE_DIR}/aer/${dir}/*.cc
      ${FRAMEWORK_SOURCE_DIR}/aer/${dir}/*.h
    )
    list(APPEND result ${found})
  endforeach()
  set(${out} ${result} PARENT_SCOPE)
endfunction()

# Add a framework module, built as an OBJECT library named `${target}_<name>`.
#   SOURCES     : Source files of the module.
#   DEPENDS     : Framework modules it may use (by name, without prefix).
#   LIBS        : Third party libraries it includes (private).
#   DEFINITIONS : Private definitions.
#
# Notes:
#  - Modules only link each other to declare the dependency graph, the final
#    library is built from the `$<TARGET_OBJECTS:>` of every module.
#  - Link dependencies of an OBJECT library are not forwarded to its consumers,
#    which is why the final library re-links ${PrivateLibs} itself.
function(aer_add_module name)
  cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;DEPENDS;LIBS;DEFINITIONS")

  set(module ${target}_${name})

  add_library(${module} OBJECT ${ARG_SOURCES})

  target_link_libraries(${module}
    PRIVATE
      aer_framework_public
      aer_framework_private
      ${ARG_LIBS}
  )

  foreach(dep IN LISTS ARG_DEPENDS)
    target_link_libraries(${module} PRIVATE ${target}_${dep})
  endforeach()

  if(ARG_DEFINITIONS)
    target_compile_definitions(${module} PRIVATE ${ARG_DEFINITIONS})
  endif()

  if(AER_FRAMEWORK_PCH)
    if(name STREQUAL "core")
      target_precompile_headers(${module} PRIVATE ${AER_FRAMEWORK_PCH_HEADERS})
    else()
      target_precompile_headers(${module} REUSE_FROM ${target}_core)
    endif()
  endif()

  add_dependencies(${module} BuildFrameworkShaders)

  set_property(GLOBAL APPEND PROPERTY AER_MODULES ${module})
  set_property(GLOBAL APPEND PROPERTY AER_MODULE_SOURCES ${ARG_SOURCES})
endfunction()

# --- Sources -----------------------------------------------------------------

aer_glob(core_sources         core)
aer_glob(gpu_sources          gpu)
aer_glob(assets_sources       assets)
aer_glob(extensions_sources   extensions)
aer_glob(world_sources        world)
aer_glob(renderer_sources     renderer)
aer_glob(shaders_headers      shaders)

# Platform: common files + the ones of the current platform implementation.
aer_glob(platform_sources platform)
list(FILTER platform_sources EXCLUDE REGEX "/platform/impl/")

aer_glob(platform_impl_sources platform/impl/${AER_PLATFORM_IMPL})
list(APPEND platform_sources ${platform_impl_sources})

# Application level files (aer/*.cc, aer/*.h).
file(GLOB app_sources CONFIGURE_DEPENDS
  LIST_DIRECTORIES FALSE
  ${FRAMEWORK_SOURCE_DIR}/aer/*.cc
  ${FRAMEWORK_SOURCE_DIR}/aer/*.h
)
list(APPEND app_sources ${shaders_headers})

# --- Targets -----------------------------------------------------------------

aer_add_module(core
  SOURCES ${core_sources}
  LIBS    mikktspace aer_earcut
)

aer_add_module(gpu
  SOURCES ${gpu_sources}
  DEPENDS core
)

aer_add_module(platform
  SOURCES ${platform_sources}
  DEPENDS core gpu
  LIBS    OpenXR::openxr_loader
)

aer_add_module(assets
  SOURCES     ${assets_sources}
  DEPENDS     core platform
  LIBS        aer_cgltf meshoptimizer
  DEFINITIONS FRAMEWORK_HAS_DRACO=0
)

aer_add_module(extensions
  SOURCES ${extensions_sources}
  DEPENDS core platform assets
  LIBS    msdfgen::msdfgen-core
)

aer_add_module(world
  SOURCES ${world_sources}
  DEPENDS core assets
  LIBS    Jolt::Jolt
)

aer_add_module(renderer
  SOURCES ${renderer_sources}
  DEPENDS core gpu platform assets world
)

aer_add_module(app
  SOURCES ${app_sources}
  DEPENDS core gpu platform assets world renderer
)

# Check if any framework's sources has been forgotten.
file(GLOB_RECURSE all_sources CONFIGURE_DEPENDS
  LIST_DIRECTORIES FALSE
  ${FRAMEWORK_SOURCE_DIR}/*.cc
  ${FRAMEWORK_SOURCE_DIR}/*.h
)
list(FILTER all_sources EXCLUDE REGEX "/platform/impl/${AER_PLATFORM_IMPL_OTHER}/")
get_property(owned_sources GLOBAL PROPERTY AER_MODULE_SOURCES)
list(REMOVE_ITEM all_sources ${owned_sources})
if(all_sources)
  list(JOIN all_sources "\n  " orphan_sources)
  message(WARNING "[${target}] sources not owned by any module (not built):\n  ${orphan_sources}")
endif()

# -----------------------------------------------------------------------------
# Target library.
# -----------------------------------------------------------------------------

get_property(AER_MODULES GLOBAL PROPERTY AER_MODULES)

set(ModuleObjects "")
foreach(module IN LISTS AER_MODULES)
  list(APPEND ModuleObjects "$<TARGET_OBJECTS:${module}>")
endforeach()

add_library(${target} STATIC ${ModuleObjects})
add_library(aer::framework ALIAS ${target})

set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)

target_link_libraries(${target}
  PUBLIC  aer_framework_public
  PRIVATE ${PrivateLibs}
)

if(ANDROID)
  helpers_addNativeAppGlue(${target})
endif()

add_dependencies(${target} BuildFrameworkShaders)

# -----------------------------------------------------------------------------