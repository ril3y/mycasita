// Dew point math and log record formatting (src/psychro.h, src/logfmt.h).
#include <unity.h>
#include <math.h>
#include "psychro.h"
#include "logfmt.h"

void setUp() {}
void tearDown() {}

// Reference values: NOAA/WMO dew point calculators (Magnus-type), +-0.15 degC.
void test_dew_point_known_values() {
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 16.7f, dewPointC(25.0f, 60.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 22.0f, dewPointC(35.3f, 46.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 9.3f, dewPointC(20.0f, 50.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 23.9f, dewPointC(30.0f, 70.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.15f, -12.8f, dewPointC(-10.0f, 80.0f));
}

void test_dew_point_saturation_equals_temperature() {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, dewPointC(0.0f, 100.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 27.5f, dewPointC(27.5f, 100.0f));
  // DHT sensors can report slightly above 100 %: clamp rather than reject
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 27.5f, dewPointC(27.5f, 100.4f));
}

void test_dew_point_invalid_inputs() {
  TEST_ASSERT_TRUE(isnan(dewPointC(25.0f, 0.0f)));
  TEST_ASSERT_TRUE(isnan(dewPointC(25.0f, -3.0f)));
  TEST_ASSERT_TRUE(isnan(dewPointC(25.0f, 120.0f)));
  TEST_ASSERT_TRUE(isnan(dewPointC(NAN, 50.0f)));
  TEST_ASSERT_TRUE(isnan(dewPointC(25.0f, NAN)));
}

void test_dew_point_fixed_point() {
  TEST_ASSERT_EQUAL_INT16(167, dewPoint10(250, 600));
  TEST_ASSERT_EQUAL_INT16(NO_DATA, dewPoint10(NO_DATA, 600));
  TEST_ASSERT_EQUAL_INT16(NO_DATA, dewPoint10(250, NO_DATA));
  TEST_ASSERT_EQUAL_INT16(NO_DATA, dewPoint10(250, 0));
}

void test_fmt_tenths() {
  char b[8];
  struct { int16_t v; const char* s; } cases[] = {
      {0, "0.0"},     {5, "0.5"},       {-5, "-0.5"},          {253, "25.3"},
      {-123, "-12.3"}, {1000, "100.0"}, {32767, "3276.7"},     {-32767, "-3276.7"},
      {NO_DATA, "null"}};
  for (auto& c : cases) {
    size_t n = fmtTenths(b, c.v);
    TEST_ASSERT_EQUAL_STRING(c.s, b);
    TEST_ASSERT_EQUAL(strlen(c.s), n);
  }
}

void test_fmt_log_row() {
  char b[LOG_ROW_MAX];
  LogRec r = {1791238093UL, 250, 600, 301, 700};
  fmtLogRow(b, r);
  TEST_ASSERT_EQUAL_STRING("[1791238093,25.0,60.0,16.7,30.1,70.0,24.0]", b);
  LogRec m = {7, -5, 1000, NO_DATA, NO_DATA};
  fmtLogRow(b, m);
  TEST_ASSERT_EQUAL_STRING("[7,-0.5,100.0,-0.5,null,null,null]", b);
  LogRec w = {4294967295UL, -32767, -32767, -32767, -32767};
  size_t n = fmtLogRow(b, w);
  TEST_ASSERT_TRUE(n < LOG_ROW_MAX);
}

void test_v1_to_v2_conversion() {
  LogRecV1 a = {1791238093UL, 252, 480};
  LogRec r = logRecFromV1(a);
  TEST_ASSERT_EQUAL_UINT32(1791238093UL, r.ts);
  TEST_ASSERT_EQUAL_INT16(252, r.t10);
  TEST_ASSERT_EQUAL_INT16(480, r.h10);
  TEST_ASSERT_EQUAL_INT16(NO_DATA, r.ot10);
  TEST_ASSERT_EQUAL_INT16(NO_DATA, r.oh10);
  TEST_ASSERT_EQUAL(8, sizeof(LogRecV1));
  TEST_ASSERT_EQUAL(12, sizeof(LogRec));
  TEST_ASSERT_EQUAL(8, sizeof(LogHdr));
}

void test_header() {
  LogHdr h = makeLogHdr(LOG_FLAG_V1_MIGRATED);
  TEST_ASSERT_TRUE(logHdrValid(h));
  TEST_ASSERT_EQUAL_UINT16(LOG_FLAG_V1_MIGRATED, h.flags);
  TEST_ASSERT_EQUAL_MEMORY("MCLG", &h.magic, 4);
  LogHdr bad = h;
  bad.recSize = 8;
  TEST_ASSERT_FALSE(logHdrValid(bad));
  bad = h;
  bad.version = 3;
  TEST_ASSERT_FALSE(logHdrValid(bad));
  TEST_ASSERT_EQUAL(0, logRecCount(0));
  TEST_ASSERT_EQUAL(0, logRecCount(7));
  TEST_ASSERT_EQUAL(0, logRecCount(19));
  TEST_ASSERT_EQUAL(1, logRecCount(20));
  TEST_ASSERT_EQUAL(1, logRecCount(31));  // torn trailing record ignored
}

void test_parse_ts() {
  uint32_t v = 0;
  TEST_ASSERT_TRUE(parseTs("0", v));
  TEST_ASSERT_EQUAL_UINT32(0, v);
  TEST_ASSERT_TRUE(parseTs("1791238093", v));
  TEST_ASSERT_EQUAL_UINT32(1791238093UL, v);
  TEST_ASSERT_TRUE(parseTs("4294967295", v));
  TEST_ASSERT_EQUAL_UINT32(4294967295UL, v);
  TEST_ASSERT_FALSE(parseTs("4294967296", v));
  TEST_ASSERT_FALSE(parseTs("12345678901", v));
  TEST_ASSERT_FALSE(parseTs("", v));
  TEST_ASSERT_FALSE(parseTs(nullptr, v));
  TEST_ASSERT_FALSE(parseTs("-1", v));
  TEST_ASSERT_FALSE(parseTs("12a", v));
  TEST_ASSERT_FALSE(parseTs(" 12", v));
  TEST_ASSERT_FALSE(parseTs("1.5", v));
}

void test_ts_in_range() {
  TEST_ASSERT_TRUE(tsInRange(100, 0, 0));
  TEST_ASSERT_TRUE(tsInRange(100, 100, 100));  // inclusive both ends
  TEST_ASSERT_FALSE(tsInRange(99, 100, 0));
  TEST_ASSERT_FALSE(tsInRange(101, 0, 100));
  TEST_ASSERT_TRUE(tsInRange(4294967295UL, 5, 0));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_dew_point_known_values);
  RUN_TEST(test_dew_point_saturation_equals_temperature);
  RUN_TEST(test_dew_point_invalid_inputs);
  RUN_TEST(test_dew_point_fixed_point);
  RUN_TEST(test_fmt_tenths);
  RUN_TEST(test_fmt_log_row);
  RUN_TEST(test_v1_to_v2_conversion);
  RUN_TEST(test_header);
  RUN_TEST(test_parse_ts);
  RUN_TEST(test_ts_in_range);
  return UNITY_END();
}
