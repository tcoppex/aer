# FindSlang.cmake
#
# Locates or downloads the Slang SDK.
#
# Sets the following variables:
# Slang_VERSION: The version of Slang.
# Slang_ROOT: Path to the Slang SDK root directory.
# Slang_INCLUDE_DIR: Directory that includes slang.h.
# Slang_SLANGC_EXECUTABLE: Path to the Slang compiler.
# Slang_SLANGD_EXECUTABLE: Path to the Slang language server.
# Slang_LIBRARY: Linker library.
# Slang_DLL: Shared library.
#
# Creates imported libraries: `Slang`, `SlangGlslModule`, and `SlangGlslang`.

# Slang version. Keep aligned with BUILD.md as a single source of truth.
set(Slang_VERSION "2026.24" CACHE STRING "Slang version")

# F1: Override path via Slang_ROOT (CMake variable/cache or environment) if slangc exists.
set(_slang_override_root "")
if(DEFINED Slang_ROOT AND NOT "${Slang_ROOT}" STREQUAL "")
  set(_slang_override_root "${Slang_ROOT}")
elseif(DEFINED ENV{Slang_ROOT} AND NOT "$ENV{Slang_ROOT}" STREQUAL "")
  set(_slang_override_root "$ENV{Slang_ROOT}")
endif()

set(_slang_has_override FALSE)
if(NOT "${_slang_override_root}" STREQUAL "")
  file(TO_CMAKE_PATH "${_slang_override_root}" _slang_override_root)
  set(_slangc_candidate "${_slang_override_root}/bin/slangc")
  if(CMAKE_HOST_WIN32)
    list(APPEND _slangc_candidate "${_slang_override_root}/bin/slangc.exe")
  endif()
  foreach(_exe IN LISTS _slangc_candidate)
    if(EXISTS "${_exe}" AND NOT IS_DIRECTORY "${_exe}")
      set(_slang_has_override TRUE)
      break()
    endif()
  endforeach()
endif()

if(_slang_has_override)
  set(Slang_SOURCE_DIR "${_slang_override_root}")
else()
  string(TOLOWER "${CMAKE_HOST_SYSTEM_PROCESSOR}" ARCH_PROC)
  if(ARCH_PROC MATCHES "^(arm|aarch64)")
    if(CMAKE_HOST_WIN32)
      set(PACKMAN_ARCH "arm64")
    else()
      set(PACKMAN_ARCH "aarch64")
    endif()
    set(GITHUB_ARCH "aarch64")
  elseif(ARCH_PROC MATCHES "^(x86_64|amd64|i[3-6]86)")
    if(CMAKE_HOST_WIN32)
      set(PACKMAN_ARCH "x64")
    else()
      set(PACKMAN_ARCH "x86_64")
    endif()
    set(GITHUB_ARCH "x86_64")
  else()
    message(FATAL_ERROR "Unhandled architecture '${ARCH_PROC}'")
  endif()

  if(CMAKE_HOST_WIN32)
    set(SLANG_OS "windows")
  elseif(CMAKE_HOST_APPLE)
    set(SLANG_OS "macosx")
  else()
    set(SLANG_OS "linux")
  endif()

  # Download Slang SDK.
  # We provide two URLs here since some users' proxies might break one or the other.
  # The "d4i3qtqj3r0z5.cloudfront.net" address is the public Omniverse Packman
  # server; it is not private.
  set(_slang_github_url
    "https://github.com/shader-slang/slang/releases/download/v${Slang_VERSION}/slang-${Slang_VERSION}-${SLANG_OS}-${GITHUB_ARCH}.zip"
  )
  set(_slang_cloudfront_url
    "https://d4i3qtqj3r0z5.cloudfront.net/slang%40v${Slang_VERSION}-${SLANG_OS}-${PACKMAN_ARCH}-release.zip"
  )
  set(Slang_URLS "${_slang_github_url}" "${_slang_cloudfront_url}")

  set(_slang_url_hash_args "")
  if(DEFINED Slang_SHA256 AND NOT "${Slang_SHA256}" STREQUAL "")
    set(_slang_url_hash_args URL_HASH "SHA256=${Slang_SHA256}")
  endif()

  # Try primary URL first, then fall back to CloudFront if slangc is not present.
  aer_declare(Slang "" URL "${_slang_github_url}" ${_slang_url_hash_args})
  set(Slang_SOURCE_DIR "${slang_SOURCE_DIR}")

  if(NOT Slang_SOURCE_DIR OR NOT EXISTS "${Slang_SOURCE_DIR}/bin")
    aer_declare(Slang "" URL "${_slang_cloudfront_url}" ${_slang_url_hash_args})
    set(Slang_SOURCE_DIR "${slang_SOURCE_DIR}")
  endif()

  # Only fix permissions on Unix if slangc is not already executable.
  if(CMAKE_HOST_UNIX)
    find_program(_slang_precheck_slangc
      NAMES slangc
      HINTS "${Slang_SOURCE_DIR}/bin"
      NO_DEFAULT_PATH
      NO_CACHE
    )
    if(NOT _slang_precheck_slangc)
      file(CHMOD_RECURSE "${Slang_SOURCE_DIR}/bin" "${Slang_SOURCE_DIR}/lib"
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_WRITE GROUP_EXECUTE WORLD_READ WORLD_WRITE WORLD_EXECUTE
      )
    endif()
    unset(_slang_precheck_slangc)
  endif()
endif()

# Keep Slang_ROOT as a normal variable rather than a stale cache entry.
set(Slang_ROOT "${Slang_SOURCE_DIR}")

find_path(Slang_INCLUDE_DIR
  NAMES slang.h
  HINTS "${Slang_ROOT}/include"
  NO_DEFAULT_PATH
  NO_CACHE
  DOC "Directory that includes slang.h."
)

find_program(Slang_SLANGC_EXECUTABLE
  NAMES slangc
  HINTS "${Slang_SOURCE_DIR}/bin"
  NO_DEFAULT_PATH
  NO_CACHE
  DOC "Slang compiler (slangc)"
)

find_program(Slang_SLANGD_EXECUTABLE
  NAMES slangd
  HINTS "${Slang_SOURCE_DIR}/bin"
  NO_DEFAULT_PATH
  NO_CACHE
  DOC "Slang language server (slangd)"
)

if(NOT ANDROID)
  find_library(Slang_LIBRARY
    NAMES slang
    HINTS "${Slang_SOURCE_DIR}/lib"
    NO_DEFAULT_PATH
    NO_CACHE
    DOC "Slang linker library"
  )

  if(WIN32)
    find_file(Slang_DLL
      NAMES slang.dll
      HINTS "${Slang_SOURCE_DIR}/bin"
      NO_DEFAULT_PATH
      NO_CACHE
      DOC "Slang shared library (.dll)"
    )
  else() # Unix; uses .so
    set(Slang_DLL "${Slang_LIBRARY}")
  endif()

  # CMake Import library
  if(NOT TARGET Slang)
    add_library(Slang SHARED IMPORTED)
    set_target_properties(Slang PROPERTIES
      IMPORTED_LOCATION "${Slang_DLL}"
      # NOTE(nbickford): Setting INTERFACE_INCLUDE_DIRECTORIES
      # should make the include directory propagate upwards...
      # but in CMake 3.31.6, it doesn't. In fact, it does the
      # opposite; adding INTERFACE_INCLUDE_DIRECTORIES makes
      # attempts to add it later have no effect.
      # INTERFACE_INCLUDE_DIRECTORIES ${Slang_INCLUDE_DIR}
    )
    if(WIN32)
      set_property(TARGET Slang PROPERTY IMPORTED_IMPLIB "${Slang_LIBRARY}")
    else()
      # Vulkan SDK includes 'libslang.so' and sets LD_LIBRARY_PATH, which conflict
      # with the downloaded slang. This uses the deprecated RPATH instead of
      # RUNPATH to take priority over LD_LIBRARY_PATH.
      set_target_properties(Slang PROPERTIES
        INTERFACE_LINK_OPTIONS "-Wl,--disable-new-dtags"
      )
    endif()
  endif()

  # Separate bin and lib search directories in HINTS.
  find_file(Slang_GLSL_MODULE
    NAMES "${CMAKE_SHARED_LIBRARY_PREFIX}slang-glsl-module${CMAKE_SHARED_LIBRARY_SUFFIX}"
    HINTS "${Slang_SOURCE_DIR}/bin" "${Slang_SOURCE_DIR}/lib"
    NO_DEFAULT_PATH
    NO_CACHE
    DOC "Slang embedded GLSL module"
  )

  if(NOT TARGET SlangGlslModule)
    add_library(SlangGlslModule SHARED IMPORTED)
    set_target_properties(SlangGlslModule PROPERTIES
      IMPORTED_NO_SONAME ON # See https://github.com/shader-slang/slang/issues/7722
      IMPORTED_LOCATION "${Slang_GLSL_MODULE}"
    )
    if(WIN32)
      set_property(TARGET SlangGlslModule PROPERTY IMPORTED_IMPLIB "${Slang_LIBRARY}")
    endif()
  endif()

  # Additionally, SLANG_OPTIMIZATION_LEVEL_HIGH requires slang-glslang.dll.
  # Find it and link with it by default:
  find_file(Slang_GLSLANG
    NAMES "${CMAKE_SHARED_LIBRARY_PREFIX}slang-glslang${CMAKE_SHARED_LIBRARY_SUFFIX}"
    HINTS "${Slang_SOURCE_DIR}/bin" "${Slang_SOURCE_DIR}/lib"
    NO_DEFAULT_PATH
    NO_CACHE
    DOC "slang-glslang shared library"
  )

  if(NOT TARGET SlangGlslang)
    add_library(SlangGlslang SHARED IMPORTED)
    set_target_properties(SlangGlslang PROPERTIES
      IMPORTED_NO_SONAME ON # See https://github.com/shader-slang/slang/issues/7722
      IMPORTED_LOCATION "${Slang_GLSLANG}"
    )
    if(WIN32)
      set_property(TARGET SlangGlslang PROPERTY IMPORTED_IMPLIB "${Slang_LIBRARY}")
    endif()
  endif()
endif()

message(STATUS "--> using SLANGC under: ${Slang_SLANGC_EXECUTABLE}")

include(FindPackageHandleStandardArgs)
if(ANDROID)
  find_package_handle_standard_args(Slang
    REQUIRED_VARS
      Slang_ROOT
      Slang_SLANGC_EXECUTABLE
      Slang_INCLUDE_DIR
    VERSION_VAR
      Slang_VERSION
  )
else()
  find_package_handle_standard_args(Slang
    REQUIRED_VARS
      Slang_ROOT
      Slang_SLANGC_EXECUTABLE
      Slang_LIBRARY
      Slang_DLL
      Slang_INCLUDE_DIR
    VERSION_VAR
      Slang_VERSION
  )
endif()