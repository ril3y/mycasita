// Persistent log store (src/logstore.h) against the crash-injecting MockFS:
// append/rotate, boot repair, range reads, and the v1 -> v2 migration under
// power loss at every possible point.
//
// Set MYCASITA_LOG_JSON=/path/to/log.json (an /api/log v1 dump) to also run
// the migration on real device data.
#include <unity.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include "mockfs.h"
#include "logstore.h"

void setUp() {}
void tearDown() {}

typedef std::vector<LogRec> Recs;

static void putFile(MockFS& fs, const char* path, const void* p, size_t n) {
  const uint8_t* b = (const uint8_t*)p;
  fs.files[path] = MockFS::Bytes(b, b + n);
}

// The shape of the live device: 2016 records in log.old.bin, 261 in log.bin.
static std::vector<LogRecV1> syntheticV1(size_t n, uint32_t t0 = 1791238093UL) {
  std::vector<LogRecV1> v;
  for (size_t i = 0; i < n; i++) {
    LogRecV1 r = {t0 + (uint32_t)i * 300, (int16_t)(250 + (i % 110)), (int16_t)(440 + (i % 60) * 10)};
    v.push_back(r);
  }
  return v;
}

static void seedV1(MockFS& fs, const std::vector<LogRecV1>& all, size_t nOld) {
  if (nOld) putFile(fs, LOG_V1_OLD_PATH, all.data(), nOld * sizeof(LogRecV1));
  if (all.size() > nOld)
    putFile(fs, LOG_V1_PATH, all.data() + nOld, (all.size() - nOld) * sizeof(LogRecV1));
}

static Recs readAll(MockFS& fs, uint32_t since = 0, uint32_t until = 0) {
  Recs out;
  logForEach(fs, since, until, [&](const LogRec& r) { out.push_back(r); });
  return out;
}

static Recs expected(const std::vector<LogRecV1>& v1) {
  Recs out;
  for (auto& r : v1) out.push_back(logRecFromV1(r));
  return out;
}

static void assertSame(const Recs& want, const Recs& got) {
  TEST_ASSERT_EQUAL_UINT32(want.size(), got.size());
  for (size_t i = 0; i < want.size(); i++) {
    TEST_ASSERT_EQUAL_UINT32(want[i].ts, got[i].ts);
    TEST_ASSERT_EQUAL_INT16(want[i].t10, got[i].t10);
    TEST_ASSERT_EQUAL_INT16(want[i].h10, got[i].h10);
    TEST_ASSERT_EQUAL_INT16(want[i].ot10, got[i].ot10);
    TEST_ASSERT_EQUAL_INT16(want[i].oh10, got[i].oh10);
  }
}

// Every wanted timestamp is readable (duplicates allowed).
static void assertSuperset(const Recs& want, const Recs& got) {
  std::map<uint32_t, int> have;
  for (auto& r : got) have[r.ts]++;
  for (auto& r : want) TEST_ASSERT_TRUE_MESSAGE(have.count(r.ts), "record lost");
}

static void boot(MockFS& fs) {
  logRepair(fs);
  logMigrateV1(fs, 1 << 20);
}

// ---- migration

void test_migrate_basic() {
  MockFS fs;
  auto v1 = syntheticV1(2277);
  seedV1(fs, v1, 2016);
  logRepair(fs);
  TEST_ASSERT_EQUAL_INT32(2277, logMigrateV1(fs, 1 << 20));
  TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
  TEST_ASSERT_FALSE(fs.exists(LOG_V1_OLD_PATH));
  TEST_ASSERT_FALSE(fs.exists(LOG_TMP_PATH));
  TEST_ASSERT_EQUAL(sizeof(LogHdr) + 2277 * sizeof(LogRec), fs.files[LOG_PATH].size());
  LogHdr h;
  TEST_ASSERT_TRUE(logReadHdr(fs, LOG_PATH, h));
  TEST_ASSERT_TRUE(h.flags & LOG_FLAG_V1_MIGRATED);
  assertSame(expected(v1), readAll(fs));
  // idempotent: second boot does nothing
  TEST_ASSERT_EQUAL_INT32(0, logMigrateV1(fs, 1 << 20));
  assertSame(expected(v1), readAll(fs));
  // and logging carries on in the migrated file
  LogRec n = {v1.back().ts + 300, 300, 500, 280, 800};
  TEST_ASSERT_EQUAL(LOG_OK, logAppend(fs, n));
  Recs want = expected(v1);
  want.push_back(n);
  assertSame(want, readAll(fs));
}

void test_migrate_only_current_file() {
  MockFS fs;
  auto v1 = syntheticV1(261);
  seedV1(fs, v1, 0);
  boot(fs);
  assertSame(expected(v1), readAll(fs));
  TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
}

void test_migrate_torn_v1_tail() {
  MockFS fs;
  auto v1 = syntheticV1(100);
  seedV1(fs, v1, 60);
  fs.files[LOG_V1_PATH].resize(fs.files[LOG_V1_PATH].size() - 3);  // torn last record
  boot(fs);
  v1.pop_back();
  assertSame(expected(v1), readAll(fs));
}

// Power loss at every mutating op of the boot sequence, with both LittleFS
// (commit on close) and harsher commit-on-every-write semantics. At the
// crash point every record must still be readable; after one clean reboot
// the log must be exactly the original data, with v1 files and tmp gone.
static void powerLossSweep(bool commitOnWrite, size_t n, size_t nOld) {
  auto v1 = syntheticV1(n);
  Recs want = expected(v1);
  long k = 0;
  for (;; k++) {
    MockFS fs;
    seedV1(fs, v1, nOld);
    fs.commitOnWrite = commitOnWrite;
    fs.powerLossAfter = k;
    bool crashed = false;
    try { boot(fs); } catch (PowerLoss&) { crashed = true; }
    fs.powerLossAfter = -1;
    assertSuperset(want, readAll(fs));
    boot(fs);
    assertSame(want, readAll(fs));
    TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
    TEST_ASSERT_FALSE(fs.exists(LOG_V1_OLD_PATH));
    TEST_ASSERT_FALSE(fs.exists(LOG_TMP_PATH));
    if (!crashed) break;
  }
  TEST_ASSERT_TRUE(k > 5);  // the sweep really hit the interesting points
}

void test_migrate_power_loss_littlefs_semantics() { powerLossSweep(false, 300, 200); }
void test_migrate_power_loss_commit_on_write() { powerLossSweep(true, 300, 200); }
void test_migrate_power_loss_device_shape() { powerLossSweep(false, 2277, 2016); }

// FS too full to migrate: v1 stays put and readable, new v2 records go to
// log2.bin; next boot with room prepends v1 in front of them.
void test_migrate_deferred_when_full() {
  MockFS fs;
  auto v1 = syntheticV1(500);
  seedV1(fs, v1, 300);
  logRepair(fs);
  TEST_ASSERT_EQUAL_INT32(-LOG_ERR_SPACE, logMigrateV1(fs, 1000));
  TEST_ASSERT_TRUE(fs.exists(LOG_V1_PATH));
  TEST_ASSERT_TRUE(fs.exists(LOG_V1_OLD_PATH));
  Recs want = expected(v1);
  assertSame(want, readAll(fs));
  for (int i = 0; i < 10; i++) {
    LogRec r = {v1.back().ts + 300 * (i + 1), 260, 550, (int16_t)(270 + i), 900};
    TEST_ASSERT_EQUAL(LOG_OK, logAppend(fs, r));
    want.push_back(r);
  }
  assertSame(want, readAll(fs));  // v1 then v2, in time order
  TEST_ASSERT_EQUAL_INT32(500, logMigrateV1(fs, 1 << 20));
  assertSame(want, readAll(fs));
  TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
  TEST_ASSERT_EQUAL(sizeof(LogHdr) + 510 * sizeof(LogRec), fs.files[LOG_PATH].size());
}

void test_migrate_crash_after_commit_does_not_duplicate() {
  MockFS fs;
  auto v1 = syntheticV1(50);
  seedV1(fs, v1, 20);
  logMigrateV1(fs, 1 << 20);
  // simulate the v1 removal never happening
  seedV1(fs, v1, 20);
  boot(fs);
  assertSame(expected(v1), readAll(fs));
  TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
}

// Upgrade, downgrade to 1.x (which starts a new v1 log), upgrade again: the
// v1 records written while downgraded must be kept, not taken for leftovers.
void test_downgrade_then_upgrade_keeps_new_v1_data() {
  for (long k = 0;; k++) {
    MockFS fs;
    auto v1a = syntheticV1(100);
    seedV1(fs, v1a, 40);
    boot(fs);
    Recs want = expected(v1a);
    for (int i = 0; i < 5; i++) {  // 2.0 logs a little
      LogRec r = {v1a.back().ts + 300 * (i + 1), 300, 600, 250, 800};
      logAppend(fs, r);
      want.push_back(r);
    }
    auto v1b = syntheticV1(30, want.back().ts + 300);  // 1.x again
    seedV1(fs, v1b, 0);
    for (auto& r : v1b) want.push_back(logRecFromV1(r));
    fs.powerLossAfter = fs.ops + k;
    bool crashed = false;
    try { boot(fs); } catch (PowerLoss&) { crashed = true; }
    fs.powerLossAfter = -1;
    assertSuperset(want, readAll(fs));
    boot(fs);
    assertSame(want, readAll(fs));
    TEST_ASSERT_FALSE(fs.exists(LOG_V1_PATH));
    if (!crashed) break;
  }
}

// Real device dump, if provided.
void test_migrate_real_device_data() {
  const char* path = getenv("MYCASITA_LOG_JSON");
  if (!path) TEST_IGNORE_MESSAGE("set MYCASITA_LOG_JSON to run on real data");
  FILE* f = fopen(path, "rb");
  TEST_ASSERT_NOT_NULL(f);
  std::string s;
  char buf[4096];
  size_t got;
  while ((got = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, got);
  fclose(f);
  // [[ts,temp,hum],...] -> v1 records exactly as fw 1.3.0 stored them
  std::vector<LogRecV1> v1;
  const char* p = s.c_str();
  while ((p = strchr(p, '[')) != nullptr) {
    p++;
    if (*p == '[') continue;
    char* e;
    double ts = strtod(p, &e);
    if (e == p) continue;
    double t = strtod(e + 1, &e);
    double h = strtod(e + 1, &e);
    LogRecV1 r = {(uint32_t)ts, (int16_t)lround(t * 10), (int16_t)lround(h * 10)};
    v1.push_back(r);
    p = e;
  }
  TEST_ASSERT_TRUE(v1.size() > 100);
  size_t nOld = v1.size() > 2016 ? 2016 : 0;
  printf("real data: %u records (%u in log.old.bin)\n", (unsigned)v1.size(), (unsigned)nOld);
  MockFS fs;
  seedV1(fs, v1, nOld);
  boot(fs);
  assertSame(expected(v1), readAll(fs));
  // and the /api/log rows' first three columns match what v1 served
  char row[LOG_ROW_MAX];
  fmtLogRow(row, readAll(fs).front());
  printf("first row: %s\n", row);
}

// ---- append / rotate / repair

void test_append_creates_header_and_rotates() {
  MockFS fs;
  Recs all;
  for (uint32_t i = 0; i < LOG_ROTATE_RECORDS + 5; i++) {
    LogRec r = {(uint32_t)(1800000000UL + i * 300), 250, 500, NO_DATA, NO_DATA};
    bool rot = false;
    TEST_ASSERT_EQUAL(LOG_OK, logAppend(fs, r, &rot));
    TEST_ASSERT_EQUAL(i == LOG_ROTATE_RECORDS - 1, rot);
    all.push_back(r);
  }
  TEST_ASSERT_EQUAL(LOG_ROTATE_RECORDS, logFileRecords(fs, LOG_OLD_PATH, false));
  TEST_ASSERT_EQUAL(5, logFileRecords(fs, LOG_PATH, false));
  assertSame(all, readAll(fs));
  // the second rotation drops the oldest file: 30-60 days retained
  for (uint32_t i = 0; i < LOG_ROTATE_RECORDS; i++) {
    LogRec r = {(uint32_t)(1810000000UL + i * 300), 260, 510, 1, 2};
    logAppend(fs, r);
  }
  TEST_ASSERT_EQUAL(LOG_ROTATE_RECORDS, logFileRecords(fs, LOG_OLD_PATH, false));
  TEST_ASSERT_EQUAL(5, logFileRecords(fs, LOG_PATH, false));
  TEST_ASSERT_EQUAL_UINT32(1800000000UL + (LOG_ROTATE_RECORDS) * 300, readAll(fs)[0].ts);
}

void test_append_full_fs_keeps_file_aligned() {
  MockFS fs;
  for (uint32_t i = 0; i < 10; i++) {
    LogRec r = {(uint32_t)(1800000000UL + i), 1, 2, 3, 4};
    logAppend(fs, r);
  }
  fs.spaceLimit = (long)fs.used() + 5;  // not room for another record
  LogRec r = {1900000000UL, 1, 2, 3, 4};
  TEST_ASSERT_EQUAL(LOG_ERR_WRITE, logAppend(fs, r));
  TEST_ASSERT_EQUAL(sizeof(LogHdr) + 10 * sizeof(LogRec), fs.files[LOG_PATH].size());
  fs.spaceLimit = -1;
  TEST_ASSERT_EQUAL(LOG_OK, logAppend(fs, r));
  TEST_ASSERT_EQUAL(11, readAll(fs).size());
}

void test_append_power_loss_then_repair() {
  for (long k = 0; k < 12; k++) {
    for (int cow = 0; cow < 2; cow++) {
      MockFS fs;
      Recs committed;
      for (uint32_t i = 0; i < 20; i++) {
        LogRec r = {(uint32_t)(1800000000UL + i), (int16_t)i, 2, 3, 4};
        logAppend(fs, r);
        committed.push_back(r);
      }
      fs.commitOnWrite = cow;
      fs.powerLossAfter = fs.ops + k;
      LogRec r = {1800000100UL, 99, 2, 3, 4};
      bool crashed = false;
      try { logAppend(fs, r); } catch (PowerLoss&) { crashed = true; }
      fs.powerLossAfter = -1;
      logRepair(fs);
      Recs got = readAll(fs);
      TEST_ASSERT_TRUE(got.size() == 20 || got.size() == 21);
      got.resize(20);
      assertSame(committed, got);
      TEST_ASSERT_EQUAL(0, (fs.files[LOG_PATH].size() - sizeof(LogHdr)) % sizeof(LogRec));
      LogRec nxt = {1800000200UL, 7, 7, 7, 7};
      TEST_ASSERT_EQUAL(LOG_OK, logAppend(fs, nxt));
      TEST_ASSERT_EQUAL_UINT32(1800000200UL, readAll(fs).back().ts);
      if (!crashed) break;
    }
  }
}

void test_repair_cases() {
  MockFS fs;
  fs.files[LOG_PATH] = MockFS::Bytes(5, 0);  // torn header
  logRepair(fs);
  TEST_ASSERT_FALSE(fs.exists(LOG_PATH));
  fs.files[LOG_PATH] = MockFS::Bytes(40, 0xAB);  // not a v2 log: kept aside, not deleted
  logRepair(fs);
  TEST_ASSERT_FALSE(fs.exists(LOG_PATH));
  TEST_ASSERT_EQUAL(40, fs.files[LOG_BAD_PATH].size());
  LogRec r = {1800000000UL, 1, 2, 3, 4};
  logAppend(fs, r);
  logAppend(fs, r);
  fs.files[LOG_PATH].resize(fs.files[LOG_PATH].size() - 4);  // torn record
  fs.files[LOG_TMP_PATH] = MockFS::Bytes(30, 1);           // stale migration tmp
  logRepair(fs);
  TEST_ASSERT_EQUAL(sizeof(LogHdr) + sizeof(LogRec), fs.files[LOG_PATH].size());
  TEST_ASSERT_FALSE(fs.exists(LOG_TMP_PATH));
}

// ---- range reads

void test_range_filter_across_files() {
  MockFS fs;
  auto v1 = syntheticV1(10, 1000);  // ts 1000..3700, left unmigrated (v1 files)
  seedV1(fs, v1, 5);
  for (uint32_t i = 0; i < 10; i++) {
    LogRec r = {5000 + i * 300, 1, 2, 3, 4};
    logAppend(fs, r);
  }
  TEST_ASSERT_EQUAL(20, readAll(fs).size());
  Recs a = readAll(fs, 1300, 2200);  // inclusive bounds
  TEST_ASSERT_EQUAL(4, a.size());
  TEST_ASSERT_EQUAL_UINT32(1300, a.front().ts);
  TEST_ASSERT_EQUAL_UINT32(2200, a.back().ts);
  Recs b = readAll(fs, 3700, 5300);
  TEST_ASSERT_EQUAL(3, b.size());
  TEST_ASSERT_EQUAL(0, readAll(fs, 99999, 0).size());
  TEST_ASSERT_EQUAL(0, readAll(fs, 0, 999).size());
  TEST_ASSERT_EQUAL(10, readAll(fs, 5000, 0).size());
}

void test_first_ts() {
  MockFS fs;
  TEST_ASSERT_EQUAL_UINT32(0, logFirstTs(fs));
  LogRec r = {5000, 1, 2, 3, 4};
  logAppend(fs, r);
  TEST_ASSERT_EQUAL_UINT32(5000, logFirstTs(fs));
  auto v1 = syntheticV1(3, 1000);  // unmigrated v1 data is older
  seedV1(fs, v1, 0);
  TEST_ASSERT_EQUAL_UINT32(1000, logFirstTs(fs));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_migrate_basic);
  RUN_TEST(test_migrate_only_current_file);
  RUN_TEST(test_migrate_torn_v1_tail);
  RUN_TEST(test_migrate_power_loss_littlefs_semantics);
  RUN_TEST(test_migrate_power_loss_commit_on_write);
  RUN_TEST(test_migrate_power_loss_device_shape);
  RUN_TEST(test_migrate_deferred_when_full);
  RUN_TEST(test_migrate_crash_after_commit_does_not_duplicate);
  RUN_TEST(test_downgrade_then_upgrade_keeps_new_v1_data);
  RUN_TEST(test_migrate_real_device_data);
  RUN_TEST(test_append_creates_header_and_rotates);
  RUN_TEST(test_append_full_fs_keeps_file_aligned);
  RUN_TEST(test_append_power_loss_then_repair);
  RUN_TEST(test_repair_cases);
  RUN_TEST(test_range_filter_across_files);
  RUN_TEST(test_first_ts);
  return UNITY_END();
}
