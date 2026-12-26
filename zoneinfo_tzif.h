/* RFC 9636 TZif. Keep the bytes and transition search in the portable image.
 * For DST deltas follow CPython 3.13.5 Lib/zoneinfo (PSF): TZif stores
 * only total offsets, so infer savings from neighboring standard types. */
#include "../time/gregorian.h"
#include "../time/zone.h"

static void invalid_zone(void) {
  py_throw("ValueError", "Invalid TZif file");
}

static int octet(Value data, int i) {
  return zxv_is_string(data) ? (int)zxv_char_code(data, i)
                             : (int)zx_number(zx_get(data, i));
}

static double signed_field(Value data, int i, int width) {
  int first = octet(data, i);
  double x = first >= 128 ? first - 256 : first;
  for (int j = 1; j < width; j++) {
    x = x * 256 + octet(data, i + j);
  }
  return x;
}

static Value zone_text(Value data, int pos, int limit) {
  char buf[256];
  int n = 0;
  while (pos < limit && octet(data, pos) && octet(data, pos) != '\n') {
    if (n == 255) {
      invalid_zone();
    }
    buf[n++] = (char)octet(data, pos++);
  }
  if (pos >= limit) {
    invalid_zone();
  }
  buf[n] = 0;
  return zx(buf);
}

static int field(Value obj, const char *key) {
  return (int)zx_number(zx_get(obj, key));
}

static Value zone_type(int offset, int dst, Value name) {
  return zx_props("offset", offset, "dst", dst, "name", name);
}

/* IANA zic emits POSIX rules with Mmonth.week.weekday and signed times. */
static int digits(const char **p) {
  int n = 0;
  if (**p < '0' || **p > '9') {
    invalid_zone();
  }
  while (**p >= '0' && **p <= '9') {
    if (n > 999) {
      invalid_zone();
    }
    n = n * 10 + *(*p)++ - '0';
  }
  return n;
}

static int hms(const char **p) {
  int sign = **p == '-' ? -1 : 1;
  if (**p == '-' || **p == '+') {
    (*p)++;
  }
  int t = digits(p) * 3600;
  if (**p == ':') {
    (*p)++;
    t += digits(p) * 60;
    if (**p == ':') {
      (*p)++;
      t += digits(p);
    }
  }
  return sign * t;
}

static Value abbreviation(const char **p) {
  int quoted = **p == '<';
  if (quoted) {
    (*p)++;
  }
  const char *start = *p;
  while (**p && (quoted ? **p != '>'
                        : ((**p >= 'A' && **p <= 'Z') || (**p >= 'a' && **p <= 'z')))) {
    (*p)++;
  }
  if (start == *p || (quoted && !**p)) {
    invalid_zone();
  }
  Value name = py_str_n(start, *p - start);
  if (quoted) {
    (*p)++;
  }
  return name;
}

static Value rule(const char **p) {
  if (*(*p)++ != ',') {
    invalid_zone();
  }
  int m = 0, w = 0, d;
  if (**p == 'M') {
    (*p)++;
    m = digits(p);
    if (*(*p)++ != '.') {
      invalid_zone();
    }
    w = digits(p);
    if (*(*p)++ != '.') {
      invalid_zone();
    }
    d = digits(p);
    if (m < 1 || m > 12 || w < 1 || w > 5 || d > 6) {
      invalid_zone();
    }
  } else {
    if (**p == 'J') {
      m = -1;
      (*p)++;
    }
    d = digits(p);
    if (d > 365) {
      invalid_zone();
    }
  }
  int t = 7200;
  if (**p == '/') {
    (*p)++;
    t = hms(p);
  }
  return zx_props("month", m, "week", w, "day", d, "time", t);
}

static void footer(Value z, Value text) {
  char *buf = py_cstr(text, NULL);
  const char *p = buf;
  Value name = abbreviation(&p);
  int offset = *p ? -hms(&p) : 0;
  zx_set(z, "standard", zone_type(offset, 0, name));
  if (*p) {
    Value summer = abbreviation(&p);
    int alt = *p == ',' ? offset + 3600 : -hms(&p);
    zx_set(z, "summer", zone_type(alt, alt - offset, summer));
    zx_set(z, "start", rule(&p));
    zx_set(z, "end", rule(&p));
    if (*p) {
      invalid_zone();
    }
  }
  free(buf);
}

static double boundary(Value r, int y, int offset) {
  int m = field(r, "month"), d = field(r, "day");
  if (m > 0) {
    int first = (ziran_weekday_of(y, m, 1) + 1) % 7;
    d = 1 + (d - first + 7) % 7 + 7 * (field(r, "week") - 1);
    if (d > ziran_days_in_month(y, m)) {
      d -= 7;
    }
  } else {
    if (m < 0) {
      d += ziran_is_leap_year(y) && d >= 60;
    } else {
      d++;
    }
    m = 1;
  }
  return (ziran_ymd_to_ord(y, m, d) - 719163) * 86400.0 + field(r, "time") - offset;
}

static Value recurring(Value z, double utc) {
  Value std = zx_get(z, "standard"), alt = zx_get(z, "summer");
  if (py_absent(alt)) {
    return std;
  }
  double y;
  int m, d;
  ziran_civil_from_days(floor(utc / 86400), &y, &m, &d);
  double a = boundary(zx_get(z, "start"), (int)y, field(std, "offset")),
         b = boundary(zx_get(z, "end"), (int)y, field(alt, "offset"));
  int active = a < b ? (utc >= a && utc < b) : (utc >= a || utc < b);
  return active ? alt : std;
}

static void load_tzif(Value z, Value data) {
  int length = zx_length(data), base = 0, width = 4, count = 0, types = 0, chars = 0,
      end = 0;
  if (length > 1048576) {
    invalid_zone();
  }
  for (;;) {
    if (base + 44 > length || signed_field(data, base, 4) != 0x545a6966) {
      invalid_zone();
    }
    int version = octet(data, base + 4);
    if (version && (version < '2' || version > '4')) {
      invalid_zone();
    }
    /* UT indicators, standard indicators, leaps, transitions, types, names. */
    int c[6];
    for (int j = 0; j < 6; j++) {
      double v = signed_field(data, base + 20 + j * 4, 4);
      if (v < 0 || v > length) {
        invalid_zone();
      }
      c[j] = (int)v;
    }
    count = c[3];
    types = c[4];
    chars = c[5];
    end = base + 44 + c[0] + c[1] + c[2] * (width + 4) + count * (width + 1) +
          types * 6 + chars;
    if (!types || types > 256 || end > length) {
      invalid_zone();
    }
    if (width == 8 || !octet(data, base + 4)) {
      break;
    }
    base = end;
    width = 8;
  }
  int times = base + 44, indices = times + width * count, records = indices + count,
      names = records + types * 6;
  Value table = zx_array(), trans = zx_array(), at = zx_array();
  int initial = -1;
  for (int i = 0; i < types; i++) {
    int pos = records + i * 6, dst = octet(data, pos + 4);
    if (dst > 1 || octet(data, pos + 5) >= chars) {
      invalid_zone();
    }
    if (!dst && initial < 0) {
      initial = i;
    }
    Value t = zone_type((int)signed_field(data, pos, 4), 0,
                        zone_text(data, names + octet(data, pos + 5), names + chars));
    zx_set(t, "saving", dst);
    zx_set(table, i, t);
  }
  for (int i = 0; i < count; i++) {
    int index = octet(data, indices + i);
    if (index >= types) {
      invalid_zone();
    }
    zx_set(trans, i, zx_get(table, index));
    zx_set(at, i, signed_field(data, times + i * width, width));
  }
  for (int i = 1; i < count; i++) {
    Value t = zx_get(trans, i);
    if (field(t, "saving") && !field(t, "dst")) {
      for (int j = i - 1; j <= i + 1 && j < count; j += 2) {
        Value near = zx_get(trans, j);
        if (!field(near, "saving") && field(t, "offset") != field(near, "offset")) {
          zx_set(t, "dst", field(t, "offset") - field(near, "offset"));
          break;
        }
      }
    }
  }
  for (int i = 0; i < types; i++) {
    Value t = zx_get(table, i);
    if (field(t, "saving") && !field(t, "dst")) {
      zx_set(t, "dst", 3600);
    }
  }
  zx_set(z, "before", zx_get(table, initial < 0 ? 0 : initial));
  zx_set(z, "at", at);
  zx_set(z, "trans", trans);
  if (width == 8 && end + 2 < length && octet(data, end) == '\n' &&
      octet(data, end + 1) != '\n') {
    footer(z, zone_text(data, end + 1, length));
  }
  zx_set(z, "fixed", types == 1 && py_absent(zx_get(z, "summer")));
}

static Value type_at(Value z, double utc) {
  Value at = zx_get(z, "at");
  int lo = 0, hi = zx_length(at);
  if (!py_absent(zx_get(z, "standard")) &&
      (!hi || utc > zx_number(zx_get(at, hi - 1)))) {
    return recurring(z, utc);
  }
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (zx_number(zx_get(at, mid)) <= utc) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo ? zx_get(zx_get(z, "trans"), lo - 1) : zx_get(z, "before");
}

static double zone_offset(void *ctx, double utc) {
  return field(type_at(*(Value *)ctx, utc), "offset");
}
