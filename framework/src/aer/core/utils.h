#ifndef AER_CORE_UTILS_H_
#define AER_CORE_UTILS_H_

/* -------------------------------------------------------------------------- */
//
//    utils.h
//
//  A bunch of utility functions, not yet organized to be elsewhere.
//
/* -------------------------------------------------------------------------- */

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <bit>
#include <string>
#include <string_view>
#include <vector>
#include <future>
#include <functional>

/* -------------------------------------------------------------------------- */

namespace utils {

std::string fmt_kib(uint64_t bytes, std::string_view unit = "KiB");
std::string fmt_mib(uint64_t bytes, std::string_view unit = "MiB");

// --- constexpr functions ---

constexpr uint32_t Log2_u32(uint32_t x) {
  uint32_t result = 0;
  while (x > 1) {
    x >>= 1;
    ++result;
  }
  return result;
}

constexpr uint32_t CountBits(uint32_t x) {
  return std::popcount(x);
}

constexpr uint32_t MipLevelCount(uint32_t width, uint32_t height) {
  return Log2_u32((width > height) ? width : height) + 1u;
}

constexpr uint32_t GetKernelGridDim(uint32_t numCells, uint32_t blockDim) {
  return (numCells + blockDim - 1u) / blockDim;
}

constexpr uint32_t GetPaddingCount(uint32_t numCells, uint32_t blockDim) {
  return (numCells + blockDim - numCells % blockDim);
}

constexpr uint64_t KiloBytes(uint64_t x) { return x << 10u; }
constexpr uint64_t MegaBytes(uint64_t x) { return x << 20u; }
constexpr uint64_t GigaBytes(uint64_t x) { return x << 30u; }

// --- template functions ---

size_t HashCombine(size_t seed, auto const& value) {
  return seed ^ (std::hash<std::decay_t<decltype(value)>>{}(value) + 0x9e3779b9 + (seed << 6) + (seed >> 2));
}

template <typename T>
inline auto RunTaskGeneric = [](auto&& fn) -> std::future<T> {
  return std::async(std::launch::async, std::forward<decltype(fn)>(fn));
};

template<typename T>
std::vector<std::byte> ToBytes(const T& value) {
  static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
  std::vector<std::byte> buffer(sizeof(T));
  std::memcpy(buffer.data(), &value, sizeof(T));
  return buffer;
}

// --- functions ---

// char* ReadBinaryFile(const char* filename, size_t* filesize);

std::string ExtractDirname(std::string_view filename);

std::string ExtractBasename(std::string_view filename, bool keepExtension = false);

std::string ExtractExtension(std::string_view filename);

size_t AlignTo(size_t const byteLength, size_t const byteAlignment);

size_t AlignTo256(size_t const byteLength);

// ----------------------------------------------------------------------------

} // namespace "utils"

/* -------------------------------------------------------------------------- */

#endif