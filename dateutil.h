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
