#include "aer/core/utils.h"
#include "aer/core/logger.h"

#include <cstdio>
#include <iostream>

/* -------------------------------------------------------------------------- */

namespace {

std::string fmt_scaled(uint64_t bytes, uint64_t unit_bytes, const char* suffix) {
  double value = static_cast<double>(bytes) / static_cast<double>(unit_bytes);
  std::string s = fmt::format("{:.2f}", value);

  const auto dot = s.find('.');
  if (dot != std::string::npos) {
    while (s.size() > dot + 1 && s.back() == '0') {
      s.pop_back();
    }
    if (s.back() == '.') {
      s.pop_back();
    }
  }
  if (s == "-0") {
    s = "0";
  }

  s.push_back(' ');
  s += suffix;
  return s;
}

std::string fmt_bytes(uint64_t bytes) {
  return fmt_scaled(bytes, 1, "bytes");
}

constexpr double kFormatBytesThreshold = 1.0;

}  // namespace

/* -------------------------------------------------------------------------- */

namespace utils {

std::string fmt_kib(uint64_t bytes, std::string_view unit) {
  auto const byte_scale = KiloBytes(1);
  auto const scaled = static_cast<double>(bytes) / static_cast<double>(byte_scale);
  if (scaled < kFormatBytesThreshold) {
    return fmt_bytes(bytes);
  }
  return fmt_scaled(bytes, byte_scale, unit.data());
}

std::string fmt_mib(uint64_t bytes, std::string_view unit) {
  auto const byte_scale = MegaBytes(1);
  auto const scaled = static_cast<double>(bytes) / static_cast<double>(byte_scale);
  if (scaled < kFormatBytesThreshold) {
    return fmt_kib(bytes, unit);
  }
  return fmt_scaled(bytes, byte_scale, unit.data());
}

// ----------------------------------------------------------------------------

// char* ReadBinaryFile(const char *filename, size_t *filesize) {
// #if defined(ANDROID)
//   LOGE("{} undefined on ANDROID.\n", __FUNCTION__);
//   return nullptr;
// #else
//   FILE *fd = fopen(filename, "rb");
//   if (!fd) {
//     return nullptr;
//   }

//   fseek(fd, 0L, SEEK_END);
//   *filesize = ftell(fd);
//   fseek(fd, 0L, SEEK_SET);

//   char* shader_binary = new char[*filesize];
//   size_t const ret = fread(shader_binary, *filesize, 1u, fd);
//   fclose(fd);

//   if (ret != 1u) {
//     delete [] shader_binary;
//     shader_binary = nullptr;
//   }

//   return shader_binary;
// #endif
// }

// ----------------------------------------------------------------------------

std::string ExtractDirname(std::string_view filename) {
  auto const slash = filename.find_last_of("/\\");
  std::string full_path = (slash == std::string_view::npos)
    ? ""
    : std::string(filename.substr(0, slash + 1));
  return full_path;
}

std::string ExtractBasename(std::string_view filename, bool keepExtension) {
  size_t start = filename.find_last_of("/\\");
  start = (start == std::string_view::npos) ? 0 : start + 1;
  size_t end = keepExtension ? filename.length() : filename.find_last_of('.', filename.length());
  end = (end == std::string_view::npos || end < start) ? filename.length() : end;
  return std::string(filename.substr(start, end - start));
}

std::string ExtractExtension(std::string_view filename) {
  auto const dot_pos = filename.rfind('.');
  if (dot_pos == std::string_view::npos || dot_pos == 0) {
    return {};
  }
  return std::string(filename.substr(dot_pos + 1));
}

// ----------------------------------------------------------------------------

size_t AlignTo(size_t const byteLength, size_t const byteAlignment) {
  return (byteLength + byteAlignment - 1) & ~(byteAlignment - 1);
}

size_t AlignTo256(size_t const byteLength) {
  return AlignTo(byteLength, 256);
}

} // namespace "utils"

/* -------------------------------------------------------------------------- */