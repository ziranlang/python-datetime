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

static int first_weekday;

static Value week_start(Value set, Value args) {
  if (zx_length(args) != (zx_truth(set) ? 1 : 0)) {
    py_throw("TypeError", "invalid weekday argument count");
  }
  if (!zx_truth(set)) {
    return zx(first_weekday);
  }
  int day = integer_arg(args, 0);
  if (day < 0 || day > 6) {
    py_throw("ValueError", "weekday must be in 0..6");
  }
  first_weekday = day;
  return zxv_null();
}

static Value timegm(Value context, Value args) {
  (void)context;
  if (zx_length(args) != 1) {
    py_throw("TypeError", "timegm expects a time tuple");
  }
  Value input = zx_get(args, 0);
  if (zx_length(input) < 6) {
    py_throw("ValueError", "timegm requires six fields");
  }
  int year = integer_arg(input, 0), month = integer_arg(input, 1);
  if (year < 1 || year > 9999 || month < 1 || month > 12) {
    py_throw("ValueError", "invalid year or month");
  }
  double days = ziran_days_from_civil(year, month, 1) + integer_arg(input, 2) - 1;
  return zx(((days * 24 + integer_arg(input, 3)) * 60 + integer_arg(input, 4)) * 60 +
            integer_arg(input, 5));
}

/* The tuple prints the Day name while unpacking gives its numeric value.
 * The other field (month length) is always in 28..31. */
static Value range_repr(Value value) {
  static const char *const days[] = {
      "calendar.MONDAY", "calendar.TUESDAY",  "calendar.WEDNESDAY", "calendar.THURSDAY",
      "calendar.FRIDAY", "calendar.SATURDAY", "calendar.SUNDAY"};
  int n = (int)zx_number(value);
  return n >= 0 && n < 7 ? zxv_string(days[n]) : zxv_to_string(value);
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
    Value result = py_tuple_from_array(zx_list(first, days));
    zxv_set(result, zxv_string("$itemRepr"), zxv_callback(range_repr));
    return result;
  }
  first = (first - first_weekday + 7) % 7;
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
  zxv_export("MONDAY", zx(0));
  zxv_export("TUESDAY", zx(1));
  zxv_export("WEDNESDAY", zx(2));
  zxv_export("THURSDAY", zx(3));
  zxv_export("FRIDAY", zx(4));
  zxv_export("SATURDAY", zx(5));
  zxv_export("SUNDAY", zx(6));
  zxv_export("JANUARY", zx(1));
  zxv_export("FEBRUARY", zx(2));
  zxv_export("MARCH", zx(3));
  zxv_export("APRIL", zx(4));
  zxv_export("MAY", zx(5));
  zxv_export("JUNE", zx(6));
  zxv_export("JULY", zx(7));
  zxv_export("AUGUST", zx(8));
  zxv_export("SEPTEMBER", zx(9));
  zxv_export("OCTOBER", zx(10));
  zxv_export("NOVEMBER", zx(11));
  zxv_export("DECEMBER", zx(12));
  zxv_export("firstweekday", zxv_bind(week_start, zx_bool(0)));
  zxv_export("setfirstweekday", zxv_bind(week_start, zx_bool(1)));
  zxv_export("timegm", zxv_bind(timegm, zxv_null()));
  zxv_export("isleap", zxv_bind(leap, zx_bool(0)));
  zxv_export("leapdays", zxv_bind(leap, zx_bool(1)));
  zxv_export("weekday", zxv_bind(calendar_month, zx(0)));
  zxv_export("monthrange", zxv_bind(calendar_month, zx(1)));
  zxv_export("monthcalendar", zxv_bind(calendar_month, zx(2)));
}
