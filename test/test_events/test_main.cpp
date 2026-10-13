// Event annotations (src/events.h): text validation, JSON escaping, and the
// store's CRUD, ordering, id policy, cap and power-loss behaviour.
#include <unity.h>
#include <string>
#include <vector>
#include "mockfs.h"
#include "events.h"

void setUp() {}
void tearDown() {}

static std::string norm(const char* in, EvResult* res = nullptr) {
  char out[EVENT_TEXT_MAX];
  uint8_t len = 0;
  EvResult r = evNormalizeText(in, out, &len);
  if (res) *res = r;
  return r == EV_OK ? std::string(out, len) : std::string("<err>");
}

void test_text_trim_and_controls() {
  TEST_ASSERT_EQUAL_STRING("dehumidifier on", norm("  dehumidifier on \n").c_str());
  TEST_ASSERT_EQUAL_STRING("a b c", norm("a\nb\tc").c_str());
  TEST_ASSERT_EQUAL_STRING("x  y", norm("\t x\r\ny \x7f").c_str());
}

void test_text_empty_and_length() {
  EvResult r;
  norm("", &r);
  TEST_ASSERT_EQUAL(EV_EMPTY, r);
  norm("   \n\t ", &r);
  TEST_ASSERT_EQUAL(EV_EMPTY, r);
  TEST_ASSERT_EQUAL(EV_EMPTY, evNormalizeText(nullptr, nullptr, nullptr));
  std::string s100(100, 'a'), s101(101, 'a');
  TEST_ASSERT_EQUAL(100, norm(s100.c_str(), &r).size());
  TEST_ASSERT_EQUAL(EV_OK, r);
  norm(s101.c_str(), &r);
  TEST_ASSERT_EQUAL(EV_TOO_LONG, r);
  // the limit applies after trimming
  TEST_ASSERT_EQUAL(100, norm(("   " + s100 + "  ").c_str(), &r).size());
  // bytes, not characters: 34 x 3-byte "€" = 102 bytes
  std::string euro;
  for (int i = 0; i < 34; i++) euro += "\xE2\x82\xAC";
  norm(euro.c_str(), &r);
  TEST_ASSERT_EQUAL(EV_TOO_LONG, r);
  euro.resize(99);  // 33 euros
  TEST_ASSERT_EQUAL(99, norm(euro.c_str(), &r).size());
}

void test_text_utf8_validation() {
  EvResult r;
  TEST_ASSERT_EQUAL_STRING("50 % \xC2\xB0" "C \xF0\x9F\x92\xA7",
                           norm("50 % \xC2\xB0" "C \xF0\x9F\x92\xA7").c_str());  // degree sign, emoji
  const char* bad[] = {"\xC3", "a\xC3(", "\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80",
                       "\xF4\x90\x80\x80", "\xFF", "\x80", "ok\xE2\x82"};
  for (const char* b : bad) {
    norm(b, &r);
    TEST_ASSERT_EQUAL_MESSAGE(EV_BAD_UTF8, r, b);
  }
}

void test_json_escape() {
  char out[64];
  const char in[] = "say \"hi\" \\ there\n\x01\x1f/\xC2\xB0";
  size_t n = jsonEscape(out, sizeof(out), in, sizeof(in) - 1);
  TEST_ASSERT_EQUAL_STRING("say \\\"hi\\\" \\\\ there\\n\\u0001\\u001f/\xC2\xB0", out);
  TEST_ASSERT_EQUAL(strlen(out), n);
  TEST_ASSERT_EQUAL(0, jsonEscape(out, 4, "\"\"\"", 3));  // too small: refuse, don't truncate
  // worst case fits the documented bound
  std::string ctl(EVENT_TEXT_MAX, '\x01');
  char big[6 * EVENT_TEXT_MAX + 1];
  TEST_ASSERT_EQUAL(6 * EVENT_TEXT_MAX, jsonEscape(big, sizeof(big), ctl.data(), ctl.size()));
}

void test_event_json() {
  EventRec e;
  memset(&e, 0, sizeof(e));
  e.id = 7;
  e.ts = 1791238093UL;
  const char t[] = "set to \"50%\"";
  e.len = sizeof(t) - 1;
  memcpy(e.text, t, e.len);
  char out[EVENT_JSON_MAX];
  fmtEventJson(out, sizeof(out), e);
  TEST_ASSERT_EQUAL_STRING("{\"id\":7,\"ts\":1791238093,\"kind\":\"user\",\"text\":\"set to \\\"50%\\\"\"}", out);
  e.len = 0xFF;  // corrupt length must not read past text[]
  TEST_ASSERT_TRUE(fmtEventJson(out, sizeof(out), e) < EVENT_JSON_MAX);
}

// ---- store

struct Ev { uint32_t id, ts; std::string text; };

static std::vector<Ev> list(MockFS& fs, uint32_t since = 0, uint32_t until = 0) {
  std::vector<Ev> v;
  evForEach(fs, since, until, [&](const EventRec& e) {
    v.push_back({e.id, e.ts, std::string(e.text, e.len)});
  });
  return v;
}

static uint32_t add(MockFS& fs, uint32_t ts, const char* text) {
  uint32_t id = 0;
  TEST_ASSERT_EQUAL(EV_OK, evAdd(fs, ts, text, (uint8_t)strlen(text), &id));
  return id;
}

void test_store_sorted_and_ids() {
  MockFS fs;
  TEST_ASSERT_EQUAL(0, list(fs).size());
  uint32_t a = add(fs, 3000, "c");
  uint32_t b = add(fs, 1000, "a");
  uint32_t c = add(fs, 2000, "b");
  uint32_t d = add(fs, 2000, "b2");  // equal ts: after the existing one
  TEST_ASSERT_EQUAL_UINT32(1, a);
  TEST_ASSERT_EQUAL_UINT32(2, b);
  TEST_ASSERT_EQUAL_UINT32(3, c);
  TEST_ASSERT_EQUAL_UINT32(4, d);
  auto v = list(fs);
  TEST_ASSERT_EQUAL(4, v.size());
  TEST_ASSERT_EQUAL_STRING("a", v[0].text.c_str());
  TEST_ASSERT_EQUAL_STRING("b", v[1].text.c_str());
  TEST_ASSERT_EQUAL_STRING("b2", v[2].text.c_str());
  TEST_ASSERT_EQUAL_STRING("c", v[3].text.c_str());
  TEST_ASSERT_EQUAL(2, list(fs, 2000, 2000).size());
  TEST_ASSERT_EQUAL(1, list(fs, 2500, 0).size());
  // ids are never reused, even after deleting the newest one
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, d));
  TEST_ASSERT_EQUAL(EV_NOT_FOUND, evDelete(fs, d));
  TEST_ASSERT_EQUAL_UINT32(5, add(fs, 10, "z"));
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, 5));
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, a));
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, b));
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, c));
  TEST_ASSERT_EQUAL(0, evCount(fs));
  TEST_ASSERT_EQUAL_UINT32(6, add(fs, 10, "after empty"));
}

void test_store_update() {
  MockFS fs;
  uint32_t a = add(fs, 1000, "first");
  uint32_t b = add(fs, 2000, "second");
  TEST_ASSERT_EQUAL(EV_OK, evUpdate(fs, a, true, 3000, nullptr, 0));  // move after b
  auto v = list(fs);
  TEST_ASSERT_EQUAL_UINT32(b, v[0].id);
  TEST_ASSERT_EQUAL_UINT32(a, v[1].id);
  TEST_ASSERT_EQUAL_STRING("first", v[1].text.c_str());
  TEST_ASSERT_EQUAL(EV_OK, evUpdate(fs, b, false, 0, "renamed", 7));
  v = list(fs);
  TEST_ASSERT_EQUAL_STRING("renamed", v[0].text.c_str());
  TEST_ASSERT_EQUAL_UINT32(2000, v[0].ts);
  TEST_ASSERT_EQUAL(EV_OK, evUpdate(fs, b, false, 0, "x", 1));  // shorter text: no stale bytes
  EventRec e;
  TEST_ASSERT_TRUE(evFind(fs, b, e));
  TEST_ASSERT_EQUAL(1, e.len);
  TEST_ASSERT_EQUAL(0, e.text[1]);
  TEST_ASSERT_EQUAL(EV_NOT_FOUND, evUpdate(fs, 99, true, 1, nullptr, 0));
  TEST_ASSERT_EQUAL(2, evCount(fs));
}

void test_store_cap() {
  MockFS fs;
  for (int i = 0; i < EVENTS_MAX; i++) add(fs, 1000 + i, "e");
  uint32_t id;
  TEST_ASSERT_EQUAL(EV_FULL, evAdd(fs, 5, "x", 1, &id));
  TEST_ASSERT_EQUAL(EVENTS_MAX, evCount(fs));
  TEST_ASSERT_EQUAL(sizeof(EventHdr) + EVENTS_MAX * sizeof(EventRec), evFileSize(fs));
  TEST_ASSERT_EQUAL(EV_OK, evDelete(fs, 1));
  TEST_ASSERT_EQUAL(EV_OK, evAdd(fs, 5, "x", 1, &id));
  TEST_ASSERT_EQUAL_UINT32(EVENTS_MAX + 1, id);
}

void test_store_disk_full_leaves_store_intact() {
  MockFS fs;
  add(fs, 1, "a");
  add(fs, 2, "b");
  fs.spaceLimit = (long)fs.used() + 50;  // no room for the temp copy
  uint32_t id;
  TEST_ASSERT_EQUAL(EV_IO, evAdd(fs, 3, "c", 1, &id));
  fs.spaceLimit = -1;
  TEST_ASSERT_FALSE(fs.exists(EVENTS_TMP_PATH));
  TEST_ASSERT_EQUAL(2, list(fs).size());
  TEST_ASSERT_EQUAL_UINT32(3, add(fs, 3, "c"));
}

// Power loss at every op of add/update/delete: after recovery the store is
// exactly the old state or exactly the new state.
static std::string dump(MockFS& fs) {
  std::string s;
  for (auto& e : list(fs)) s += std::to_string(e.id) + "@" + std::to_string(e.ts) + ":" + e.text + ";";
  EventHdr h;
  evReadHdr(fs, h);
  return s + "next=" + std::to_string(h.nextId);
}

template <class Op>
static void sweep(Op op) {
  for (int cow = 0; cow < 2; cow++) {
    for (long k = 0;; k++) {
      MockFS fs;
      add(fs, 1000, "one");
      add(fs, 2000, "two");
      add(fs, 3000, "three");
      std::string before = dump(fs);
      MockFS ref = fs;
      op(ref);
      std::string after = dump(ref);
      fs.commitOnWrite = cow;
      fs.powerLossAfter = fs.ops + k;
      bool crashed = false;
      try { op(fs); } catch (PowerLoss&) { crashed = true; }
      fs.powerLossAfter = -1;
      evRecover(fs);
      std::string got = dump(fs);
      TEST_ASSERT_TRUE_MESSAGE(got == before || got == after, got.c_str());
      TEST_ASSERT_FALSE(fs.exists(EVENTS_TMP_PATH));
      if (!crashed) break;
    }
  }
}

void test_store_power_loss() {
  sweep([](MockFS& fs) { uint32_t id; evAdd(fs, 1500, "new", 3, &id); });
  sweep([](MockFS& fs) { evUpdate(fs, 2, true, 5000, "moved", 5); });
  sweep([](MockFS& fs) { evDelete(fs, 1); });
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_text_trim_and_controls);
  RUN_TEST(test_text_empty_and_length);
  RUN_TEST(test_text_utf8_validation);
  RUN_TEST(test_json_escape);
  RUN_TEST(test_event_json);
  RUN_TEST(test_store_sorted_and_ids);
  RUN_TEST(test_store_update);
  RUN_TEST(test_store_cap);
  RUN_TEST(test_store_disk_full_leaves_store_intact);
  RUN_TEST(test_store_power_loss);
  return UNITY_END();
}
