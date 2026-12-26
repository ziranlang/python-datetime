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

static Value relative_ctor(Value ctx, Value args) {
  Value kw;
  if (py_split_args(args, &kw)) {
    py_throw("TypeError", "expected calendar keywords");
  }
  Value delta = py_absent(kw) ? zx_object() : kw;
  zx_set(delta, "$relative", zx_bool(1));
  return delta;
}

static Value apply_relative(Value self, Value delta, int sign) {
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
  long long days = sign * (7LL * calendar_field(delta, "weeks", 0) +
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
    int target = calendar_field(delta, "weekday", 0);
    if (target < 0 || target > 6) {
      py_throw("ValueError", "invalid weekday");
    }
    checked_ordinal(ord + (target - ziran_weekday_of(y, m, d) + 7) % 7, &y, &m, &d);
  }
  if (!timed) {
    return make_date(y, m, d);
  }
  Value tz = zx_get(self, "tzinfo");
  return make_datetime(y, m, d, clock / 3600000000LL, clock / 60000000 % 60,
                       clock / 1000000 % 60, clock % 1000000,
                       py_absent(tz) ? zx_null() : tz);
}

static Value pendulum_wrap(Value obj);

static Value pendulum_shift(Value ctx, Value args) {
  Value self = zx_get(ctx, 0), kw;
  size_t n = py_split_args(args, &kw);
  const char *units[] = {"years", "months",  "weeks",   "days",
                         "hours", "minutes", "seconds", "microseconds"};
  int count = zx_truth(zx_get(self, "_dt")) ? 8 : 4;
  Value delta = zx_object();
  if (n > count) {
    py_throw("TypeError", "too many arguments");
  }
  for (int i = 0; i < count; i++) {
    zx_set(delta, units[i], py_arg(args, n, i, kw, units[i], zx(0)));
  }
  return pendulum_wrap(apply_relative(self, delta, zx_number(zx_get(ctx, 1))));
}

static Value pendulum_boundary(Value ctx, Value args) {
  Value self = zx_get(ctx, 0), unit = zx_get(args, 0), delta = zx_object();
  int end = zx_truth(zx_get(ctx, 1)), timed = zx_truth(zx_get(self, "_dt"));
  int years = zx_equal(unit, "decade") ? 10 : zx_equal(unit, "century") ? 100 : 0;
  if (years || zx_equal(unit, "year")) {
    if (years) {
      int base = years == 100;
      int y = calendar_field(self, "year", 1);
      zx_set(delta, "year", (y - base) / years * years + base + (end ? years - 1 : 0));
    }
    zx_set(delta, "month", end ? 12 : 1);
  } else if (zx_equal(unit, "week")) {
    zx_set(delta, "days", (end ? 6 : 0) - zx_number(date_weekday(self, args)));
  } else if (!zx_equal(unit, "month") && !zx_equal(unit, "day") &&
             !(timed && (zx_equal(unit, "hour") || zx_equal(unit, "minute") ||
                         zx_equal(unit, "second")))) {
    py_throw("ValueError", "invalid boundary unit");
  }
  if (zx_equal(unit, "month") || years || zx_equal(unit, "year")) {
    zx_set(delta, "day", end ? 31 : 1);
  }
  if (timed) {
    if (!zx_equal(unit, "hour") && !zx_equal(unit, "minute") &&
        !zx_equal(unit, "second")) {
      zx_set(delta, "hour", end ? 23 : 0);
    }
    if (!zx_equal(unit, "minute") && !zx_equal(unit, "second")) {
      zx_set(delta, "minute", end ? 59 : 0);
    }
    if (!zx_equal(unit, "second")) {
      zx_set(delta, "second", end ? 59 : 0);
    }
    zx_set(delta, "microsecond", end ? 999999 : 0);
  }
  return pendulum_wrap(apply_relative(self, delta, 1));
}

static Value pendulum_format(Value self, Value args) {
  size_t len;
  char *fmt = py_cstr(zx_get(args, 0), &len);
  char *out = malloc(len * 2 + 1);
  size_t pos = 0;
  const char *tokens[] = {"YYYY", "YY", "MM", "DD", "HH", "mm", "ss"};
  for (size_t i = 0; i < len;) {
    int k = 0;
    while (k < 7 && strncmp(fmt + i, tokens[k], strlen(tokens[k]))) {
      k++;
    }
    if (k < 7) {
      out[pos++] = '%';
      out[pos++] = "YymdHMS"[k];
      i += strlen(tokens[k]);
    } else {
      if (fmt[i] == '%') {
        out[pos++] = '%';
      }
      out[pos++] = fmt[i++];
    }
  }
  out[pos] = 0;
  Value a = zx_list(zxv_string(out));
  free(out);
  free(fmt);
  if (zx_truth(zx_get(self, "_time"))) {
    return time_strftime(self, a);
  }
  return zx_truth(zx_get(self, "_dt")) ? dt_strftime(self, a) : date_strftime(self, a);
}

static Value pendulum_year_test(Value context, Value args) {
  int year = zx_number(zx_get(context, 0));
  if (zx_truth(zx_get(context, 1))) {
    int iy, iw, id;
    iso_calendar_of(year, 12, 28, &iy, &iw, &id);
    return zx_bool(iw == 53);
  }
  return zx_bool(ziran_is_leap_year(year));
}

static Value pendulum_same(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  size_t n = py_split_args(args, &kw);
  int anniversary = zx_truth(zx_get(context, 1));
  Value other = anniversary ? py_arg(args, n, 0, kw, "dt", zx_null())
                            : py_require_arg(args, n, 0, kw, "dt");
  if (anniversary && py_absent(other)) {
    other = date_today(zx_null(), zx_array());
  }
  return zx_bool(
      (anniversary || zx_equal(zx_get(self, "year"), zx_get(other, "year"))) &&
      zx_equal(zx_get(self, "month"), zx_get(other, "month")) &&
      zx_equal(zx_get(self, "day"), zx_get(other, "day")));
}

static Value pendulum_clock_text(Value context, Value args) {
  return dt_strftime(zx_get(context, 0), zx_list(zx_get(context, 1)));
}

static Value calendar_constant(Value context, Value args) {
  return context;
}

static Value pendulum_naive(Value self, Value args) {
  Value local = dt_replace(self, zx_array());
  zx_set(local, "tzinfo", zx_null());
  return pendulum_wrap(local);
}

static void pendulum_clock_properties(Value obj) {
  Value zone = zx_get(obj, "tzinfo");
  long long local = dt_to_epoch_us(obj), utc = local;
  int aware = utc_shift(obj, &utc);
  Value offset = aware ? zxv_number((double)(local - utc) / 1000000) : zx_null();
  zx_set(obj, "tz", zone);
  zx_set(obj, "timezone", zone);
  zx_set(obj, "timezone_name", get_zone_info(zx_list(obj, "tzname"), zx_undefined()));
  zx_set(obj, "offset", offset);
  zx_set(obj, "offset_hours", aware ? zxv_number(zx_number(offset) / 3600) : zx_null());
  zx_set(obj, "get_offset", zxv_bind(calendar_constant, offset));
  zx_set(obj, "is_utc", zxv_bind(calendar_constant, zx_bool(aware && utc == local)));
  zx_set(obj, "naive", zxv_bind(pendulum_naive, obj));
  zx_set(obj, "float_timestamp", zxv_number((double)utc / 1000000));
  zx_set(obj, "int_timestamp", zxv_number(utc / 1000000 - (utc % 1000000 < 0)));
  zx_set(obj, "to_time_string",
         zxv_bind(pendulum_clock_text, zx_list(obj, "%H:%M:%S")));
  zx_set(obj, "to_datetime_string",
         zxv_bind(pendulum_clock_text, zx_list(obj, "%Y-%m-%d %H:%M:%S")));
}

static Value pendulum_wrap(Value obj) {
  int y = calendar_field(obj, "year", 0), m = calendar_field(obj, "month", 0),
      d = calendar_field(obj, "day", 0);
  zx_set(obj, "add", zxv_bind(pendulum_shift, zx_list(obj, 1)));
  zx_set(obj, "subtract", zxv_bind(pendulum_shift, zx_list(obj, -1)));
  zx_set(obj, "start_of", zxv_bind(pendulum_boundary, zx_list(obj, 0)));
  zx_set(obj, "end_of", zxv_bind(pendulum_boundary, zx_list(obj, 1)));
  zx_set(obj, "format", zxv_bind(pendulum_format, obj));
  zx_set(obj, "to_date_string", zxv_bind(date_isoformat, obj));
  zx_set(obj, "for_json", zx_get(obj, "isoformat"));
  zx_set(obj, "days_in_month", ziran_days_in_month(y, m));
  zx_set(obj, "day_of_year", ziran_days_before_month(y, m) + d);
  zx_set(obj, "quarter", (m - 1) / 3 + 1);
  int iy, iw, id;
  iso_calendar_of(y, m, d, &iy, &iw, &id);
  zx_set(obj, "week_of_year", iw);
  zx_set(obj, "week_of_month", (d + ziran_weekday_of(y, m, 1) + 6) / 7);
  zx_set(obj, "day_of_week", id - 1);
  zx_set(obj, "is_long_year", zxv_bind(pendulum_year_test, zx_list(y, 1)));
  zx_set(obj, "is_leap_year", zxv_bind(pendulum_year_test, zx_list(y, 0)));
  zx_set(obj, "is_same_day", zxv_bind(pendulum_same, zx_list(obj, 0)));
  Value anniversary = zxv_bind(pendulum_same, zx_list(obj, 1));
  zx_set(obj, "is_birthday", anniversary);
  zx_set(obj, "is_anniversary", anniversary);
  if (zx_truth(zx_get(obj, "_dt"))) {
    pendulum_clock_properties(obj);
  }
  return obj;
}

static Value pendulum_date(Value ctx, Value args) {
  return pendulum_wrap(date_ctor(ctx, args));
}

static Value pendulum_datetime(Value utc, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value tz = py_arg(args, n, 7, kw, "tz", utc);
  if (zx_equal(tz, "UTC")) {
    tz = utc;
  }
  if (zx_equal(zxv_typeof(tz), "string")) {
    py_throw("ValueError", "expected UTC or a tzinfo object");
  }
  Value obj = dt_ctor(utc, args);
  zx_set(obj, "tzinfo", tz);
  return pendulum_wrap(obj);
}

static Value pendulum_parse(Value utc, Value args) {
  Value obj = dt_fromisoformat(utc, args);
  if (py_absent(zx_get(obj, "tzinfo"))) {
    zx_set(obj, "tzinfo", utc);
  }
  return pendulum_wrap(obj);
}

static Value pendulum_timestamp(Value utc, Value args) {
  return pendulum_wrap(dt_fromtimestamp(utc, zx_list(zx_get(args, 0), utc)));
}

static Value pendulum_wrap_time(Value obj);

static Value pendulum_time_shift(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  size_t n = py_split_args(args, &kw);
  int direction = zx_number(zx_get(context, 1));
  long long delta = 0;
  if (zx_truth(zx_get(context, 2))) {
    Value td = py_require_arg(args, n, 0, kw, "delta");
    if (!zx_truth(zx_get(td, "_td")) || zx_number(zx_get(td, "days")) != 0) {
      py_throw("TypeError", "expected a timedelta without days");
    }
    delta = td_total_us(td);
  } else {
    const char *fields[] = {"hours", "minutes", "seconds", "microseconds"};
    const int scales[] = {24, 1440, 86400, 0};
    const double units[] = {3600000000.0, 60000000, 1000000, 1};
    double total = 0;
    for (int i = 0; i < 4; i++) {
      double amount = zx_number(py_arg(args, n, i, kw, fields[i], zx(0)));
      if (!isfinite(amount)) {
        py_throw("ValueError", "invalid time increment");
      }
      total += fmod(amount, scales[i] ? scales[i] : 86400000000.0) * units[i];
    }
    delta = llround(total);
  }
  long long clock = (time_us(self) + direction * delta) % 86400000000LL;
  if (clock < 0) {
    clock += 86400000000LL;
  }
  return pendulum_wrap_time(make_time(clock / 3600000000LL, clock / 60000000 % 60,
                                      clock / 1000000 % 60, clock % 1000000,
                                      zx_null()));
}

static Value pendulum_time_replace(Value self, Value args) {
  return pendulum_wrap_time(time_replace(self, args));
}

static Value pendulum_wrap_time(Value obj) {
  zx_set(obj, "add", zxv_bind(pendulum_time_shift, zx_list(obj, 1, 0)));
  zx_set(obj, "subtract", zxv_bind(pendulum_time_shift, zx_list(obj, -1, 0)));
  zx_set(obj, "add_timedelta", zxv_bind(pendulum_time_shift, zx_list(obj, 1, 1)));
  zx_set(obj, "subtract_timedelta", zxv_bind(pendulum_time_shift, zx_list(obj, -1, 1)));
  zx_set(obj, "replace", zxv_bind(pendulum_time_replace, obj));
  zx_set(obj, "format", zxv_bind(pendulum_format, obj));
  zx_set(obj, "for_json", zx_get(obj, "isoformat"));
  return obj;
}

static Value pendulum_time(Value ctx, Value args) {
  return pendulum_wrap_time(time_ctor(ctx, args));
}

static Value pendulum_time_parse(Value ctx, Value args) {
  return pendulum_wrap_time(time_parse(ctx, args));
}

static Value pendulum_direct_datetime(Value ctx, Value args) {
  return pendulum_wrap(dt_ctor(ctx, args));
}

static Value pendulum_ordinal(Value dt, Value args) {
  return pendulum_wrap(zx_truth(dt) ? dt_ordinal(dt, args)
                                    : date_fromordinal(dt, args));
}

static Value pendulum_week(Value dt, Value args) {
  return pendulum_wrap(from_week(dt, args));
}

static Value pendulum_iso(Value dt, Value args) {
  return pendulum_wrap(zx_truth(dt) ? dt_fromisoformat(dt, args)
                                    : date_fromisoformat(dt, args));
}

static void pendulum_constructors(Value type, int datetime) {
  zx_set(type, "fromordinal", zxv_bind(pendulum_ordinal, zx_bool(datetime)));
  zx_set(type, "fromisocalendar", zxv_bind(pendulum_week, zx_bool(datetime)));
  zx_set(type, "fromisoformat", zxv_bind(pendulum_iso, zx_bool(datetime)));
}

static Value pendulum_module(Value utc) {
  Value date = zxv_bind(pendulum_date, utc), dt = zxv_bind(pendulum_datetime, utc);
  Value datetime = zxv_bind(pendulum_direct_datetime, utc);
  pendulum_constructors(datetime, 1);
  pendulum_constructors(date, 0);
  Value time = zxv_bind(pendulum_time, utc);
  zx_set(time, "fromisoformat", zxv_bind(pendulum_time_parse, utc));
  zx_set(time, "min", pendulum_wrap_time(make_time(0, 0, 0, 0, zx_null())));
  zx_set(time, "max", pendulum_wrap_time(make_time(23, 59, 59, 999999, zx_null())));
  zx_set(time, "resolution", make_timedelta_us(1));
  return zx_props("time", time, "Time", time, "date", date, "datetime", dt, "DateTime",
                  datetime, "naive", zxv_bind(pendulum_datetime, zx_null()), "Date",
                  date, "parse", zxv_bind(pendulum_parse, utc), "from_timestamp",
                  zxv_bind(pendulum_timestamp, utc), "UTC", utc);
}

/* Gregorian computus (Meeus/Jones/Butcher), or Julian computus followed
 * by the calendar offset for Orthodox Easter. */
static Value dateutil_easter(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int y = zx_number(py_require_arg(args, n, 0, kw, "year"));
  int method = zx_number(py_arg(args, n, 1, kw, "method", zx(3)));
  check_date(y, 1, 1);
  if (method < 1 || method > 3) {
    py_throw("ValueError", "invalid method");
  }
  int a = y % 19, b = y / 100, c = y % 100;
  if (method != 3) {
    int moon = (19 * a + 15) % 30;
    int shift = moon + (2 * (y % 4) + 4 * (y % 7) - moon + 34) % 7;
    if (method == 2) {
      shift += b - b / 4 - 2;
    }
    return date_fromordinal(ctx, zx_list(ziran_ymd_to_ord(y, 3, 22) + shift));
  }
  int moon = (19 * a + b - b / 4 - (b - (b + 8) / 25 + 1) / 3 + 15) % 30;
  int sunday = (32 + 2 * (b % 4) + 2 * (c / 4) - moon - c % 4) % 7;
  int day = moon + sunday - 7 * ((a + 11 * moon + 22 * sunday) / 451) + 114;
  return make_date(y, day / 31, day % 31 + 1);
}

static Value dateutil_utc(Value utc, Value args) {
  return utc;
}

static Value dateutil_fixed(Value offset, Value name) {
  Value zone = make_timezone(offset, name);
  zx_set(zone, "_name", name);
  zx_set(zone, "dst", zxv_bind(calendar_constant, make_timedelta_us(0)));
  zx_set(zone, "is_ambiguous", zxv_bind(calendar_constant, zx_bool(0)));
  return zone;
}

static Value dateutil_offset(Value ctx, Value args) {
  Value offset = zx_get(args, 1);
  if (py_absent(zx_get(offset, "_td"))) {
    offset = make_timedelta_us(llround(zx_number(offset) * 1000000));
  }
  return dateutil_fixed(offset, zx_get(args, 0));
}

static Value dateutil_module(Value utc) {
  Value parse = zxv_bind(dt_fromisoformat, utc);
  utc = dateutil_fixed(make_timedelta_us(0), zx("UTC"));
  Value relative = zx_props("relativedelta", zxv_bind(relative_ctor, utc));
  const char *days[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
  for (int i = 0; i < 7; i++) {
    zx_set(relative, days[i], i);
  }
  return zx_props("relativedelta", relative, "parser",
                  zx_props("parse", parse, "isoparse", parse), "tz",
                  zx_props("UTC", utc, "tzutc", zxv_bind(dateutil_utc, utc), "tzoffset",
                           zxv_bind(dateutil_offset, utc)),
                  "easter",
                  zx_props("easter", zxv_bind(dateutil_easter, utc), "EASTER_JULIAN", 1,
                           "EASTER_ORTHODOX", 2, "EASTER_WESTERN", 3));
}
