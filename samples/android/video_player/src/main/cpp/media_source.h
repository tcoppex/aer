#pragma once

#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include <media/NdkMediaExtractor.h>

/* -------------------------------------------------------------------------- */

struct MediaSource {
  std::string url{};
  int fd{-1};
};

inline
bool SetDataSource(AMediaExtractor* extractor, MediaSource const& source) {
  if (source.fd < 0) {
    return AMediaExtractor_setDataSource(extractor, source.url.c_str()) == AMEDIA_OK;
  }

  struct stat info{};
  bool const success = (fstat(source.fd, &info) == 0)
    && (AMediaExtractor_setDataSourceFd(extractor, source.fd, 0, info.st_size) == AMEDIA_OK);
  close(source.fd);

  return success;
}

/* -------------------------------------------------------------------------- */