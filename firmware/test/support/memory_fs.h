// In-memory FileSystem with fault injection, for logger tests.
#pragma once

#include <map>
#include <string>

#include "logger.h"

namespace testsupport {

class MemoryFs : public shedwatch::FileSystem {
 public:
  std::map<std::string, std::string> files;
  bool card_present = true;
  bool fail_writes = false;
  int mount_calls = 0;
  int append_calls = 0;

  bool mount() override {
    ++mount_calls;
    mounted_ = card_present;
    return mounted_;
  }
  void unmount() override { mounted_ = false; }
  bool ensureDir(const char*) override { return mounted_; }
  int64_t size(const char* path) override {
    if (!mounted_) return -1;
    auto it = files.find(path);
    return it == files.end() ? -1 : static_cast<int64_t>(it->second.size());
  }
  bool append(const char* path, const char* data, size_t len) override {
    ++append_calls;
    if (!mounted_ || fail_writes) return false;
    files[path].append(data, len);
    return true;
  }
  int lastByte(const char* path) override {
    if (!mounted_) return -1;
    auto it = files.find(path);
    if (it == files.end() || it->second.empty()) return -1;
    return static_cast<unsigned char>(it->second.back());
  }
  bool readText(const char* path, char* out, size_t cap, size_t& len) override {
    if (!mounted_) return false;
    auto it = files.find(path);
    if (it == files.end()) return false;
    len = it->second.size() < cap ? it->second.size() : cap;
    it->second.copy(out, len);
    return true;
  }
  bool writeText(const char* path, const char* data, size_t len) override {
    if (!mounted_ || fail_writes) return false;
    files[path].assign(data, len);
    return true;
  }
  bool remove(const char* path) override {
    if (!mounted_) return false;
    return files.erase(path) > 0;
  }
  bool rename(const char* from, const char* to) override {
    if (!mounted_) return false;
    auto it = files.find(from);
    if (it == files.end() || files.count(to)) return false;  // FAT semantics: target must not exist
    files[to] = it->second;
    files.erase(it);
    return true;
  }

  int lineCount(const std::string& path) const {
    auto it = files.find(path);
    if (it == files.end()) return 0;
    int n = 0;
    for (char c : it->second) n += c == '\n';
    return n;
  }

 private:
  bool mounted_ = false;
};

}  // namespace testsupport
