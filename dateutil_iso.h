/* ISO 8601 calendar, ordinal and week dates share the same civil clock. */
typedef struct {
  int y, mo, d, h, mi, s, us, offset, has_zone;
} DuCivil;

static int du_digit(int c) {
  return c >= '0' && c <= '9';
}

static int du_digits(const char **p, int count) {
  int v = 0;
  for (int i = 0; i < count; i++) {
    if (!du_digit(**p)) {
      return -1;
    }
    v = v * 10 + **p - '0';
    (*p)++;
  }
  return v;
}

static int du_accept(const char **p, char c) {
  if (**p != c) {
    return 0;
  }
  (*p)++;
  return 1;
}

static int du_iso_date(const char **p, DuCivil *v) {
  int y = du_digits(p, 4);
  if (y < 1) {
    return 0;
  }
  v->y = y;
  v->mo = v->d = 1;
  if (!**p) {
    return 1;
  }
  int dash = du_accept(p, '-');
  if (du_accept(p, 'W')) {
    int w = du_digits(p, 2), day = 1;
    if (**p) {
      if (du_accept(p, '-') != dash) {
        return 0;
      }
      day = du_digits(p, 1);
    }
    if (w < 1 || w > 53 || day < 1 || day > 7) {
      return 0;
    }
    int ord =
        ziran_ymd_to_ord(y, 1, 4) - ziran_weekday_of(y, 1, 4) + (w - 1) * 7 + day - 1;
    if (ord < 1 || ord > 3652059) {
      return 0;
    }
    ziran_ord_to_ymd(ord, &v->y, &v->mo, &v->d);
    return 1;
  }
  int run = 0;
  while (du_digit((*p)[run])) {
    run++;
  }
  if (run == 3) {
    int n = du_digits(p, 3);
    if (n < 1 || n > 365 + ziran_is_leap_year(y)) {
      return 0;
    }
    ziran_ord_to_ymd(ziran_ymd_to_ord(y, 1, 1) + n - 1, &v->y, &v->mo, &v->d);
    return 1;
  }
  v->mo = du_digits(p, 2);
  if (v->mo < 1 || v->mo > 12) {
    return 0;
  }
  if (dash && !**p) {
    return 1;
  }
  if (dash && !du_accept(p, '-')) {
    return 0;
  }
  v->d = du_digits(p, 2);
  return v->d >= 1 && v->d <= ziran_days_in_month(y, v->mo);
}

static int du_iso_zone(const char **p, DuCivil *v) {
  v->has_zone = 1;
  if (du_accept(p, 'Z') || du_accept(p, 'z')) {
    return !**p;
  }
  int negative = du_accept(p, '-');
  if (!negative && !du_accept(p, '+')) {
    return 0;
  }
  int hour = du_digits(p, 2), minute = 0;
  if (**p) {
    du_accept(p, ':');
    minute = du_digits(p, 2);
  }
  if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
    return 0;
  }
  v->offset = (negative ? -1 : 1) * (hour * 3600 + minute * 60);
  return !**p;
}

static int du_fraction(const char **p) {
  if (!du_digit(**p)) {
    return -1;
  }
  int us = 0, place = 100000;
  while (du_digit(**p)) {
    us += (**p - '0') * place;
    place /= 10;
    (*p)++;
  }
  return us;
}

static int du_iso_clock(const char **p, DuCivil *v) {
  v->h = du_digits(p, 2);
  if (v->h < 0 || v->h > 24) {
    return 0;
  }
  int colon = du_accept(p, ':');
  if (colon || du_digit(**p)) {
    v->mi = du_digits(p, 2);
    if (v->mi < 0 || v->mi > 59) {
      return 0;
    }
    if (colon ? du_accept(p, ':') : du_digit(**p)) {
      v->s = du_digits(p, 2);
      if (v->s < 0 || v->s > 59) {
        return 0;
      }
      if (du_accept(p, '.') || du_accept(p, ',')) {
        v->us = du_fraction(p);
        if (v->us < 0) {
          return 0;
        }
      }
    }
  }
  if (v->h == 24 && (v->mi || v->s || v->us)) {
    return 0;
  }
  return !**p || du_iso_zone(p, v);
}

static char *du_input(Value text, size_t *length) {
  if (!py_absent(zx_get(text, "read"))) {
    text = zxv_method0(text, "read");
  }
  if (py_is_bytes(text)) {
    uint8_t *bytes = py_bytes_data(text, length);
    char *buf = malloc(*length + 1);
    if (!buf) {
      free(bytes);
      py_throw("MemoryError", "date string too large");
    }
    memcpy(buf, bytes, *length);
    buf[*length] = 0;
    free(bytes);
    return buf;
  }
  if (!zxv_is_string(text)) {
    py_throw("TypeError", "expected a date string");
  }
  return py_cstr(text, length);
}

static Value du_zone_value(Value utc, DuCivil *v, int zero_as_utc) {
  if (!v->has_zone) {
    return zx_null();
  }
  if (!v->offset && zero_as_utc) {
    return utc;
  }
  return dateutil_fixed(make_timedelta_us(v->offset * 1000000LL), zx_null());
}

static Value du_iso(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int mode = zx_number(zx_get(ctx, 0));
  Value text = py_require_arg(args, n, 0, kw,
                              mode == 3   ? "tzstr"
                              : mode == 2 ? "timestr"
                              : mode == 1 ? "datestr"
                                          : "dt_str");
  size_t length;
  char *buf = du_input(text, &length);
  const char *p = buf;
  DuCivil v = {0};
  int valid = 1;
  for (size_t i = 0; i < length; i++) {
    if ((unsigned char)buf[i] > 127 || !buf[i]) {
      valid = 0;
    }
  }
  if (mode < 2) {
    valid = valid && du_iso_date(&p, &v);
    if (valid && mode == 0 && *p) {
      int sep = zx_number(zx_get(ctx, 2));
      valid = (!sep || *p == sep);
      p++;
      valid = valid && du_iso_clock(&p, &v);
    }
  } else if (mode == 2) {
    valid = valid && du_iso_clock(&p, &v);
  } else {
    valid = valid && du_iso_zone(&p, &v);
  }
  valid = valid && !*p;
  free(buf);
  if (!valid) {
    py_throw("ValueError", "invalid ISO 8601 value");
  }
  if (mode == 1) {
    return make_date(v.y, v.mo, v.d);
  }
  Value zone = du_zone_value(
      zx_get(ctx, 1), &v,
      mode != 3 || zx_truth(py_arg(args, n, 1, kw, "zero_as_utc", zx_bool(1))));
  if (mode == 3) {
    return zone;
  }
  if (mode == 2) {
    return make_time(v.h % 24, v.mi, v.s, v.us, zone);
  }
  if (v.h == 24) {
    checked_ordinal(ziran_ymd_to_ord(v.y, v.mo, v.d) + 1, &v.y, &v.mo, &v.d);
    v.h = 0;
  }
  return make_datetime(v.y, v.mo, v.d, v.h, v.mi, v.s, v.us, zone);
}

static Value du_iso_ctor(Value utc, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value sep = py_arg(args, n, 0, kw, "sep", zx_null());
  int c = 0;
  if (!py_absent(sep)) {
    c = zxv_char_code(sep, 0);
    if (zx_length(sep) != 1 || c > 127 || du_digit(c)) {
      py_throw("ValueError", "separator must be one non-numeric ASCII character");
    }
  }
  const char *methods[] = {"isoparse", "parse_isodate", "parse_isotime", "parse_tzstr"};
  Value obj = zx_object();
  for (int i = 0; i < 4; i++) {
    zx_set(obj, methods[i], zxv_bind(du_iso, zx_list(i, utc, c)));
  }
  return obj;
}
