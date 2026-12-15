#include "../time/gregorian.h"
#include "../python/py_common.h"
#include <zx.h>

static int integer_arg(Value args, int index) {
  Value v = zx_get(args, index);
  double n = zx_number(v);
  if (!zxv_is_number(v) || !isfinite(n) || n != floor(n) || fabs(n) > 2147483647) {
    py_throw("TypeError", "expected an integer in calendar range");
  }
  return (int)n;
}

static Value leap(Value mode, Value args) {
  int count = zx_truth(mode) ? 2 : 1;
  if (zx_length(args) != count) {
    py_throw("TypeError", "invalid calendar argument count");
  }
  int y = integer_arg(args, 0);
  if (count == 1) {
    return zx_bool(ziran_is_leap_year(y));
  }
  double first = (double)y - 1, last = (double)integer_arg(args, 1) - 1;
  return zx(floor(last / 4) - floor(first / 4) - floor(last / 100) +
            floor(first / 100) + floor(last / 400) - floor(first / 400));
}

static Value calendar_month(Value mode, Value args) {
  int op = (int)zx_number(mode);
  if (zx_length(args) != (op == 0 ? 3 : 2)) {
    py_throw("TypeError", "invalid calendar argument count");
  }
  int year = integer_arg(args, 0), month = integer_arg(args, 1);
  if (month < 1 || month > 12) {
    py_throw("ValueError", "month must be in 1..12");
  }
  /* A Gregorian cycle is exactly 400 years, including its weekday pattern. */
  year = 2000 + year % 400;
  int days = ziran_days_in_month(year, month), first = ziran_weekday_of(year, month, 1);
  if (op == 0) {
    int day = integer_arg(args, 2);
    if (day < 1 || day > days) {
      py_throw("ValueError", "day is out of range for month");
    }
    return zx(ziran_weekday_of(year, month, day));
  }
  if (op == 1) {
    return py_tuple_from_array(zx_list(first, days));
  }
  Value weeks = zxv_array();
  for (int start = 1 - first; start <= days; start += 7) {
    Value week = zxv_array();
    for (int i = 0; i < 7; i++) {
      int day = start + i;
      zx_set(week, i, day < 1 || day > days ? 0 : day);
    }
    zx_set(weeks, zx_length(weeks), week);
  }
  return weeks;
}

static void zx_module_init(void) {
  zxv_export("isleap", zxv_bind(leap, zx_bool(0)), "(year: number) => boolean");
  zxv_export("leapdays", zxv_bind(leap, zx_bool(1)),
             "(y1: number, y2: number) => number");
  zxv_export("weekday", zxv_bind(calendar_month, zx(0)),
             "(year: number, month: number, day: number) => number");
  zxv_export("monthrange", zxv_bind(calendar_month, zx(1)),
             "(year: number, month: number) => [number, number]");
  zxv_export("monthcalendar", zxv_bind(calendar_month, zx(2)),
             "(year: number, month: number) => number[][]");
}
