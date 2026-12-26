#include "../time/gregorian.h"
#include "../python/py_common.h"
#include <zx.h>
#include "calendar_types.h"

static int integer_arg(Value args, int index) {
  Value v = calendar_payload(zx_get(args, index));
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
#include "calendar_grid.h"

static Value week_start(Value set, Value args) {
  if (zx_length(args) != (zx_truth(set) ? 1 : 0)) {
    py_throw("TypeError", "invalid weekday argument count");
  }
  if (!zx_truth(set)) {
    return zx(first_weekday);
  }
  int day = integer_arg(args, 0);
  if (day < 0 || day > 6) {
    zxv_throw(calendar_type_error(1, zx(day)));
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
    if (op == 0) {
      py_throw("ValueError", "month must be in 1..12");
    }
    zxv_throw(calendar_type_error(0, zx(month)));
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
  return month_grid(year, month, first_weekday, DAYS, 0);
}

#include "calendar_format.h"

static Value calendar_setattr(Value cal, Value args) {
  Value key = zx_get(args, 0), value = zx_get(args, 1);
  if (zx_equal(key, "firstweekday")) {
    value = zx(normalized_weekday(integer_arg(args, 1)));
  }
  zx_set(cal, key, value);
  return zx_null();
}

static Value new_calendar(Value kind, Value args) {
  static const char *const names[] = {"firstweekday", "locale"};
  cal_signature(args, names, 0, zx_number(kind) > 2 ? 2 : 1);
  int base = cal_int(args, 0, "firstweekday", 0);
  Value cal = zx_props("firstweekday", normalized_weekday(base));
  zx_set(cal, "__setattr__", zxv_bind(calendar_setattr, cal));
  bind_grid(cal);
  int style = (int)zx_number(kind);
  if (style) {
    Value locale = style > 2 ? cal_option(args, 1, "locale", zxv_null()) : zxv_null();
    int spanish = !py_absent(locale) && zxv_starts_with(locale, zx("es_PY"));
    if (!py_absent(locale) && !spanish && !zxv_starts_with(locale, zx("C")) &&
        !zxv_starts_with(locale, zx("en_US")) && !zxv_equal(locale, zx("POSIX")) &&
        !zxv_equal(locale, zx(""))) {
      py_throw("Error", "unsupported locale setting");
    }
    if (style > 2) {
      zx_set(cal, "locale", py_absent(locale) ? zx("C") : locale);
    }
    bind_formats(cal, style % 2 == 0, spanish);
  }
  return cal;
}

static void zx_module_init(void) {
  calendar_types_init();
  zxv_export("Day", calendar_day_type);
  zxv_export("Month", calendar_month_type);
  zxv_export("IllegalMonthError", calendar_month_error_type);
  zxv_export("IllegalWeekdayError", calendar_weekday_error_type);
  Value text = new_calendar(zx(1), zxv_array());
  Value html = zxv_bind(new_calendar, zx(2)), localized = zxv_bind(new_calendar, zx(4));
  css_defaults(html);
  css_defaults(localized);
  zxv_export("HTMLCalendar", html);
  zxv_export("LocaleHTMLCalendar", localized);
  zxv_export("TextCalendar", zxv_bind(new_calendar, zx(1)));
  zxv_export("LocaleTextCalendar", zxv_bind(new_calendar, zx(3)));
  zxv_export("day_name", cal_names(0, 0, 0));
  zxv_export("day_abbr", cal_names(0, 1, 0));
  zxv_export("month_name", cal_names(1, 0, 0));
  zxv_export("month_abbr", cal_names(1, 1, 0));
  zxv_export("weekheader", zxv_bind(format_method, zx_list(text, HEADER, 0, 1)));
  zxv_export("month", zxv_bind(format_method, zx_list(text, MONTH_TABLE, 0, 1)));
  zxv_export("calendar", zxv_bind(format_method, zx_list(text, YEAR_TABLE, 0, 1)));
  zxv_export("prmonth", zxv_bind(format_method, zx_list(text, MONTH_TABLE, 1, 1)));
  zxv_export("prcal", zxv_bind(format_method, zx_list(text, YEAR_TABLE, 1, 1)));
  zxv_export("Calendar", zxv_bind(new_calendar, zx(0)));
  zxv_export("MONDAY", zx_get(calendar_day_type, "MONDAY"));
  zxv_export("TUESDAY", zx_get(calendar_day_type, "TUESDAY"));
  zxv_export("WEDNESDAY", zx_get(calendar_day_type, "WEDNESDAY"));
  zxv_export("THURSDAY", zx_get(calendar_day_type, "THURSDAY"));
  zxv_export("FRIDAY", zx_get(calendar_day_type, "FRIDAY"));
  zxv_export("SATURDAY", zx_get(calendar_day_type, "SATURDAY"));
  zxv_export("SUNDAY", zx_get(calendar_day_type, "SUNDAY"));
  zxv_export("JANUARY", zx_get(calendar_month_type, "JANUARY"));
  zxv_export("FEBRUARY", zx_get(calendar_month_type, "FEBRUARY"));
  zxv_export("MARCH", zx_get(calendar_month_type, "MARCH"));
  zxv_export("APRIL", zx_get(calendar_month_type, "APRIL"));
  zxv_export("MAY", zx_get(calendar_month_type, "MAY"));
  zxv_export("JUNE", zx_get(calendar_month_type, "JUNE"));
  zxv_export("JULY", zx_get(calendar_month_type, "JULY"));
  zxv_export("AUGUST", zx_get(calendar_month_type, "AUGUST"));
  zxv_export("SEPTEMBER", zx_get(calendar_month_type, "SEPTEMBER"));
  zxv_export("OCTOBER", zx_get(calendar_month_type, "OCTOBER"));
  zxv_export("NOVEMBER", zx_get(calendar_month_type, "NOVEMBER"));
  zxv_export("DECEMBER", zx_get(calendar_month_type, "DECEMBER"));
  zxv_export("firstweekday", zxv_bind(week_start, zx_bool(0)));
  zxv_export("setfirstweekday", zxv_bind(week_start, zx_bool(1)));
  zxv_export("timegm", zxv_bind(timegm, zxv_null()));
  zxv_export("isleap", zxv_bind(leap, zx_bool(0)));
  zxv_export("leapdays", zxv_bind(leap, zx_bool(1)));
  zxv_export("weekday", zxv_bind(calendar_month, zx(0)));
  zxv_export("monthrange", zxv_bind(calendar_month, zx(1)));
  zxv_export("monthcalendar", zxv_bind(calendar_month, zx(2)));
}
