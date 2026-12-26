/* python-dateutil 2.9.0 (Apache-2.0 / BSD): unlike a TZif footer, TZ
 * strings allow compact offsets, implicit rules and east-positive GMT.
 * Translate those conventions into the existing relative calendar engine. */
typedef struct {
  int month, week, day, seconds, julian;
} DuChange;

static int du_rule_number(const char **p) {
  int x = 0;
  if (!du_digit(**p)) {
    return -1;
  }
  while (du_digit(**p)) {
    if (x > 99999) {
      return -1;
    }
    x = 10 * x + *(*p)++ - '0';
  }
  return x;
}

static int du_rule_clock(const char **p, int *seconds, int offset) {
  int sign = 1;
  if (offset) {
    sign = du_accept(p, '-') ? 1 : (du_accept(p, '+'), -1);
  }
  const char *start = *p;
  int h = du_rule_number(p), m = 0, s = 0;
  if (h < 0) {
    return 0;
  }
  if (*p - start == 4) {
    m = h % 100;
    h /= 100;
  } else if (du_accept(p, ':')) {
    m = du_rule_number(p);
    if (!offset && du_accept(p, ':')) {
      s = du_rule_number(p);
    }
  } else if (*p - start > 2) {
    return 0;
  }
  if (m < 0 || s < 0 || h > 9999) {
    return 0;
  }
  *seconds = sign * (h * 3600 + m * 60 + s);
  return 1;
}

static int du_rule_sep(const char **p) {
  return du_accept(p, ',') || du_accept(p, ';');
}

static int du_rule_dot(const char **p) {
  return du_accept(p, '.') || du_accept(p, '-');
}

static int du_parse_change(const char **p, DuChange *r, int legacy) {
  r->seconds = 7200;
  if (legacy) {
    r->month = du_rule_number(p);
    if (!du_rule_sep(p)) {
      return 0;
    }
    int sign = du_accept(p, '-') ? -1 : 1;
    int w = du_rule_number(p);
    if (w < 0 || !du_rule_sep(p)) {
      return 0;
    }
    r->week = w * sign;
    r->day = du_rule_number(p);
    if (!du_rule_sep(p)) {
      return 0;
    }
    r->seconds = du_rule_number(p);
  } else if (du_accept(p, 'M')) {
    r->month = du_rule_number(p);
    if (!du_rule_dot(p)) {
      return 0;
    }
    r->week = du_rule_number(p);
    if (r->week < 0 || !du_rule_dot(p)) {
      return 0;
    }
    if (r->week == 5) {
      r->week = -1;
    }
    r->day = du_rule_number(p);
  } else {
    r->julian = du_accept(p, 'J');
    r->day = du_rule_number(p);
    if (r->day < 0) {
      return 0;
    }
    if (!r->julian) {
      r->day++;
    }
    if (r->day > 366) {
      return 0;
    }
  }
  if (!legacy && du_accept(p, '/') && !du_rule_clock(p, &r->seconds, 0)) {
    return 0;
  }
  return r->month >= 0 && r->month <= 12 && r->day >= 0 && r->seconds >= 0;
}

static Value du_change_delta(DuChange r, int adjust) {
  Value fields = zx_props("seconds", r.seconds - adjust);
  if (r.month) {
    zx_set(fields, "month", r.month);
    if (r.week) {
      zx_set(fields, "day", r.week > 0 ? 1 : 31);
      zx_set(fields, "weekday", zx_props("weekday", (r.day + 6) % 7, "n", r.week));
    } else {
      zx_set(fields, "day", r.day);
    }
  } else if (r.day) {
    /* relativedelta expands year days against a non-leap calendar. */
    int m = 1, d = r.day;
    while (m < 12 && d > ziran_days_in_month(2001, m)) {
      d -= ziran_days_in_month(2001, m);
      m++;
    }
    zx_set(fields, "month", m);
    zx_set(fields, "day", d);
    if (!r.julian && r.day > 59) {
      zx_set(fields, "leapdays", -1);
    }
  }
  return du_delta(fields, 0);
}

static Value du_rule_transition(Value base, Value delta) {
  if (py_absent(delta)) {
    py_throw("TypeError", "missing transition delta");
  }
  if (zx_truth(zx_get(delta, "$relative"))) {
    return apply_relative(base, delta, 1);
  }
  if (zx_truth(zx_get(delta, "_td"))) {
    return epoch_us_to_dt(dt_to_epoch_us(base) + td_total_us(delta), zx_null());
  }
  py_throw("TypeError", "expected a transition delta");
  return zx_null();
}

static void du_rule_dates(Value z, int year, Value *on, Value *off) {
  check_date(year, 1, 1);
  Value base = make_datetime(year, 1, 1, 0, 0, 0, 0, zx_null());
  *on = du_rule_transition(base, zx_get(z, "_start_delta"));
  *off = du_rule_transition(base, zx_get(z, "_end_delta"));
}

static int du_rule_fold(Value z, Value dt, long long difference) {
  Value on, off;
  du_rule_dates(z, field(dt, "year"), &on, &off);
  long long elapsed = dt_to_epoch_us(dt) - dt_to_epoch_us(off);
  return elapsed >= 0 && elapsed < difference;
}

static Value du_rule_method(Value ctx, Value args) {
  Value z = zx_get(ctx, 0), op = zx_get(ctx, 1), kw;
  size_t n = py_split_args(args, &kw);
  int transitions = zx_equal(op, "transitions"), has = zx_truth(zx_get(z, "hasdst"));
  Value dt = py_require_arg(args, n, 0, kw, transitions ? "year" : "dt");
  Value on, off;
  if (transitions) {
    if (!has) {
      return zx_null();
    }
    if (!zxv_is_number(dt) || floor(zx_number(dt)) != zx_number(dt)) {
      py_throw("TypeError", "expected integer year");
    }
    if (zx_number(dt) < 1 || zx_number(dt) > 9999) {
      py_throw("ValueError", "year out of range");
    }
    du_rule_dates(z, (int)zx_number(dt), &on, &off);
    return py_tuple_from_array(zx_list(on, off));
  }
  int utc = zx_equal(op, "fromutc"), name = zx_equal(op, "tzname");
  if (utc) {
    if (py_absent(dt) || !zx_truth(zx_get(dt, "_dt"))) {
      py_throw("TypeError", "fromutc() requires a datetime argument");
    }
    if (!zx_equal(zx_get(dt, "tzinfo"), z)) {
      py_throw("ValueError", "dt.tzinfo is not self");
    }
  }
  Value standard = zx_get(z, "_std_offset"), summer = zx_get(z, "_dst_offset");
  long long diff = td_total_us(summer) - td_total_us(standard);
  if (zx_equal(op, "is_ambiguous")) {
    return zx_bool(has && du_rule_fold(z, dt, diff));
  }
  if (has && py_absent(dt)) {
    return name ? zx_get(z, "_std_abbr") : zx_null();
  }
  int dst = 0;
  if (has) {
    du_rule_dates(z, field(dt, "year"), &on, &off);
    long long start = dt_to_epoch_us(on), end = dt_to_epoch_us(off);
    /* Both boundaries are expressed on the standard side of the jump. */
    long long wall = dt_to_epoch_us(dt) + (utc ? td_total_us(standard) : 0);
    dst = start < end ? (wall >= start && wall < end) : (wall >= start || wall < end);
    if (!utc && !dst && wall >= end && wall - end < diff) {
      dst = !field(dt, "fold");
    }
  }
  Value offset = dst ? summer : standard;
  if (utc) {
    Value result = epoch_us_to_dt(dt_to_epoch_us(dt) + td_total_us(offset), z);
    if (has && !dst && du_rule_fold(z, result, diff)) {
      zx_set(result, "fold", 1);
    }
    return result;
  }
  if (name) {
    return zx_get(z, dst ? "_dst_abbr" : "_std_abbr");
  }
  if (zx_equal(op, "dst")) {
    return make_timedelta_us(dst ? diff : 0);
  }
  return offset;
}

static int du_same_change(Value a, Value b) {
  if (py_absent(a) || py_absent(b)) {
    return py_absent(a) && py_absent(b);
  }
  if (zx_truth(zx_get(a, "_td")) || zx_truth(zx_get(b, "_td"))) {
    return zx_truth(zx_get(a, "_td")) && zx_truth(zx_get(b, "_td")) &&
           td_total_us(a) == td_total_us(b);
  }
  const char *keys[] = {"years",  "months",  "days",       "leapdays",
                        "hours",  "minutes", "seconds",    "microseconds",
                        "year",   "month",   "day",        "hour",
                        "minute", "second",  "microsecond"};
  for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
    if (!zx_equal(zx_get(a, keys[i]), zx_get(b, keys[i]))) {
      return 0;
    }
  }
  Value x = zx_get(a, "weekday"), y = zx_get(b, "weekday");
  if (py_absent(x) || py_absent(y)) {
    return py_absent(x) && py_absent(y);
  }
  return calendar_field(zxv_is_number(x) ? a : x, "weekday", 0) ==
             calendar_field(zxv_is_number(y) ? b : y, "weekday", 0) &&
         calendar_field(x, "n", 1) == calendar_field(y, "n", 1);
}

static Value du_rule_equal(Value a, Value args) {
  Value b = zx_get(args, 0);
  return zx_bool(
      !py_absent(b) && zx_truth(zx_get(b, "$range")) &&
      zx_equal(zx_get(a, "_std_abbr"), zx_get(b, "_std_abbr")) &&
      zx_equal(zx_get(a, "_dst_abbr"), zx_get(b, "_dst_abbr")) &&
      td_total_us(zx_get(a, "_std_offset")) == td_total_us(zx_get(b, "_std_offset")) &&
      td_total_us(zx_get(a, "_dst_offset")) == td_total_us(zx_get(b, "_dst_offset")) &&
      du_same_change(zx_get(a, "_start_delta"), zx_get(b, "_start_delta")) &&
      du_same_change(zx_get(a, "_end_delta"), zx_get(b, "_end_delta")));
}

static Value du_rule_offset(Value v) {
  if (py_absent(v)) {
    return make_timedelta_us(0);
  }
  if (zx_truth(zx_get(v, "_td"))) {
    return v;
  }
  if (!zxv_is_number(v)) {
    py_throw("TypeError", "expected seconds or timedelta");
  }
  double seconds = zx_number(v);
  if (!(seconds > -9e12 && seconds < 9e12)) {
    py_throw("OverflowError", "offset out of range");
  }
  return make_timedelta_us((long long)nearbyint(seconds * 1000000));
}

static Value du_make_range(Value abbr, Value offset, Value dst, Value extra,
                           Value start, Value end, Value repr) {
  Value standard = du_rule_offset(offset);
  Value summer = py_absent(extra) && zx_truth(dst) && !py_absent(offset)
                     ? make_timedelta_us(td_total_us(standard) + 3600000000LL)
                     : du_rule_offset(extra);
  if (zx_truth(dst)) {
    if (py_absent(start)) {
      start = du_change_delta((DuChange){4, 1, 0, 7200, 0}, 0);
    }
    if (py_absent(end)) {
      end = du_change_delta((DuChange){10, -1, 0, 3600, 0}, 0);
    }
  }
  Value z = zx_props("$range", zx_bool(1), "_std_abbr", abbr, "_dst_abbr", dst,
                     "_std_offset", standard, "_dst_offset", summer, "_start_delta",
                     start, "_end_delta", end, "hasdst", zx_bool(zx_truth(start)));
  const char *methods[] = {"utcoffset", "dst",          "tzname",
                           "fromutc",   "is_ambiguous", "transitions"};
  for (int i = 0; i < 6; i++) {
    zx_set(z, methods[i], zxv_bind(du_rule_method, zx_list(z, methods[i])));
  }
  zx_set(z, "__repr__", zxv_bind(calendar_constant, repr));
  zx_set(z, "__str__", zxv_bind(calendar_constant, repr));
  zx_set(z, "__eq__", zxv_bind(du_rule_equal, z));
  return z;
}

static Value du_range_ctor(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *keys[] = {"stdabbr", "stdoffset", "dstabbr", "dstoffset", "start", "end"};
  if (n > 6) {
    py_throw("TypeError", "too many arguments to tzrange");
  }
  Value a[6];
  a[0] = py_require_arg(args, n, 0, kw, keys[0]);
  for (int i = 1; i < 6; i++) {
    a[i] = py_arg(args, n, i, kw, keys[i], zx_null());
  }
  return du_make_range(a[0], a[1], a[2], a[3], a[4], a[5], zx("tzrange(...)"));
}

static Value du_rule_name(const char **p) {
  const char *start = *p;
  while (**p && !du_digit(**p) && !strchr(":,+-", **p)) {
    (*p)++;
  }
  return start == *p ? zx_null() : zxv_string_from_utf8(start, (unsigned)(*p - start));
}

static Value du_string_ctor(Value cache, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n > 2) {
    py_throw("TypeError", "too many arguments to tzstr");
  }
  Value text = py_require_arg(args, n, 0, kw, "s");
  int posix = zx_truth(py_arg(args, n, 1, kw, "posix_offset", zx_bool(0)));
  if (!zxv_is_string(text)) {
    py_throw("TypeError", "expected a time zone string");
  }
  Value key = zx_join(posix ? "p:" : "d:", text), cached = zx_get(cache, key);
  if (!py_absent(cached)) {
    return cached;
  }
  size_t len;
  char *buf = py_cstr(text, &len);
  const char *p = buf;
  Value abbr = du_rule_name(&p), dst = zx_null(), start = zx_null(), end = zx_null();
  int standard = 0, summer = 0, has_offset = *p && *p != ',';
  if (has_offset && !du_rule_clock(&p, &standard, 1)) {
    goto invalid;
  }
  if (!posix && (zx_equal(abbr, "GMT") || zx_equal(abbr, "UTC"))) {
    if (!has_offset) {
      free(buf);
      py_throw("TypeError", "missing UTC offset");
    }
    standard = -standard;
  }
  dst = du_rule_name(&p);
  if (!py_absent(dst)) {
    summer = has_offset ? standard + 3600 : 0;
    if (*p && *p != ',' && !du_rule_clock(&p, &summer, 1)) {
      goto invalid;
    }
  }
  DuChange a = {4, 1, 0, 7200, 0}, b = {10, -1, 0, 7200, 0};
  if (du_rule_sep(&p) && *p) {
    int separators = 0;
    for (const char *c = p; *c; c++) {
      if (*c == ',' || *c == ';') {
        separators++;
      }
    }
    int legacy = separators == 7 || separators == 8;
    a = (DuChange){0};
    b = (DuChange){0};
    if (!du_parse_change(&p, &a, legacy) || !du_rule_sep(&p) ||
        !du_parse_change(&p, &b, legacy)) {
      goto invalid;
    }
    if (legacy && du_rule_sep(&p)) {
      int sign = du_accept(&p, '-') ? -1 : 1;
      if (sign > 0) {
        du_accept(&p, '+');
      }
      int shift = du_rule_number(&p);
      if (shift < 0) {
        goto invalid;
      }
      summer = standard + sign * shift;
    }
  }
  if (p != buf + len || (py_absent(abbr) && len)) {
    goto invalid;
  }
  free(buf);
  if (!py_absent(dst)) {
    start = du_change_delta(a, 0);
    end = du_change_delta(b, summer - standard);
  }
  Value zone = du_make_range(abbr, zx(standard), dst, zx(summer), start, end,
                             zx_join("tzstr(", calendar_repr(text), ")"));
  zx_set(cache, key, zone);
  return zone;
invalid:
  free(buf);
  py_throw("ValueError", "unknown string format");
  return zx_null();
}

static void du_rules_install(Value tz) {
  zx_set(tz, "tzrange", zxv_bind(du_range_ctor, tz));
  zx_set(tz, "tzstr", zxv_bind(du_string_ctor, zx_object()));
}
