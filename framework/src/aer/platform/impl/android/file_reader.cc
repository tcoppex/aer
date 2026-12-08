#include "aer/platform/file_reader.h"
#include "aer/platform/impl/android/jni_context.h"

/* -------------------------------------------------------------------------- */

bool FileReader::Read(std::string_view filename, std::vector<uint8_t>& out) {
  return JNIContext::Get().readFile(filename, out);
}

/* -------------------------------------------------------------------------- */
