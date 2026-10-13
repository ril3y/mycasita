#pragma once
// Psychrometrics. Pure math, no Arduino dependencies (unit-tested natively).
#include <math.h>
#include <stdint.h>

// Magnus coefficients (Sonntag 1990 / WMO), good to ~0.1 degC over -45..60 degC.
static const float MAGNUS_A = 17.62f;
static const float MAGNUS_B = 243.12f;  // degC

// Dew point in degC from temperature (degC) and relative humidity (%).
// Returns NAN for missing/invalid input (rh <= 0 or > 100.5, NAN inputs).
inline float dewPointC(float tC, float rh) {
  if (isnan(tC) || isnan(rh) || rh <= 0.0f || rh > 100.5f) return NAN;
  if (rh > 100.0f) rh = 100.0f;
  float g = logf(rh / 100.0f) + MAGNUS_A * tC / (MAGNUS_B + tC);
  return MAGNUS_B * g / (MAGNUS_A - g);
}

// Same, on the x10 fixed-point values stored in the log. INT16_MIN = missing.
inline int16_t dewPoint10(int16_t t10, int16_t h10) {
  if (t10 == INT16_MIN || h10 == INT16_MIN) return INT16_MIN;
  float d = dewPointC(t10 / 10.0f, h10 / 10.0f);
  if (isnan(d)) return INT16_MIN;
  return (int16_t)lroundf(d * 10.0f);
}
