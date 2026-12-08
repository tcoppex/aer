#ifndef AER_PLATFORM_FILE_READER_H_
#define AER_PLATFORM_FILE_READER_H_

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

/* -------------------------------------------------------------------------- */

struct FileReader {
  static constexpr std::size_t kMaxReadFileSize = 4 << 27; // ~512Mib

  FileReader() = default;

  static
  bool Read(std::string_view filename, std::vector<uint8_t>& out);

  bool read(std::string_view filename) {
    return FileReader::Read(filename, buffer);
  }

  void clear() {
    buffer.clear();
  }

  std::vector<uint8_t> buffer;
};

/* -------------------------------------------------------------------------- */

#endif // AER_PLATFORM_FILE_READER_H_