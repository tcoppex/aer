#include "aer/platform/file_reader.h"

#include <fstream>
#include "aer/core/logger.h"

/* -------------------------------------------------------------------------- */

bool FileReader::Read(std::string_view filename, std::vector<uint8_t>& out) {
  std::ifstream file(filename.data(), std::ios::binary | std::ios::ate);
  if (!file) {
    LOGW("File \"{}\" not found.", filename);
    return false;
  }

  std::size_t filesize = file.tellg();
  if (filesize > kMaxReadFileSize) {
    LOGW("Read size exceed for \"{}\".", filename);
    return false;
  } else if (filesize == static_cast<std::size_t>(-1)) {
    LOGE("Unable to determine file size for \"{}\".", filename);
    return false;
  }

  out.clear();
  out.resize(filesize);

  file.seekg(0, std::ios::beg);
  if (!file.read(reinterpret_cast<char*>(out.data()), filesize)) {
    LOGE("Failed to read file \"{}\".", filename);
    return false;
  }

  return true;
}

/* -------------------------------------------------------------------------- */
