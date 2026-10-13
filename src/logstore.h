#pragma once
// Persistent log on a filesystem. Templated on the FS type so the same code
// runs against LittleFS on the device and a crash-injecting mock in the native
// tests. FS needs exists/remove/rename/open(path, mode) and File needs
// read/write/seek/size/truncate/close/operator bool, i.e. the Arduino fs API.
#include "logfmt.h"

#ifdef ARDUINO
#include <Arduino.h>
#define LOG_YIELD() yield()
#else
#define LOG_YIELD() ((void)0)
#endif

// v2 two-file ring: rotate at 8640 records (30 days at 5 min) -> 30-60 days
// retained, ~104 kB per file.
static const char LOG_PATH[]     = "/log2.bin";
static const char LOG_OLD_PATH[] = "/log2.old.bin";
static const char LOG_TMP_PATH[] = "/log2.tmp";
static const char LOG_BAD_PATH[] = "/log2.bad";      // unreadable header, kept aside
static const char LOG_V1_PATH[]     = "/log.bin";     // fw <= 1.3.0
static const char LOG_V1_OLD_PATH[] = "/log.old.bin";
static const uint16_t LOG_ROTATE_RECORDS = 8640;
static const uint32_t LOG_FS_MARGIN = 16384;  // keep two LittleFS blocks free

static const size_t LOG_IO_BUF = 384;  // divisible by 8 and 12: whole records

// Read the v2 header of path. False if missing, short or not a v2 log.
template <class FS>
bool logReadHdr(FS& fs, const char* path, LogHdr& h) {
  auto f = fs.open(path, "r");
  if (!f) return false;
  bool ok = f.read((uint8_t*)&h, sizeof(h)) == sizeof(h) && logHdrValid(h);
  f.close();
  return ok;
}

// Number of full records in a log file (v1 or v2 by isV1); 0 if missing.
template <class FS>
size_t logFileRecords(FS& fs, const char* path, bool isV1) {
  auto f = fs.open(path, "r");
  if (!f) return 0;
  size_t sz = f.size();
  f.close();
  if (isV1) return sz / sizeof(LogRecV1);
  LogHdr h;
  if (!logReadHdr(fs, path, h)) return 0;
  return logRecCount(sz);
}

// Stream every record of one file through fn(const LogRec&), filtered to
// [since, until]. Files whose last record is before `since` are skipped
// without reading them (records are appended in time order). Returns count.
template <class File, class Fn>
uint32_t logScanFile(File& f, bool isV1, uint32_t since, uint32_t until, Fn& fn) {
  const size_t hdr = isV1 ? 0 : sizeof(LogHdr);
  const size_t rs = isV1 ? sizeof(LogRecV1) : sizeof(LogRec);
  size_t sz = f.size();
  if (sz < hdr + rs) return 0;
  if (!isV1) {
    LogHdr h;
    if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) || !logHdrValid(h)) return 0;
  }
  size_t n = (sz - hdr) / rs;
  uint32_t lastTs;
  if (!f.seek(hdr + (n - 1) * rs) || f.read((uint8_t*)&lastTs, 4) != 4) return 0;
  if (lastTs < since) return 0;
  if (!f.seek(hdr)) return 0;
  uint8_t buf[LOG_IO_BUF];
  uint32_t hits = 0;
  while (n) {
    size_t k = n < LOG_IO_BUF / rs ? n : LOG_IO_BUF / rs;
    if ((size_t)f.read(buf, k * rs) != k * rs) break;
    for (size_t i = 0; i < k; i++) {
      LogRec r;
      if (isV1) {
        LogRecV1 a;
        memcpy(&a, buf + i * rs, rs);
        r = logRecFromV1(a);
      } else {
        memcpy(&r, buf + i * rs, rs);
      }
      if (tsInRange(r.ts, since, until)) { fn(r); hits++; }
    }
    n -= k;
    LOG_YIELD();
  }
  return hits;
}

// All records in [since, until] (until 0 = open-ended), oldest first. v1
// files are read too, so data is never hidden if a migration couldn't run.
template <class FS, class Fn>
uint32_t logForEach(FS& fs, uint32_t since, uint32_t until, Fn fn) {
  const char* paths[4] = {LOG_V1_OLD_PATH, LOG_V1_PATH, LOG_OLD_PATH, LOG_PATH};
  uint32_t hits = 0;
  for (int p = 0; p < 4; p++) {
    auto f = fs.open(paths[p], "r");
    if (!f) continue;
    hits += logScanFile(f, p < 2, since, until, fn);
    f.close();
  }
  return hits;
}

enum LogResult { LOG_OK = 0, LOG_ERR_OPEN, LOG_ERR_WRITE, LOG_ERR_SPACE, LOG_ERR_VERIFY };

// Append one record to the current file (creating it with a header) and
// rotate when full. A failed write is truncated back so the file stays aligned.
template <class FS>
LogResult logAppend(FS& fs, const LogRec& r, bool* rotated = nullptr) {
  if (rotated) *rotated = false;
  auto f = fs.open(LOG_PATH, "a");
  if (!f) return LOG_ERR_OPEN;
  size_t before = f.size();
  if (before == 0) {
    LogHdr h = makeLogHdr();
    if (f.write((const uint8_t*)&h, sizeof(h)) != sizeof(h)) {
      f.close();
      fs.remove(LOG_PATH);
      return LOG_ERR_WRITE;
    }
    before = sizeof(h);
  }
  if (f.write((const uint8_t*)&r, sizeof(r)) != sizeof(r)) {
    f.truncate(before);
    f.close();
    return LOG_ERR_WRITE;
  }
  size_t records = logRecCount(f.size());
  f.close();
  if (records >= LOG_ROTATE_RECORDS) {
    fs.rename(LOG_PATH, LOG_OLD_PATH);  // atomically replaces the old file
    if (rotated) *rotated = true;
  }
  return LOG_OK;
}

// Boot-time check of the current file: drop an empty/headerless stub, move a
// file with an unrecognised header aside (never delete data we can't read),
// and truncate a torn trailing record so appends stay aligned.
template <class FS>
void logRepair(FS& fs) {
  fs.remove(LOG_TMP_PATH);  // a leftover tmp is an unfinished migration; redone below
  auto f = fs.open(LOG_PATH, "r+");
  if (!f) return;
  size_t sz = f.size();
  LogHdr h;
  bool hdrOk = sz >= sizeof(h) && f.read((uint8_t*)&h, sizeof(h)) == sizeof(h);
  if (sz < sizeof(LogHdr)) {
    f.close();
    fs.remove(LOG_PATH);
    return;
  }
  if (!hdrOk || !logHdrValid(h)) {
    f.close();
    fs.remove(LOG_BAD_PATH);
    fs.rename(LOG_PATH, LOG_BAD_PATH);
    return;
  }
  size_t aligned = sizeof(LogHdr) + logRecCount(sz) * sizeof(LogRec);
  if (aligned != sz) f.truncate(aligned);
  f.close();
}

// Order-sensitive checksum over the record bytes, to verify a copy.
inline uint32_t logSum(uint32_t s, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) s = (s ^ p[i]) * 16777619UL;  // FNV-1a
  return s;
}

// Copy all records of one file into out, appending to the running checksum.
template <class FS, class File>
bool logCopyRecords(FS& fs, const char* path, bool isV1, File& out, uint32_t& sum, size_t& n) {
  auto f = fs.open(path, "r");
  if (!f) return true;  // missing = nothing to copy
  bool ok = true;
  auto copy = [&](const LogRec& r) {
    if (!ok) return;
    if (out.write((const uint8_t*)&r, sizeof(r)) != sizeof(r)) { ok = false; return; }
    sum = logSum(sum, (const uint8_t*)&r, sizeof(r));
    n++;
  };
  logScanFile(f, isV1, 0, 0, copy);
  f.close();
  return ok;
}

// Oldest timestamp in the whole log, v1 files included (0 if empty).
template <class FS>
uint32_t logFirstTs(FS& fs) {
  const char* paths[4] = {LOG_V1_OLD_PATH, LOG_V1_PATH, LOG_OLD_PATH, LOG_PATH};
  for (int p = 0; p < 4; p++) {
    bool isV1 = p < 2;
    size_t hdr = isV1 ? 0 : sizeof(LogHdr);
    if (!isV1) {
      LogHdr h;
      if (!logReadHdr(fs, paths[p], h)) continue;
    }
    auto f = fs.open(paths[p], "r");
    if (!f) continue;
    uint32_t ts = 0;
    bool ok = f.size() >= hdr + (isV1 ? sizeof(LogRecV1) : sizeof(LogRec)) && f.seek(hdr) &&
              f.read((uint8_t*)&ts, 4) == 4;
    f.close();
    if (ok) return ts;
  }
  return 0;
}

// Newest timestamp in the v2 files (0 if none).
template <class FS>
uint32_t logLastTs(FS& fs) {
  const char* paths[2] = {LOG_PATH, LOG_OLD_PATH};
  for (int p = 0; p < 2; p++) {
    size_t n = logFileRecords(fs, paths[p], false);
    if (!n) continue;
    auto f = fs.open(paths[p], "r");
    uint32_t ts = 0;
    bool ok = f && f.seek(sizeof(LogHdr) + (n - 1) * sizeof(LogRec)) &&
              f.read((uint8_t*)&ts, 4) == 4;
    if (f) f.close();
    if (ok) return ts;
  }
  return 0;
}

// Append v1 records newer than the v2 log to it. Idempotent: if interrupted,
// the next run resumes after the last record that made it.
template <class FS>
bool logAppendNewerV1(FS& fs) {
  uint32_t last = logLastTs(fs);
  auto out = fs.open(LOG_PATH, "a");
  if (!out) return false;
  size_t before = out.size();
  bool ok = true;
  if (before == 0) {
    LogHdr h = makeLogHdr();
    ok = out.write((const uint8_t*)&h, sizeof(h)) == sizeof(h);
    before = ok ? sizeof(h) : 0;
  }
  auto add = [&](const LogRec& r) {
    if (ok && r.ts > last) ok = out.write((const uint8_t*)&r, sizeof(r)) == sizeof(r);
  };
  const char* paths[2] = {LOG_V1_OLD_PATH, LOG_V1_PATH};
  for (int p = 0; p < 2 && ok; p++) {
    auto f = fs.open(paths[p], "r");
    if (!f) continue;
    logScanFile(f, true, last + 1, 0, add);
    f.close();
  }
  if (!ok) out.truncate(before);
  out.close();
  return ok;
}

// One-time migration of fw-1.3.0 v1 files into the v2 format. Crash-safe:
//  1. if a v2 file already carries LOG_FLAG_V1_MIGRATED, the v1 data is in
//     it (we crashed after the commit) -> remove the v1 files, after
//     appending any v1 records newer than the v2 log (fw was downgraded to
//     1.x and upgraded again: those are new data, not leftovers);
//  2. otherwise write LOG_TMP = header(flag) + v1 old + v1 current + the
//     records of the oldest existing v2 file (written if the FS was too full
//     to migrate last boot), all in time order;
//  3. re-read LOG_TMP and verify the record count and checksum;
//  4. rename LOG_TMP over that v2 file (atomic in LittleFS: commit point);
//  5. only then remove the v1 files.
// Interrupted before 4: v1 files untouched, tmp discarded and redone next
// boot. Interrupted after 4: case 1. Until migrated, logForEach still reads
// the v1 files, so nothing is ever invisible. Returns v1 records migrated,
// 0 if there was nothing to do, or -LogResult on failure.
template <class FS>
int32_t logMigrateV1(FS& fs, uint32_t fsFreeBytes) {
  bool hasOld = fs.exists(LOG_V1_OLD_PATH), hasCur = fs.exists(LOG_V1_PATH);
  if (!hasOld && !hasCur) return 0;
  LogHdr h;
  if ((logReadHdr(fs, LOG_OLD_PATH, h) && (h.flags & LOG_FLAG_V1_MIGRATED)) ||
      (logReadHdr(fs, LOG_PATH, h) && (h.flags & LOG_FLAG_V1_MIGRATED))) {
    if (!logAppendNewerV1(fs)) return -LOG_ERR_WRITE;  // keep v1, still readable
    fs.remove(LOG_V1_OLD_PATH);
    fs.remove(LOG_V1_PATH);
    return 0;
  }
  const char* target = logReadHdr(fs, LOG_OLD_PATH, h) ? LOG_OLD_PATH : LOG_PATH;
  bool hasTarget = logReadHdr(fs, target, h);
  size_t n1 = logFileRecords(fs, LOG_V1_OLD_PATH, true) + logFileRecords(fs, LOG_V1_PATH, true);
  size_t n2 = hasTarget ? logFileRecords(fs, target, false) : 0;
  size_t want = sizeof(LogHdr) + (n1 + n2) * sizeof(LogRec);
  if (fsFreeBytes < want + LOG_FS_MARGIN) return -LOG_ERR_SPACE;

  auto out = fs.open(LOG_TMP_PATH, "w");
  if (!out) return -LOG_ERR_OPEN;
  LogHdr nh = makeLogHdr(LOG_FLAG_V1_MIGRATED);
  uint32_t sum = 2166136261UL;
  size_t n = 0;
  bool ok = out.write((const uint8_t*)&nh, sizeof(nh)) == sizeof(nh) &&
            logCopyRecords(fs, LOG_V1_OLD_PATH, true, out, sum, n) &&
            logCopyRecords(fs, LOG_V1_PATH, true, out, sum, n) &&
            (!hasTarget || logCopyRecords(fs, target, false, out, sum, n));
  out.close();
  if (!ok || n != n1 + n2) { fs.remove(LOG_TMP_PATH); return -LOG_ERR_WRITE; }

  // Verify what actually landed in flash before committing.
  auto in = fs.open(LOG_TMP_PATH, "r");
  bool good = (bool)in && in.size() == want;
  if (good) {
    uint32_t vsum = 2166136261UL;
    size_t vn = 0;
    auto chk = [&](const LogRec& r) {
      vsum = logSum(vsum, (const uint8_t*)&r, sizeof(r));
      vn++;
    };
    logScanFile(in, false, 0, 0, chk);
    good = vn == n && vsum == sum;
  }
  if (in) in.close();
  if (!good) { fs.remove(LOG_TMP_PATH); return -LOG_ERR_VERIFY; }

  if (!fs.rename(LOG_TMP_PATH, target)) { fs.remove(LOG_TMP_PATH); return -LOG_ERR_WRITE; }
  fs.remove(LOG_V1_OLD_PATH);
  fs.remove(LOG_V1_PATH);
  return (int32_t)n1;
}
