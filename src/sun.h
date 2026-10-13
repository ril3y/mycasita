#pragma once
// Sunrise/sunset from latitude/longitude: NOAA solar position algorithm
// (Meeus-based, as in the NOAA Solar Calculator) with the standard -0.833 deg
// zenith correction for refraction and the solar disc. Pure math, no Arduino
// dependencies (unit-tested natively); accurate to about a minute below the
// polar circles. Computed on demand, so it covers any historic range.
#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const double SUN_ZENITH_DEG = 90.833;

inline double sunRad(double d) { return d * M_PI / 180.0; }
inline double sunDeg(double r) { return r * 180.0 / M_PI; }

// Julian centuries since J2000.0 for a unix time (seconds, UTC).
inline double sunJulianCent(double unixS) {
  return (unixS / 86400.0 + 2440587.5 - 2451545.0) / 36525.0;
}

// Equation of time (minutes) and solar declination (degrees) at t.
inline void sunEqTimeDecl(double t, double* eqTimeMin, double* declDeg) {
  double L0 = fmod(280.46646 + t * (36000.76983 + 0.0003032 * t), 360.0);
  double M = 357.52911 + t * (35999.05029 - 0.0001537 * t);
  double e = 0.016708634 - t * (0.000042037 + 0.0000001267 * t);
  double m = sunRad(M);
  double C = sin(m) * (1.914602 - t * (0.004817 + 0.000014 * t)) +
             sin(2 * m) * (0.019993 - 0.000101 * t) + sin(3 * m) * 0.000289;
  double omega = sunRad(125.04 - 1934.136 * t);
  double lambda = sunRad(L0 + C - 0.00569 - 0.00478 * sin(omega));
  double eps0 = 23.0 + (26.0 + (21.448 - t * (46.815 + t * (0.00059 - t * 0.001813))) / 60.0) / 60.0;
  double eps = sunRad(eps0 + 0.00256 * cos(omega));
  *declDeg = sunDeg(asin(sin(eps) * sin(lambda)));
  double y = tan(eps / 2) * tan(eps / 2);
  double l0 = sunRad(L0);
  double E = y * sin(2 * l0) - 2 * e * sin(m) + 4 * e * y * sin(m) * cos(2 * l0) -
             0.5 * y * y * sin(4 * l0) - 1.25 * e * e * sin(2 * m);
  *eqTimeMin = 4.0 * sunDeg(E);
}

// Sunrise (rise=true) or sunset for UTC day `day` (days since 1970-01-01),
// as unix seconds. Longitude east-positive. The result can fall on the
// neighbouring UTC date far from Greenwich. False if the sun doesn't rise or
// set that day (polar day/night).
inline bool sunEvent(int32_t day, double lat, double lon, bool rise, int64_t* unixOut) {
  double minutes = 720.0 - 4.0 * lon;  // first guess: solar noon, refined below
  for (int pass = 0; pass < 3; pass++) {
    double eqTime, decl;
    sunEqTimeDecl(sunJulianCent(day * 86400.0 + minutes * 60.0), &eqTime, &decl);
    double phi = sunRad(lat), d = sunRad(decl);
    double cosHa = cos(sunRad(SUN_ZENITH_DEG)) / (cos(phi) * cos(d)) - tan(phi) * tan(d);
    if (cosHa > 1.0 || cosHa < -1.0 || isnan(cosHa)) return false;
    double ha = sunDeg(acos(cosHa));
    minutes = 720.0 - 4.0 * (lon + (rise ? ha : -ha)) - eqTime;
  }
  *unixOut = (int64_t)day * 86400 + (int64_t)llround(minutes * 60.0);
  return true;
}

struct SunEvt {
  uint32_t ts;
  bool rise;
};

// Sunrises and sunsets with ts in [since, until], in time order, generated a
// UTC day at a time (no storage). Each day yields at most one of each.
class SunEvents {
 public:
  SunEvents(double lat, double lon, uint32_t since, uint32_t until)
      : lat_(lat), lon_(lon), since_(since), until_(until),
        day_((int32_t)(since / 86400) - 1), lastDay_((int32_t)(until / 86400) + 1) {}

  bool next(SunEvt& out) {
    while (true) {
      while (n_ > 0) {
        SunEvt e = buf_[0];
        buf_[0] = buf_[1];
        n_--;
        if (e.ts < since_ || e.ts > until_) continue;
        out = e;
        return true;
      }
      if (since_ > until_ || day_ > lastDay_) return false;
      fill(day_++);
    }
  }

 private:
  void fill(int32_t day) {
    n_ = 0;
    for (int k = 0; k < 2; k++) {
      int64_t t;
      if (sunEvent(day, lat_, lon_, k == 0, &t) && t >= 0 && t <= 0xFFFFFFFFLL) {
        buf_[n_].ts = (uint32_t)t;
        buf_[n_].rise = k == 0;
        n_++;
      }
    }
    if (n_ == 2 && buf_[1].ts < buf_[0].ts) {
      SunEvt s = buf_[0];
      buf_[0] = buf_[1];
      buf_[1] = s;
    }
  }
  double lat_, lon_;
  uint32_t since_, until_;
  int32_t day_, lastDay_;
  SunEvt buf_[2];
  int n_ = 0;
};

// {"id":null,"ts":1791890721,"kind":"sunrise","text":"Sunrise"}
inline size_t fmtSunEventJson(char* out, size_t cap, const SunEvt& e) {
  int n = snprintf(out, cap, "{\"id\":null,\"ts\":%lu,\"kind\":\"%s\",\"text\":\"%s\"}",
                   (unsigned long)e.ts, e.rise ? "sunrise" : "sunset", e.rise ? "Sunrise" : "Sunset");
  return n < 0 ? 0 : (size_t)n;
}
