/* Python calendar libraries share datetime objects, Gregorian ordinals and offsets.
 * Keep month clamping separate from elapsed day and clock arithmetic. */
static int calendar_field(Value obj, const char *key, int fallback) {
  if (py_absent(obj)) {
    return fallback;
  }
  Value v = zx_get(obj, key);
  if (py_absent(v)) {
    return fallback;
  }
  double x = zx_number(v);
  if (!(x >= -1000000000 && x <= 1000000000 && floor(x) == x)) {
    py_throw("ValueError", "expected an integer calendar field");
  }
  return (int)x;
}

#include "dateutil_relative.h"

static Value apply_relative(Value self, Value delta, int sign) {
  int relative = zx_truth(zx_get(delta, "$relative"));
  if (relative) {
    delta = du_normalized(delta, zx_array());
  }
  int y = calendar_field(delta, "year", calendar_field(self, "year", 0));
  int m = calendar_field(delta, "month", calendar_field(self, "month", 0));
  int d = calendar_field(delta, "day", calendar_field(self, "day", 0));
  long long months = 12LL * y + m - 1 +
                     sign * (12LL * calendar_field(delta, "years", 0) +
                             calendar_field(delta, "months", 0));
  if (months < 12 || months >= 120000) {
    py_throw("ValueError", "year out of range");
  }
  y = months / 12;
  m = months % 12 + 1;
  int last = ziran_days_in_month(y, m);
  if (d > last) {
    d = last;
  }
  check_date(y, m, d);
  long long days = sign * (7LL * (relative ? 0 : calendar_field(delta, "weeks", 0)) +
                           calendar_field(delta, "days", 0));
  if (m > 2 && ziran_is_leap_year(y)) {
    days += calendar_field(delta, "leapdays", 0);
  }
  long long seconds = 3600LL * calendar_field(delta, "hours", 0) +
                      60LL * calendar_field(delta, "minutes", 0) +
                      calendar_field(delta, "seconds", 0);
  int us = calendar_field(delta, "microseconds", 0);
  int timed =
      zx_truth(zx_get(self, "_dt")) || seconds || us ||
      !py_absent(zx_get(delta, "hour")) || !py_absent(zx_get(delta, "minute")) ||
      !py_absent(zx_get(delta, "second")) || !py_absent(zx_get(delta, "microsecond"));
  long long ord = ziran_ymd_to_ord(y, m, d) + days;
  long long clock = 0;
  if (timed) {
    int h = calendar_field(delta, "hour", calendar_field(self, "hour", 0)),
        mi = calendar_field(delta, "minute", calendar_field(self, "minute", 0)),
        s = calendar_field(delta, "second", calendar_field(self, "second", 0)),
        u = calendar_field(delta, "microsecond",
                           calendar_field(self, "microsecond", 0));
    check_time(h, mi, s, u);
    clock = ((h * 3600LL + mi * 60 + s) + sign * seconds) * 1000000LL + u + sign * us;
    long long carry = floor_div(clock, 86400000000LL);
    ord += carry;
    clock -= carry * 86400000000LL;
  }
  checked_ordinal(ord, &y, &m, &d);
  Value weekday = zx_get(delta, "weekday");
  if (!py_absent(weekday)) {
    int number = zx_equal(zxv_typeof(weekday), "number");
    int target = calendar_field(number ? delta : weekday, "weekday", 0);
    int nth = number ? 1 : calendar_field(weekday, "n", 1);
    if (target < 0 || target > 6) {
      py_throw("ValueError", "invalid weekday");
    }
    int direction = nth < 0 ? -1 : 1;
    long long distance = (direction * (target - ziran_weekday_of(y, m, d)) + 7) % 7;
    if (nth) {
      distance += 7LL * (nth * direction - 1);
    }
    checked_ordinal(ord + direction * distance, &y, &m, &d);
  }
  if (!timed) {
    return make_date(y, m, d);
  }
  Value tz = zx_get(self, "tzinfo");
  return make_datetime(y, m, d, clock / 3600000000LL, clock / 60000000 % 60,
                       clock / 1000000 % 60, clock % 1000000,
                       py_absent(tz) ? zx_null() : tz);
}

#include "pendulum.h"
#include "dateutil.h"
