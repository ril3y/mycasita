#pragma once
// Flash log record formats and their JSON formatting. Pure, no Arduino
// dependencies (unit-tested natively); the file handling is in logstore.h.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "psychro.h"

static const int16_t NO_DATA = INT16_MIN;  // missing value in any x10 field

// v1 (fw <= 1.3.0): 8-byte records, no file header.
struct __attribute__((packed)) LogRecV1 {
  uint32_t ts;   // unix epoch, UTC
  int16_t  t10;  // temperature * 10
  int16_t  h10;  // humidity * 10
};

// v2: 12-byte records after an 8-byte LogHdr. Dew points are derived on read.
struct __attribute__((packed)) LogRec {
  uint32_t ts;    // unix epoch, UTC
  int16_t  t10;   // indoor temperature * 10, degC
  int16_t  h10;   // indoor humidity * 10, %RH
  int16_t  ot10;  // outdoor temperature * 10 (NO_DATA if unknown/stale)
  int16_t  oh10;  // outdoor humidity * 10    (NO_DATA if unknown/stale)
};

struct __attribute__((packed)) LogHdr {
  uint32_t magic;    // LOG_MAGIC
  uint8_t  version;  // LOG_VERSION
  uint8_t  recSize;  // sizeof(LogRec), so readers can detect layout changes
  uint16_t flags;    // LOG_FLAG_*
};

static const uint32_t LOG_MAGIC   = 0x474C434DUL;  // "MCLG" little-endian
static const uint8_t  LOG_VERSION = 2;
// Set on a file produced by the v1 migration: its presence means the v1
// files' contents are already included, so leftover v1 files can be removed.
static const uint16_t LOG_FLAG_V1_MIGRATED = 0x0001;

inline LogHdr makeLogHdr(uint16_t flags = 0) {
  LogHdr h;
  h.magic = LOG_MAGIC;
  h.version = LOG_VERSION;
  h.recSize = sizeof(LogRec);
  h.flags = flags;
  return h;
}

inline bool logHdrValid(const LogHdr& h) {
  return h.magic == LOG_MAGIC && h.version == LOG_VERSION && h.recSize == sizeof(LogRec);
}

// Full records in a v2 file of the given size (a torn trailing record is ignored).
inline size_t logRecCount(size_t fileSize) {
  return fileSize < sizeof(LogHdr) ? 0 : (fileSize - sizeof(LogHdr)) / sizeof(LogRec);
}

inline LogRec logRecFromV1(const LogRecV1& r) {
  LogRec o;
  o.ts = r.ts;
  o.t10 = r.t10;
  o.h10 = r.h10;
  o.ot10 = NO_DATA;
  o.oh10 = NO_DATA;
  return o;
}

// Inclusive range check; until == 0 means "no upper bound".
inline bool tsInRange(uint32_t ts, uint32_t since, uint32_t until) {
  return ts >= since && (until == 0 || ts <= until);
}

// Strict unsigned decimal (1-10 digits, <= UINT32_MAX). For ?since= / ?until=.
inline bool parseTs(const char* s, uint32_t& out) {
  if (!s || !*s) return false;
  uint64_t v = 0;
  size_t n = 0;
  for (; s[n]; n++) {
    if (s[n] < '0' || s[n] > '9' || n >= 10) return false;
    v = v * 10 + (uint64_t)(s[n] - '0');
  }
  if (v > 0xFFFFFFFFULL) return false;
  out = (uint32_t)v;
  return true;
}

// x10 fixed point -> "-12.3", or "null" for NO_DATA. Returns chars written
// (needs 7 bytes incl. NUL). Integer math: no float printf, no rounding drift.
inline size_t fmtTenths(char* out, int16_t v) {
  if (v == NO_DATA) { memcpy(out, "null", 5); return 4; }
  size_t n = 0;
  int32_t a = v;
  if (a < 0) { out[n++] = '-'; a = -a; }
  char tmp[6];
  size_t k = 0;
  int32_t ip = a / 10;
  do { tmp[k++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
  while (k) out[n++] = tmp[--k];
  out[n++] = '.';
  out[n++] = (char)('0' + a % 10);
  out[n] = '\0';
  return n;
}

static const size_t LOG_ROW_MAX = 72;  // longest fmtLogRow output incl. NUL

// One /api/log row: [ts,temp,hum,dew,out_temp,out_hum,out_dew]
inline size_t fmtLogRow(char* out, const LogRec& r) {
  size_t n = 0;
  out[n++] = '[';
  uint32_t ts = r.ts;
  char tmp[11];
  size_t k = 0;
  do { tmp[k++] = (char)('0' + ts % 10); ts /= 10; } while (ts);
  while (k) out[n++] = tmp[--k];
  const int16_t vals[6] = {r.t10, r.h10, dewPoint10(r.t10, r.h10),
                           r.ot10, r.oh10, dewPoint10(r.ot10, r.oh10)};
  for (int i = 0; i < 6; i++) {
    out[n++] = ',';
    n += fmtTenths(out + n, vals[i]);
  }
  out[n++] = ']';
  out[n] = '\0';
  return n;
}
