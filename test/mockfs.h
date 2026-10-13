#pragma once
// In-memory stand-in for the Arduino fs API (LittleFS) used by the native
// tests, with power-loss injection.
//
// Default semantics follow LittleFS: creating a file is committed at open,
// but data written (and an O_TRUNC from mode "w") only becomes durable on
// close; rename atomically replaces the destination. With commitOnWrite the
// mock is harsher than LittleFS: every write is durable immediately and the
// write interrupted by power loss lands half of its bytes.
//
// powerLossAfter = N: the (N+1)-th mutating operation (open-for-write,
// write, truncate, close of a writable file, remove, rename) throws
// PowerLoss after doing nothing (or half a write). Uncommitted data of open
// files is simply lost, as on a real power cut.
#include <stdint.h>
#include <string.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct PowerLoss {};

class MockFS {
 public:
  typedef std::vector<uint8_t> Bytes;
  std::map<std::string, Bytes> files;
  long powerLossAfter = -1;  // -1 = never
  bool commitOnWrite = false;
  long spaceLimit = -1;      // total bytes across files; -1 = unlimited
  long ops = 0;              // mutating ops performed

  void tick() {
    if (powerLossAfter >= 0 && ops >= powerLossAfter) throw PowerLoss();
    ops++;
  }
  bool crashNow() const { return powerLossAfter >= 0 && ops >= powerLossAfter; }

  size_t used() const {
    size_t n = 0;
    for (auto& kv : files) n += kv.second.size();
    return n;
  }

  class File {
   public:
    File() {}
    explicit operator bool() const { return st_ && st_->open; }
    size_t size() const { return st_ ? st_->buf.size() : 0; }
    size_t position() const { return st_ ? st_->pos : 0; }
    bool seek(uint32_t pos) {
      if (!*this || pos > st_->buf.size()) return false;
      st_->pos = pos;
      return true;
    }
    size_t read(uint8_t* out, size_t n) {
      if (!*this || !st_->readable) return 0;
      size_t left = st_->buf.size() - st_->pos;
      if (n > left) n = left;
      memcpy(out, st_->buf.data() + st_->pos, n);
      st_->pos += n;
      return n;
    }
    size_t write(const uint8_t* in, size_t n) {
      if (!*this || !st_->writable) return 0;
      MockFS& fs = *st_->fs;
      if (st_->append) st_->pos = st_->buf.size();
      if (fs.spaceLimit >= 0) {
        long grow = (long)(st_->pos + n) - (long)st_->buf.size();
        if (grow > 0 && (long)fs.used() + grow > fs.spaceLimit) n = 0;  // full
      }
      if (fs.crashNow()) {
        if (fs.commitOnWrite) {
          put(in, n / 2);
          fs.files[st_->path] = st_->buf;
        }
        fs.tick();
      }
      fs.tick();
      put(in, n);
      if (fs.commitOnWrite) fs.files[st_->path] = st_->buf;
      return n;
    }
    bool truncate(uint32_t sz) {
      if (!*this || !st_->writable) return false;
      st_->fs->tick();
      st_->buf.resize(sz);
      if (st_->pos > sz) st_->pos = sz;
      if (st_->fs->commitOnWrite) st_->fs->files[st_->path] = st_->buf;
      return true;
    }
    void close() {
      if (!*this) return;
      if (st_->writable) {
        st_->fs->tick();
        st_->fs->files[st_->path] = st_->buf;
      }
      st_->open = false;
    }

   private:
    friend class MockFS;
    struct State {
      MockFS* fs;
      std::string path;
      Bytes buf;
      size_t pos = 0;
      bool readable = false, writable = false, append = false, open = true;
    };
    std::shared_ptr<State> st_;
    void put(const uint8_t* in, size_t n) {
      if (st_->pos + n > st_->buf.size()) st_->buf.resize(st_->pos + n);
      memcpy(st_->buf.data() + st_->pos, in, n);
      st_->pos += n;
    }
  };

  bool exists(const char* p) const { return files.count(p) != 0; }

  bool remove(const char* p) {
    if (!files.count(p)) return false;
    tick();
    files.erase(p);
    return true;
  }

  bool rename(const char* from, const char* to) {
    if (!files.count(from)) return false;
    tick();
    Bytes b = files[from];
    files.erase(from);
    files[to] = b;
    return true;
  }

  File open(const char* p, const char* mode) {
    File f;
    std::string m(mode);
    bool exists_ = files.count(p) != 0;
    if ((m == "r" || m == "r+") && !exists_) return f;
    auto st = std::make_shared<File::State>();
    st->fs = this;
    st->path = p;
    st->readable = m == "r" || m == "r+";
    st->writable = m != "r";
    st->append = m == "a";
    if (st->writable) {
      tick();
      if (!exists_) files[p] = Bytes();  // creation is durable at open
    }
    if (m != "w") st->buf = files[p];
    if (st->append) st->pos = st->buf.size();
    f.st_ = st;
    return f;
  }
};
