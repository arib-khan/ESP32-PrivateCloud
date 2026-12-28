#pragma once
#include <Arduino.h>
#include <atomic>
#include <mutex>

// All file operations use standard POSIX calls under root().
// A new medium only has to mount itself and report its capacity.
class Storage {
 public:
  virtual bool begin() = 0;                 // must NEVER format
  std::recursive_mutex io;
  std::atomic<unsigned> generation{0};
  virtual bool format() { return false; }
  virtual const char *problem() const { return "Storage is not mounted."; }
  virtual bool usage(uint64_t &total, uint64_t &used) = 0;
  virtual const char *root() const = 0;
  virtual const char *name() const = 0;
  virtual bool renameReplaces() const { return true; }
  bool mounted() const { return mounted_; }

 protected:
  std::atomic<bool> mounted_{false};
};

Storage &storage();
