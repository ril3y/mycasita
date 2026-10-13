// Sunrise/sunset (src/sun.h). Reference times are from the astral library
// (an independent implementation); Orlando also matches timeanddate.com
// (2026-10-13: sunrise 07:25, sunset 18:58 EDT).
#include <unity.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <vector>
#include "sun.h"

void setUp() {}
void tearDown() {}

static std::vector<SunEvt> gen(double lat, double lon, uint32_t since, uint32_t until) {
  std::vector<SunEvt> v;
  SunEvents s(lat, lon, since, until);
  SunEvt e;
  while (s.next(e)) v.push_back(e);
  return v;
}

// Some event of the given kind within +-120 s of ref (searched +-1 day).
static void expectNear(const char* name, double lat, double lon, uint32_t ref, bool rise) {
  auto v = gen(lat, lon, ref - 86400, ref + 86400);
  long best = 1L << 30;
  for (auto& e : v)
    if (e.rise == rise) {
      long d = labs((long)e.ts - (long)ref);
      if (d < best) best = d;
    }
  char msg[96];
  snprintf(msg, sizeof(msg), "%s %s off by %ld s", name, rise ? "sunrise" : "sunset", best);
  TEST_ASSERT_TRUE_MESSAGE(best <= 120, msg);
}

void test_known_values() {
  struct { const char* n; double lat, lon; uint32_t rise, set; } c[] = {
      {"Orlando", 28.54, -81.38, 1791890721UL, 1791932257UL},
      {"Tampa", 27.9506, -82.4572, 1782038066UL, 1782001725UL},
      {"London", 51.5074, -0.1278, 1797840246UL, 1797868383UL},
      {"Sydney", -33.8688, 151.2093, 1768503640UL, 1768468125UL},
      {"Reykjavik", 64.1466, -21.9426, 1773991739UL, 1774035782UL},
      {"Honolulu", 21.3069, -157.8583, 1783180463UL, 1783142247UL},
      {"Auckland", -36.8485, 174.7633, 1788288075UL, 1788242404UL},
      {"Anchorage", 61.2181, -149.9003, 1793554119UL, 1793498362UL},
  };
  for (auto& x : c) {
    expectNear(x.n, x.lat, x.lon, x.rise, true);
    expectNear(x.n, x.lat, x.lon, x.set, false);
  }
}

void test_orlando_day_event() {
  int64_t t;
  int32_t day = 1791890721L / 86400;  // 2026-10-13
  TEST_ASSERT_TRUE(sunEvent(day, 28.54, -81.38, true, &t));
  TEST_ASSERT_INT64_WITHIN(120, 1791890721LL, t);
  TEST_ASSERT_TRUE(sunEvent(day, 28.54, -81.38, false, &t));
  TEST_ASSERT_INT64_WITHIN(120, 1791932257LL, t);
}

void test_polar_no_event() {
  int64_t t = 12345;
  int32_t dec21 = 1797840246L / 86400, jun21 = 1782038066L / 86400;
  // Svalbard: polar night in December, midnight sun in June
  TEST_ASSERT_FALSE(sunEvent(dec21, 78.22, 15.65, true, &t));
  TEST_ASSERT_FALSE(sunEvent(dec21, 78.22, 15.65, false, &t));
  TEST_ASSERT_FALSE(sunEvent(jun21, 78.22, 15.65, true, &t));
  TEST_ASSERT_FALSE(sunEvent(jun21, -89.9, 0, true, &t));  // South Pole, polar night
  TEST_ASSERT_EQUAL(0, gen(78.22, 15.65, 1797840246UL - 5 * 86400, 1797840246UL + 5 * 86400).size());
  // but a normal day there in March still works
  TEST_ASSERT_EQUAL(2, gen(78.22, 15.65, 1773964800UL, 1773964800UL + 86399).size());
}

void test_sequence_alternates_and_is_ordered() {
  const double places[][2] = {{28.54, -81.38}, {-36.85, 174.76}, {21.31, -157.86}, {64.15, -21.94}};
  for (auto& p : places) {
    uint32_t a = 1789000000UL, b = a + 60 * 86400;
    auto v = gen(p[0], p[1], a, b);
    TEST_ASSERT_TRUE(v.size() >= 118 && v.size() <= 122);
    for (size_t i = 0; i < v.size(); i++) {
      TEST_ASSERT_TRUE(v[i].ts >= a && v[i].ts <= b);
      if (i) {
        TEST_ASSERT_TRUE(v[i].ts > v[i - 1].ts);
        TEST_ASSERT_TRUE(v[i].rise != v[i - 1].rise);  // rise, set, rise, ...
        TEST_ASSERT_TRUE(v[i].ts - v[i - 1].ts < 86400);
      }
    }
  }
}

// Near the date line and wherever sunset falls after 00:00 UTC: across a
// multi-day range every LOCAL solar day has exactly one sunrise and one
// sunset (no duplicates or gaps from the UTC-day bookkeeping).
void test_date_line_and_utc_day_edges() {
  const double places[][2] = {
      {-18.14, 178.44},  // Suva, Fiji: just west of the date line
      {-14.27, -170.70}, // Pago Pago: just east of it
      {51.88, 179.9},    // Aleutians, east side of the line
      {51.88, -179.9},
      {21.31, -157.86},  // Honolulu: sunset ~05:00 UTC the next UTC day
      {28.54, -81.38},   // Orlando: sunset ~23:00-00:30 UTC
  };
  for (auto& p : places) {
    uint32_t a = 1788000000UL, b = a + 30 * 86400;
    auto v = gen(p[0], p[1], a, b);
    std::map<long, int> rises, sets;
    for (auto& e : v) {
      long localDay = (long)floor(((double)e.ts + p[1] / 15.0 * 3600.0) / 86400.0);
      (e.rise ? rises : sets)[localDay]++;
    }
    long d0 = (long)floor(((double)a + p[1] / 15.0 * 3600.0) / 86400.0) + 1;
    for (long d = d0; d < d0 + 28; d++) {  // full local days inside the range
      char msg[64];
      snprintf(msg, sizeof(msg), "lon %.2f local day %ld", p[1], d);
      TEST_ASSERT_EQUAL_INT_MESSAGE(1, rises[d], msg);
      TEST_ASSERT_EQUAL_INT_MESSAGE(1, sets[d], msg);
    }
    for (size_t i = 1; i < v.size(); i++) {
      TEST_ASSERT_TRUE(v[i].ts > v[i - 1].ts);
      TEST_ASSERT_TRUE(v[i].rise != v[i - 1].rise);
    }
  }
}

void test_range_bounds() {
  // exactly one sunrise in a window around it; nothing in an empty range
  auto v = gen(28.54, -81.38, 1791890721UL - 600, 1791890721UL + 600);
  TEST_ASSERT_EQUAL(1, v.size());
  TEST_ASSERT_TRUE(v[0].rise);
  TEST_ASSERT_EQUAL(0, gen(28.54, -81.38, 2000, 1000).size());
  TEST_ASSERT_EQUAL(0, gen(28.54, -81.38, 1791890721UL + 600, 1791890721UL + 3600).size());
}

void test_json() {
  char b[96];
  SunEvt e = {1791890721UL, true};
  fmtSunEventJson(b, sizeof(b), e);
  TEST_ASSERT_EQUAL_STRING("{\"id\":null,\"ts\":1791890721,\"kind\":\"sunrise\",\"text\":\"Sunrise\"}", b);
  e.rise = false;
  fmtSunEventJson(b, sizeof(b), e);
  TEST_ASSERT_EQUAL_STRING("{\"id\":null,\"ts\":1791890721,\"kind\":\"sunset\",\"text\":\"Sunset\"}", b);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_known_values);
  RUN_TEST(test_orlando_day_event);
  RUN_TEST(test_polar_no_event);
  RUN_TEST(test_sequence_alternates_and_is_ordered);
  RUN_TEST(test_date_line_and_utc_day_edges);
  RUN_TEST(test_range_bounds);
  RUN_TEST(test_json);
  return UNITY_END();
}
