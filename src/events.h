#pragma once
// Event annotations ("installed dehumidifier, set to 50%"). Text validation,
// JSON escaping and the on-flash store; templated on the FS type like
// logstore.h so it is unit-tested natively against a crash-injecting mock.
//
// Storage: one file of fixed-size binary records, always kept sorted by ts.
// Every mutation streams the file into a temp copy with the change applied
// and renames it over the original (atomic in LittleFS), so power loss leaves
// either the old or the new file, never a mix. Chosen over JSONL because
// fixed records need no parsing or line buffers, and keeping the file sorted
// lets GET /api/events stream straight from flash with no RAM sort. The cost
// is a rewrite of <= 500 x 109 B (~54 kB) per edit, rare and human-driven.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static const char EVENTS_PATH[] = "/events.bin";
static const char EVENTS_TMP_PATH[] = "/events.tmp";
static const uint16_t EVENTS_MAX = 500;
static const uint8_t  EVENT_TEXT_MAX = 100;  // bytes of UTF-8

struct __attribute__((packed)) EventRec {
  uint32_t id;    // monotonic, never reused
  uint32_t ts;    // unix epoch, UTC
  uint8_t  len;   // bytes used in text (not NUL-terminated)
  char     text[EVENT_TEXT_MAX];
};

struct __attribute__((packed)) EventHdr {
  uint32_t magic;    // EVENTS_MAGIC
  uint8_t  version;
  uint8_t  recSize;  // sizeof(EventRec)
  uint16_t reserved;
  uint32_t nextId;   // persists across deletes so ids are never reused
};

static const uint32_t EVENTS_MAGIC = 0x5645434DUL;  // "MCEV" little-endian
static const uint8_t  EVENTS_VERSION = 1;

enum EvResult {
  EV_OK = 0,
  EV_EMPTY,      // text empty after trimming
  EV_TOO_LONG,   // text > EVENT_TEXT_MAX bytes
  EV_BAD_UTF8,   // invalid UTF-8
  EV_NOT_FOUND,
  EV_FULL,       // EVENTS_MAX reached
  EV_IO,         // flash read/write failed
};

// ---- text

// Length of the valid UTF-8 sequence starting at s (n bytes left), or 0.
// Rejects overlongs, surrogates and code points above U+10FFFF.
inline size_t utf8SeqLen(const uint8_t* s, size_t n) {
  uint8_t c = s[0];
  if (c < 0x80) return 1;
  size_t len;
  uint32_t cp;
  if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
  else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
  else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
  else return 0;
  if (n < len) return 0;
  for (size_t i = 1; i < len; i++) {
    if ((s[i] & 0xC0) != 0x80) return 0;
    cp = (cp << 6) | (s[i] & 0x3F);
  }
  static const uint32_t minCp[5] = {0, 0, 0x80, 0x800, 0x10000};
  if (cp < minCp[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  return len;
}

// Validate and normalise event text: control characters become spaces,
// leading/trailing whitespace is trimmed, the result must be non-empty valid
// UTF-8 of at most EVENT_TEXT_MAX bytes. out needs EVENT_TEXT_MAX bytes.
inline EvResult evNormalizeText(const char* in, char* out, uint8_t* outLen) {
  if (!in) return EV_EMPTY;
  const uint8_t* s = (const uint8_t*)in;
  size_t n = strlen(in);
  for (size_t i = 0; i < n;) {  // validate everything, including what gets trimmed
    size_t l = utf8SeqLen(s + i, n - i);
    if (!l) return EV_BAD_UTF8;
    i += l;
  }
  size_t a = 0, b = n;
  while (a < b && (s[a] <= 0x20 || s[a] == 0x7F)) a++;
  while (b > a && (s[b - 1] <= 0x20 || s[b - 1] == 0x7F)) b--;
  if (a == b) return EV_EMPTY;
  if (b - a > EVENT_TEXT_MAX) return EV_TOO_LONG;
  for (size_t i = a; i < b; i++) {
    uint8_t c = s[i];
    out[i - a] = (c < 0x20 || c == 0x7F) ? ' ' : (char)c;
  }
  *outLen = (uint8_t)(b - a);
  return EV_OK;
}

// JSON string body escaping (no surrounding quotes): " \ and all control
// characters. Writes at most 6*n+1 bytes incl. NUL; returns length or 0 if
// cap is too small.
inline size_t jsonEscape(char* out, size_t cap, const char* s, size_t n) {
  static const char hex[] = "0123456789abcdef";
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    uint8_t c = (uint8_t)s[i];
    const char* esc = nullptr;
    switch (c) {
      case '"': esc = "\\\""; break;
      case '\\': esc = "\\\\"; break;
      case '\n': esc = "\\n"; break;
      case '\r': esc = "\\r"; break;
      case '\t': esc = "\\t"; break;
      case '\b': esc = "\\b"; break;
      case '\f': esc = "\\f"; break;
    }
    if (esc) {
      if (o + 2 >= cap) return 0;
      out[o++] = esc[0];
      out[o++] = esc[1];
    } else if (c < 0x20 || c == 0x7F) {
      if (o + 6 >= cap) return 0;
      memcpy(out + o, "\\u00", 4);
      out[o + 4] = hex[c >> 4];
      out[o + 5] = hex[c & 15];
      o += 6;
    } else {
      if (o + 1 >= cap) return 0;
      out[o++] = (char)c;
    }
  }
  out[o] = '\0';
  return o;
}

static const size_t EVENT_JSON_MAX = 64 + 6 * EVENT_TEXT_MAX;

// {"id":1,"ts":1791238093,"kind":"user","text":"..."}
inline size_t fmtEventJson(char* out, size_t cap, const EventRec& e) {
  if (cap < EVENT_JSON_MAX) return 0;
  size_t n = 0;
  n += (size_t)snprintf(out, cap, "{\"id\":%lu,\"ts\":%lu,\"kind\":\"user\",\"text\":\"",
                        (unsigned long)e.id, (unsigned long)e.ts);
  n += jsonEscape(out + n, cap - n, e.text, e.len > EVENT_TEXT_MAX ? EVENT_TEXT_MAX : e.len);
  out[n++] = '"';
  out[n++] = '}';
  out[n] = '\0';
  return n;
}

// ---- store

template <class FS>
bool evReadHdr(FS& fs, EventHdr& h) {
  h.magic = EVENTS_MAGIC;
  h.version = EVENTS_VERSION;
  h.recSize = sizeof(EventRec);
  h.reserved = 0;
  h.nextId = 1;
  auto f = fs.open(EVENTS_PATH, "r");
  if (!f) return true;  // no file yet: empty store
  EventHdr fh;
  bool ok = f.read((uint8_t*)&fh, sizeof(fh)) == sizeof(fh) && fh.magic == EVENTS_MAGIC &&
            fh.version == EVENTS_VERSION && fh.recSize == sizeof(EventRec);
  f.close();
  if (ok) h = fh;
  return ok;
}

// Boot: an existing tmp is an unacknowledged mutation (power was lost before
// the rename); discard it so the store is exactly the last committed state.
template <class FS>
void evRecover(FS& fs) {
  fs.remove(EVENTS_TMP_PATH);
}

template <class FS>
size_t evFileSize(FS& fs) {
  auto f = fs.open(EVENTS_PATH, "r");
  if (!f) return 0;
  size_t sz = f.size();
  f.close();
  return sz;
}

template <class FS>
uint16_t evCount(FS& fs) {
  size_t sz = evFileSize(fs);
  return sz < sizeof(EventHdr) ? 0 : (uint16_t)((sz - sizeof(EventHdr)) / sizeof(EventRec));
}

// fn(const EventRec&) for each event with ts in [since, until] (until 0 =
// open-ended), in ts order. Returns false if the file is unreadable.
template <class FS, class Fn>
bool evForEach(FS& fs, uint32_t since, uint32_t until, Fn fn) {
  EventHdr h;
  if (!evReadHdr(fs, h)) return false;
  auto f = fs.open(EVENTS_PATH, "r");
  if (!f) return true;
  f.seek(sizeof(EventHdr));
  EventRec e;
  while (f.read((uint8_t*)&e, sizeof(e)) == sizeof(e)) {
    if (e.ts >= since && (until == 0 || e.ts <= until)) fn(e);
  }
  f.close();
  return true;
}

template <class FS>
bool evFind(FS& fs, uint32_t id, EventRec& out) {
  bool found = false;
  evForEach(fs, 0, 0, [&](const EventRec& e) {
    if (!found && e.id == id) { out = e; found = true; }
  });
  return found;
}

// Stream the store into tmp without record skipId (0 = none), with *ins
// inserted in ts order (after equal timestamps), then commit by rename.
template <class FS>
EvResult evRewrite(FS& fs, uint32_t skipId, const EventRec* ins, uint32_t nextId) {
  EventHdr h;
  if (!evReadHdr(fs, h)) return EV_IO;
  h.nextId = nextId;
  auto out = fs.open(EVENTS_TMP_PATH, "w");
  if (!out) return EV_IO;
  bool ok = out.write((const uint8_t*)&h, sizeof(h)) == sizeof(h);
  size_t n = 0;
  bool placed = ins == nullptr;
  auto in = fs.open(EVENTS_PATH, "r");
  if (in) {
    in.seek(sizeof(EventHdr));
    EventRec e;
    while (ok && in.read((uint8_t*)&e, sizeof(e)) == sizeof(e)) {
      if (!placed && e.ts > ins->ts) {
        ok = out.write((const uint8_t*)ins, sizeof(*ins)) == sizeof(*ins);
        placed = true;
        n++;
      }
      if (e.id == skipId) continue;
      if (ok) ok = out.write((const uint8_t*)&e, sizeof(e)) == sizeof(e);
      n++;
    }
    in.close();
  }
  if (ok && !placed) {
    ok = out.write((const uint8_t*)ins, sizeof(*ins)) == sizeof(*ins);
    n++;
  }
  out.close();
  if (ok) {  // verify the size that landed in flash before committing
    auto chk = fs.open(EVENTS_TMP_PATH, "r");
    ok = (bool)chk && chk.size() == sizeof(EventHdr) + n * sizeof(EventRec);
    if (chk) chk.close();
  }
  if (!ok || !fs.rename(EVENTS_TMP_PATH, EVENTS_PATH)) {
    fs.remove(EVENTS_TMP_PATH);
    return EV_IO;
  }
  return EV_OK;
}

// text must already be normalised (evNormalizeText).
template <class FS>
EvResult evAdd(FS& fs, uint32_t ts, const char* text, uint8_t len, uint32_t* idOut) {
  EventHdr h;
  if (!evReadHdr(fs, h)) return EV_IO;
  if (evCount(fs) >= EVENTS_MAX) return EV_FULL;
  EventRec e;
  memset(&e, 0, sizeof(e));
  e.id = h.nextId;
  e.ts = ts;
  e.len = len;
  memcpy(e.text, text, len);
  EvResult r = evRewrite(fs, 0, &e, h.nextId + 1);
  if (r == EV_OK && idOut) *idOut = e.id;
  return r;
}

// Change ts and/or text (text == nullptr keeps it; hasTs false keeps ts).
template <class FS>
EvResult evUpdate(FS& fs, uint32_t id, bool hasTs, uint32_t ts, const char* text, uint8_t len) {
  EventHdr h;
  if (!evReadHdr(fs, h)) return EV_IO;
  EventRec e;
  if (!evFind(fs, id, e)) return EV_NOT_FOUND;
  if (hasTs) e.ts = ts;
  if (text) {
    memset(e.text, 0, sizeof(e.text));
    memcpy(e.text, text, len);
    e.len = len;
  }
  return evRewrite(fs, id, &e, h.nextId);
}

template <class FS>
EvResult evDelete(FS& fs, uint32_t id) {
  EventHdr h;
  if (!evReadHdr(fs, h)) return EV_IO;
  EventRec e;
  if (!evFind(fs, id, e)) return EV_NOT_FOUND;
  return evRewrite(fs, id, nullptr, h.nextId);
}
