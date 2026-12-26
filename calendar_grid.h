#include "../python/py_text.h"

/* All grid forms share the same padding. Only dates and the long
 * tuples carry the actual adjacent month across a year boundary. */
enum Cell { DAYS, PAIRS, TRIPLES, QUADS, DATES };

static int normalized_weekday(int day) {
  return (day % 7 + 7) % 7;
}

static int week_base(Value cal) {
  if (py_absent(cal)) {
    return first_weekday;
  }
  return (int)zx_number(zx_get(cal, "firstweekday"));
}

static Value month_grid(int year, int month, int base, int form, int flat) {
  if (month < 1 || month > 12) {
    zxv_throw(calendar_type_error(0, zx(month)));
  }
  int days = ziran_days_in_month(year, month);
  int offset = (ziran_weekday_of(year, month, 1) - base + 7) % 7;
  Value result = zxv_array();
  for (int start = 1 - offset; start <= days; start += 7) {
    Value row = flat ? result : zxv_array();
    for (int i = 0; i < 7; i++) {
      int day = start + i, wd = (base + i) % 7, inside = day >= 1 && day <= days;
      Value item = zx(inside ? day : 0);
      if (form == PAIRS) {
        item = py_tuple_from_array(zx_list(item, wd));
      }
      if (form >= TRIPLES) {
        double y = year;
        int m = month;
        if (day < 1) {
          if (--m == 0) {
            m = 12;
            y--;
          }
          day += ziran_days_in_month(y, m);
        } else if (day > days) {
          if (++m == 13) {
            m = 1;
            y++;
          }
          day -= days;
        }
        if (form == DATES) {
          item = zx_call(zxv_import("./datetime.c", "date"), y, m, day);
        } else {
          item = zx_list(y, m, day);
          if (form == QUADS) {
            zx_set(item, 3, wd);
          }
          py_tuple_from_array(item);
        }
      }
      zx_set(row, zx_length(row), item);
    }
    if (!flat) {
      zx_set(result, zx_length(result), row);
    }
  }
  return result;
}

static void cal_signature(Value args, const char *const *names, size_t required,
                          size_t count) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n > count) {
    py_throw("TypeError", "too many calendar arguments");
  }
  py_validate_keywords(kw, n, names, count);
  for (size_t i = n; i < required; i++) {
    py_require_arg(args, n, i, kw, names[i]);
  }
}

static Value cal_option(Value args, int index, const char *name, Value fallback) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  return py_arg(args, n, index, kw, name, fallback);
}

static int cal_int(Value args, int index, const char *name, int fallback) {
  Value value = cal_option(args, index, name, zx(fallback));
  return integer_arg(zx_list(value), 0);
}

static Value calendar_grid(Value ctx, Value args) {
  Value cal = zx_get(ctx, 0);
  int base = week_base(cal), op = (int)zx_number(zx_get(ctx, 1));
  static const char *const start[] = {"firstweekday"};
  static const char *const month[] = {"year", "month"};
  static const char *const year_args[] = {"year", "width"};
  if (op < 3) {
    cal_signature(args, start, op == 1, op == 1);
  } else if (op == 5) {
    cal_signature(args, year_args, 1, 2);
  } else {
    cal_signature(args, month, 2, 2);
  }
  if (op == 0) {
    return zx(base);
  }
  if (op == 1) {
    int day = cal_int(args, 0, "firstweekday", 0);
    zx_set(cal, "firstweekday", normalized_weekday(day));
    return zxv_null();
  }
  if (op == 2) {
    Value days = zxv_array();
    for (int i = 0; i < 7; i++) {
      zx_set(days, i, (base + i) % 7);
    }
    return py_list_iterator(days);
  }
  int year = cal_int(args, 0, "year", 0), form = (int)zx_number(zx_get(ctx, 2));
  if (op == 5) {
    int width = cal_int(args, 1, "width", 3);
    if (!width) {
      py_throw("ValueError", "range() arg 3 must not be zero");
    }
    Value groups = zxv_array(), row = zxv_array();
    for (int m = 1; width > 0 && m <= 12; m++) {
      if ((m - 1) % width == 0) {
        row = zxv_array();
        zx_set(groups, zx_length(groups), row);
      }
      zx_set(row, zx_length(row), month_grid(year, m, base, form, 0));
    }
    return groups;
  }
  Value grid = month_grid(year, cal_int(args, 1, "month", 0), base, form, op == 3);
  return op == 3 ? py_list_iterator(grid) : grid;
}

static void bind_grid(Value cal) {
  static const char *const names[] = {
      "getfirstweekday",    "setfirstweekday",    "iterweekdays",
      "itermonthdays",      "itermonthdays2",     "itermonthdays3",
      "itermonthdays4",     "itermonthdates",     "monthdayscalendar",
      "monthdays2calendar", "monthdatescalendar", "yeardayscalendar",
      "yeardays2calendar",  "yeardatescalendar"};
  static const int forms[] = {0,     0,    0,     DAYS,  PAIRS, TRIPLES, QUADS,
                              DATES, DAYS, PAIRS, DATES, DAYS,  PAIRS,   DATES};
  for (int i = 0; i < 14; i++) {
    int op = i < 3 ? i : i < 8 ? 3 : i < 11 ? 4 : 5;
    zx_set(cal, names[i], zxv_bind(calendar_grid, zx_list(cal, op, forms[i])));
  }
}
