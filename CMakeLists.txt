cmake_minimum_required(VERSION 3.28)

# Allow CPM to use deprecated FetchContent_MakePopulate on CMake > 3.30
set(CMAKE_POLICY_DEFAULT_CMP0169 OLD)
if(POLICY CMP0169)
  cmake_policy(SET CMP0169 OLD)
endif()

# -----------------------------------------------------------------------------
# Project.
# -----------------------------------------------------------------------------

set(PROJECT_NAME aer_framework)

project(${PROJECT_NAME}
  VERSION
    1.0
  LANGUAGES
    CXX C
  HOMEPAGE_URL
    "https://github.com/tcoppex/aer"
)

# [wip] FetchContent currently fails on Android build.
option(USE_FETCH_CONTENT              "Fetch dependencies via FetchContent"               OFF)
option(AER_BUILD_SAMPLES              "Build all samples"                                 ON)
option(AER_DOWNLOAD_HEAVY_ASSETS      "Download large assets"                             OFF)
option(AER_WORLD_PHYSICS_DEBUG_DRAW   "Compile Jolt's debug renderer (physics overlay)"   ON)
option(AER_JOLT_OPTIMIZE_DEBUG        "Build Jolt with -O2 -g1 in Debug builds"           ON)

# -----------------------------------------------------------------------------
# Paths.
# -----------------------------------------------------------------------------

set(PROJECT_ROOT_PATH               ${CMAKE_CURRENT_SOURCE_DIR})

set(ANDROID_BUILD_DIR               ${PROJECT_ROOT_PATH}/android)
set(PROJECT_ASSETS_DIR              ${PROJECT_ROOT_PATH}/assets)
set(PROJECT_CMAKE_DIR               ${PROJECT_ROOT_PATH}/cmake)
set(PROJECT_BINARY_DIR              ${PROJECT_ROOT_PATH}/bin)
set(PROJECT_SAMPLES_DIR             ${PROJECT_ROOT_PATH}/samples)
set(PROJECT_THIRD_PARTY_DIR         ${PROJECT_ROOT_PATH}/third_party)
set(PROJECT_TOOLS_DIR               ${PROJECT_ROOT_PATH}/tools)

set(FRAMEWORK_PATH                  ${PROJECT_ROOT_PATH}/framework)
set(FRAMEWORK_SOURCE_DIR            ${FRAMEWORK_PATH}/src)
set(FRAMEWORK_INCLUDE_DIR           ${FRAMEWORK_PATH}/src) #!
set(FRAMEWORK_SHADERS_DIR           ${FRAMEWORK_SOURCE_DIR}/aer/shaders CACHE PATH "") #!
set(FRAMEWORK_COMPILED_SHADERS_DIR  ${PROJECT_BINARY_DIR}/spirv)

if (USE_FETCH_CONTENT)
  set(AER_DEPS_CACHE_DIR      "${PROJECT_THIRD_PARTY_DIR}/.shared_deps" CACHE PATH "Directory for shared FetchContent downloads")
else()
  set(AER_DEPS_CACHE_DIR      "${PROJECT_THIRD_PARTY_DIR}/.cpmlocalcache")
endif()

# -----------------------------------------------------------------------------
# CMake settings.
# -----------------------------------------------------------------------------

# Default CMake behavior.
set(CMAKE_VERBOSE_MAKEFILE          OFF)
set(CMAKE_COLOR_MAKEFILE            ON)
set(CMAKE_DISABLE_IN_SOURCE_BUILD   ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS   ON)
set(CMAKE_DISABLE_SOURCE_CHANGES    OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Default standards with no extensions.
set(CMAKE_C_STANDARD                11)
set(CMAKE_CXX_STANDARD              20)
set(CMAKE_CXX_STANDARD_REQUIRED     ON)
set(CMAKE_CXX_EXTENSIONS            OFF)

# Enable LTO via CMake for Release / RelWithDebInfo:
# set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
# set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)

# -----------------------------------------------------------------------------
# Custom linker
# -----------------------------------------------------------------------------

# Use mold or lld if available.
if(NOT ANDROID)
  find_program(LLD_LINKER lld)
  find_program(MOLD_LINKER mold)
  if(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE AND LLD_LINKER)
    add_link_options("-fuse-ld=lld")
  elseif(MOLD_LINKER)
    add_link_options("-fuse-ld=mold")
  elseif(LLD_LINKER)
    add_link_options("-fuse-ld=lld")
  endif()
endif()

# -----------------------------------------------------------------------------
# Dependencies management
# -----------------------------------------------------------------------------

if(USE_FETCH_CONTENT)

  set(FETCHCONTENT_BASE_DIR "${AER_DEPS_CACHE_DIR}" CACHE PATH "Directory where FetchContent stores dependencies" FORCE)
  set(FETCHCONTENT_QUIET OFF)
  # set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

  include(FetchContent)

else()

  # Set a share cache for CPM if none exist.
  if(NOT DEFINED CPM_SOURCE_CACHE)
    if(DEFINED ENV{CPM_SOURCE_CACHE})
      set(CPM_SOURCE_CACHE "$ENV{CPM_SOURCE_CACHE}")
    else()
      set(CPM_SOURCE_CACHE ${AER_DEPS_CACHE_DIR})
    endif()
    set(CPM_SOURCE_CACHE "${CPM_SOURCE_CACHE}" CACHE PATH "CPM cache location")
  endif()

  # Download CPM.cmake
  set(CPM_DOWNLOAD_VERSION 0.43.2)
  set(CPM_DOWNLOAD_LOCATION "${CPM_SOURCE_CACHE}/cpm/CPM_${CPM_DOWNLOAD_VERSION}.cmake")
  if(NOT (EXISTS ${CPM_DOWNLOAD_LOCATION}))
    message(STATUS "Downloading CPM.cmake...")
    file(DOWNLOAD
      https://github.com/cpm-cmake/CPM.cmake/releases/download/v${CPM_DOWNLOAD_VERSION}/CPM.cmake
      ${CPM_DOWNLOAD_LOCATION}
    )
  endif()

  include(${CPM_DOWNLOAD_LOCATION})

endif()


# Declare a GitHub or archive dependency.
#   SOURCE_ONLY : download only, never add_subdirectory (CPM's DOWNLOAD_ONLY).
#   URL         : one or more archive URLs (tried in order); makes tag optional.
#   URL_HASH    : hash string passed to URL_HASH (e.g., SHA256=...).
# SYSTEM marks the include dirs exported by the dependency's targets as system
# ones (no warnings), EXCLUDE_FROM_ALL builds only what we actually link.
function(aer_declare name repo)
  set(tag "")
  set(parse_args ${ARGN})
  list(LENGTH parse_args argc)
  if(argc GREATER 0)
    list(GET parse_args 0 first_arg)
    if(NOT first_arg MATCHES "^(SOURCE_ONLY|SUBDIR|URL|URL_HASH)$")
      set(tag "${first_arg}")
      list(REMOVE_AT parse_args 0)
    endif()
  endif()

  cmake_parse_arguments(ARG "SOURCE_ONLY" "SUBDIR;URL_HASH" "URL" ${parse_args})
  string(TOLOWER "${name}" lc_name)

  if(ARG_URL)
    if(USE_FETCH_CONTENT)
      set(url_hash_args "")
      if(ARG_URL_HASH)
        set(url_hash_args URL_HASH ${ARG_URL_HASH})
      endif()

      FetchContent_Declare(${name}
        URL                        ${ARG_URL}
        ${url_hash_args}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR              __no_cmake__
        SYSTEM
        EXCLUDE_FROM_ALL
      )
    else()
      set(cpm_url_hash_args "")
      if(ARG_URL_HASH)
        set(cpm_url_hash_args URL_HASH ${ARG_URL_HASH})
      endif()

      CPMAddPackage(
        NAME          ${name}
        URL           ${ARG_URL}
        ${cpm_url_hash_args}
        DOWNLOAD_ONLY YES
        SYSTEM        YES
      )
      set(${lc_name}_SOURCE_DIR ${${name}_SOURCE_DIR} PARENT_SCOPE)
    endif()
    return()
  endif()

  if(USE_FETCH_CONTENT)
    set(extra "")
    if(ARG_SOURCE_ONLY)
      set(extra SOURCE_SUBDIR __no_cmake__)
    elseif(ARG_SUBDIR)
      set(extra SOURCE_SUBDIR ${ARG_SUBDIR})
    endif()

    set(shallow TRUE)
    string(LENGTH "${tag}" tag_len)
    if(tag_len EQUAL 40 AND tag MATCHES "^[0-9a-f]+$")
      set(shallow FALSE)
    endif()

    FetchContent_Declare(${name}
      GIT_REPOSITORY https://github.com/${repo}.git
      GIT_TAG        ${tag}
      GIT_SHALLOW    ${shallow}
      # SOURCE_DIR     "${AER_DEPS_CACHE_DIR}/${lc_name}-src"
      SYSTEM
      EXCLUDE_FROM_ALL
      ${extra}
    )
  else()
    set(cpm_extra "")
    if(ARG_SUBDIR)
      set(cpm_extra SOURCE_SUBDIR ${ARG_SUBDIR})
    endif()

    CPMAddPackage(
      NAME ${name}
      GITHUB_REPOSITORY ${repo}
      GIT_TAG ${tag}
      DOWNLOAD_ONLY ${ARG_SOURCE_ONLY}
      ${cpm_extra}
      SYSTEM YES
    )
    # Match FetchContent lowercase variable.
    set(${lc_name}_SOURCE_DIR ${${name}_SOURCE_DIR} PARENT_SCOPE)
    # set(${name}_SOURCE_DIR ${${name}_SOURCE_DIR} PARENT_SCOPE)
  endif()
endfunction()

# Wrap a header-only dependency in an INTERFACE target.
#   NO_SYSTEM : keep its include dirs as regular (-I) ones.
function(aer_header_only name)
  cmake_parse_arguments(PARSE_ARGV 1 ARG "NO_SYSTEM" "" "INCLUDE_DIRS")
  set(system SYSTEM)
  if(ARG_NO_SYSTEM)
    set(system "")
  endif()
  add_library(${name} INTERFACE)
  target_include_directories(${name} ${system} INTERFACE ${ARG_INCLUDE_DIRS})
endfunction()

# -----------------------------------------------------------------------------
# CMake includes
# -----------------------------------------------------------------------------

list(APPEND CMAKE_MODULE_PATH ${PROJECT_CMAKE_DIR})

# Helpers includes (from nvpro_samples/vk_minimal_latest).
include(CompilerSlangShader)
include(DownloadPackage)

# Find or download the Slang SDK.
if (ANDROID)
  find_package(Slang) # FIXME: not working completely with Android build
else()
  find_package(Slang REQUIRED)
endif()

# Vulkan SDK helpers.
include(VulkanSDK)

# -----------------------------------------------------------------------------
# Custom functions
# -----------------------------------------------------------------------------

function(set_global_output_directory OUTPUT_DIR)
  # Default output directory.
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${OUTPUT_DIR} CACHE PATH "")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${OUTPUT_DIR} CACHE PATH "")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${OUTPUT_DIR} CACHE PATH "")
endfunction()

function(set_target_output_directory target output_dir)
  # Force output directory destination, especially for MSVC (@so7747857).
  foreach(type RUNTIME LIBRARY ARCHIVE)
    set_target_properties(${target} PROPERTIES
      ${type}_OUTPUT_DIRECTORY         ${output_dir}
      ${type}_OUTPUT_DIRECTORY_DEBUG   ${output_dir}
      ${type}_OUTPUT_DIRECTORY_RELEASE ${output_dir}
    )
  endforeach()
endfunction()

function(findLibM)
  # Chuck Atkins @ https://cmake.org/pipermail/cmake/2019-March/069168.html
  include(CheckCSourceCompiles)
  set(LIBM_TEST_SOURCE "#include<math.h>\nint main(){float f = sqrtf(4.0f);}")
  check_c_source_compiles("${LIBM_TEST_SOURCE}" HAVE_MATH)
  if(HAVE_MATH)
    set(LIBM_LIBRARIES)
  else()
    set(CMAKE_REQUIRED_LIBRARIES m)
    check_c_source_compiles("${LIBM_TEST_SOURCE}" HAVE_LIBM_MATH)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(NOT HAVE_LIBM_MATH)
      message(FATAL_ERROR "Unable to use C math library functions.")
    endif()
    set(LIBM_LIBRARIES m)
  endif()
endfunction(findLibM)


function(download_file dst_dir url)
  file(MAKE_DIRECTORY ${dst_dir})
  get_filename_component(filename ${url} NAME)
  set(dest "${dst_dir}/${filename}")
  if(NOT EXISTS ${dest})
    message(STATUS "Downloading ${filename}...")
    file(DOWNLOAD
      ${url}
      ${dest}
      SHOW_PROGRESS
      STATUS status
      LOG log
    )
    list(GET status 0 status_code)
    if(NOT status_code EQUAL 0)
      message(FATAL_ERROR "Failed to download ${url}: ${log}")
    endif()
  else()
    message(STATUS "${filename} already exists, skipping download")
  endif()
endfunction()


# -----------------------------------------------------------------------------
# Custom macros
# -----------------------------------------------------------------------------

## {MACRO} Setup the default parameters for a target.
##   @TARGET        : Unique name referencing the library as dependency.
##   @INCLUDE_DIRS  : List of path for include files.
##   @LIBRARIES     : List of libraries to link against.
##   @DEFINITIONS   : List of definitions.
macro(helpers_setupTarget)
  set(oneValueArgs TARGET)
  set(multiValueArgs INCLUDE_DIRECTORIES LIBRARIES DEFINITIONS)
  cmake_parse_arguments(ARG "" "${oneValueArgs}" "${multiValueArgs}" "${ARGN}")
  target_compile_options(${ARG_TARGET}
    PRIVATE
      "${CXX_FLAGS}"
      "$<$<CONFIG:Debug>:${CXX_FLAGS_DEBUG}>"
      "$<$<CONFIG:Release>:${CXX_FLAGS_RELEASE}>"
      "$<$<CONFIG:DebugWithRelInfo>:${CXX_FLAGS_RELWITHDEBINFO}>"
  )
  target_include_directories(${ARG_TARGET} PRIVATE "${ARG_INCLUDE_DIRECTORIES}")
  target_link_libraries(${ARG_TARGET} PRIVATE "${ARG_LIBRARIES}")
  target_compile_definitions(${ARG_TARGET} PRIVATE "${ARG_DEFINITIONS}")
  set_target_properties(${ARG_TARGET} PROPERTIES LINK_FLAGS "${CXX_LINK_FLAGS}")
endmacro()

# -----------------------------------------------------------------------------
# Internal configuration attributes.
# -----------------------------------------------------------------------------

# Detects if the build is flagged for full debug mode.
if(CMAKE_BUILD_TYPE MATCHES "Debug")
  set(DEBUG TRUE)
  message(STATUS "DEBUG build.")
else()
  set(DEBUG FALSE)
endif()

# Detects the build platform.
if(UNIX AND NOT APPLE AND NOT ANDROID AND NOT WEBGL)
  set(OS_NAME "Linux")
  set(OS_LINUX TRUE)
elseif(WIN32)
  set(OS_NAME "Windows")
  set(OS_WIN32 TRUE)
elseif(ANDROID)
  set(OS_NAME "Android")
  set(OS_ANDROID TRUE)
else()
  message(WARNING "The \"${CMAKE_SYSTEM_NAME}\" platform is not supported.")
endif()

message(STATUS "Configured for system \"${OS_NAME}\".")

# Customize based on platform.
if(ANDROID)
  if (${ANDROID_PLATFORM_LEVEL} LESS 29)
    message(FATAL_ERROR "Android is not supported before API level 29.")
  endif()

  # Capture renamed definitions.
  if(NOT DEFINED ANDROID_ABI)
    set(ANDROID_ABI ${CMAKE_ANDROID_ARCH_ABI})
  endif()
  if(NOT DEFINED ANDROID_NDK)
    set(ANDROID_NDK ${CMAKE_ANDROID_NDK})
  endif()

  # Setup clang tidy.
  if(DEBUG)
    # message(STATUS "clang-tidy enabled.")
    # set(CLANG_TIDY_PATH
    #   "${ANDROID_TOOLCHAIN_ROOT}/bin/clang-tidy${ANDROID_TOOLCHAIN_SUFFIX}"
    # )
    # set(CMAKE_CXX_CLANG_TIDY ${CLANG_TIDY_PATH} "-checks=android-*")
  endif()
else()
  # On Desktop we force all outputs to the binary directory.
  set_global_output_directory(${PROJECT_BINARY_DIR})
endif()

# Detects the current compiler.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  set(USE_GCC TRUE)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "(Apple)?[Cc]lang")
  set(USE_CLANG TRUE)
elseif(MSVC)
  set(USE_MSVC TRUE)
else()
  message(WARNING "The \"${CMAKE_CXX_COMPILER_ID}\" compiler is not officially supported.")
endif()

# -----------------------------------------------------------------------------
# Generic compiler settings.
# -----------------------------------------------------------------------------

set(_IS_X86 FALSE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i[3-6]86)$")
  set(_IS_X86 TRUE)
endif()

if(USE_GCC OR USE_CLANG)
  # Warnings
  list(APPEND CXX_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wnon-virtual-dtor
    -Woverloaded-virtual
    -Wmisleading-indentation
    -Wduplicated-cond
    -Wcast-align
    -Wlogical-op
    # -Wnull-dereference
    -Wdisabled-optimization
    -Wvector-operation-performance
    -Wformat=2 -Wformat-truncation -Wformat-overflow
    -Wno-unknown-pragmas
    -Wno-unused-function
    -Wno-unused-parameter
    -Wno-missing-field-initializers
    -Wno-invalid-offsetof
  )

  if(USE_CLANG)
    list(APPEND CXX_FLAGS
      -Wno-unknown-warning-option
      -Wno-nullability-extension
      -Wno-unused-lambda-capture
      -Wno-missing-braces
    )
  endif()

  # Global section & visibility flags so external targets also benefit
  add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:-ffunction-sections>
    $<$<COMPILE_LANGUAGE:CXX>:-fdata-sections>
    $<$<COMPILE_LANGUAGE:CXX>:-fvisibility=hidden>
    $<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>
  )

  list(APPEND CXX_FLAGS
    -fdiagnostics-color=always
    -fno-common
    # -funroll-loops
    # -fno-strict-aliasing
    # -fno-builtin-memcmp
    # -fno-exceptions
    # -ftree-loop-distribution
  )

  set(_SIMD_FLAGS "")
  if(_IS_X86)
    set(_SIMD_FLAGS -msse4.1)
  endif()

  list(APPEND CXX_FLAGS_DEBUG          -O0 -g3)
  list(APPEND CXX_FLAGS_RELEASE        -O2 ${_SIMD_FLAGS})
  list(APPEND CXX_FLAGS_RELWITHDEBINFO -O2 ${_SIMD_FLAGS} -g1)

  add_link_options(
    -Wl,--build-id
    -Wl,--gc-sections
    $<$<CONFIG:Release>:-Wl,-s>
  )
  if(LLD_LINKER)
    # add_link_options(-Wl,--icf=safe)
  endif()

elseif(USE_MSVC)
  add_link_options(/IGNORE:4099)
  add_compile_options(
    $<$<CONFIG:Release>:/Gy>
    $<$<CONFIG:Release>:/GL>
  )
  add_link_options(
    $<$<CONFIG:Release>:/OPT:REF>
    $<$<CONFIG:Release>:/OPT:ICF>
    $<$<CONFIG:Release>:/LTCG>
  )

  list(APPEND CXX_FLAGS
    # /permissive-
    # /GR-         # disable RTTI
    # /EHsc-       # no exception
    # /W4           # Warning level 4 (strict warnings, less noisy than /Wall)
    /MP           # build with multiple process.
    /w14640       # Warn about thread-unsafe static member initialization
    /w14928       # Warn about illegal copy-initialization
    /w14265       # class has virtual functions but non-virtual destructor
    /w14555       # Warn about expressions with no effect/side-effect
    /wd4100       # Disable: "unused parameter" warnings
    /utf-8
  )
  list(APPEND CXX_FLAGS_DEBUG           /Z7)
  list(APPEND CXX_FLAGS_RELEASE         /Ox /INCREMENTAL:NO /DEBUG:NONE /DNDEBUG)
  # list(APPEND CXX_FLAGS_RELWITHDEBINFO  ${CXX_FLAGS_RELEASE} /Ox /Zi)

  list(APPEND CustomDefinitions
    # _HAS_EXCEPTIONS=0
    NOMINMAX
    WIN32
    _WINDOWS
    _CRT_SECURE_NO_WARNINGS
    _USE_MATH_DEFINES=1
    VC_EXTRALEAN
    WIN32_LEAN_AND_MEAN
  )
endif()

# Transform linker flags from a list to a string.
foreach(flag ${CustomLinkFlags})
  set(CXX_LINK_FLAGS "${CXX_LINK_FLAGS} ${flag}")
endforeach()

# -----------------------------------------------------------------------------

add_subdirectory(${PROJECT_ASSETS_DIR})

add_subdirectory(${FRAMEWORK_PATH})

if(AER_BUILD_SAMPLES)
  add_subdirectory(${PROJECT_SAMPLES_DIR})
endif()

# -----------------------------------------------------------------------------
