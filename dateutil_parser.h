#include "dateutil_info.h"

/* Resolve ambiguous numeric fields only after locating a named month or a
 * year with an explicit century. Unspecified fields come from default. */
typedef struct {
  int numbers[3], width[3], count, month_at, weekday, clock, dayfirst, yearfirst;
  Value zone_name, skipped;
} DuTokens;

static int du_assign_date(DuTokens *t, DuCivil *v) {
  int *a = t->numbers, n = t->count, m = t->month_at, y = -1, d = -1;
  if (n == 0 && t->weekday < 0 && !t->clock) {
    return 0;
  }
  if (n == 3) {
    if (m >= 0) {
      int first = m == 0 ? 1 : 0, last = m == 2 ? 1 : 2;
      if (t->width[first] > 2 || a[first] > 31 ||
          (t->yearfirst && a[last] <= 31 && t->width[last] <= 2)) {
        y = first;
        d = last;
      } else {
        y = last;
        d = first;
      }
    } else if (t->width[0] > 2 || a[0] > 31 ||
               (t->yearfirst && a[2] <= 31 && t->width[2] <= 2)) {
      y = 0;
      m = t->dayfirst && a[2] <= 12 ? 2 : 1;
      d = 3 - m;
    } else {
      y = 2;
      d = a[0] > 12 || (t->dayfirst && a[1] <= 12) ? 0 : 1;
      m = 1 - d;
    }
  } else if (n == 2) {
    if (m >= 0) {
      int other = 1 - m;
      if (a[other] > 31 || t->width[other] > 2) {
        y = other;
      } else {
        d = other;
      }
    } else if (a[0] > 31 || t->width[0] > 2) {
      y = 0;
      m = 1;
    } else if (a[1] > 31 || t->width[1] > 2) {
      y = 1;
      m = 0;
    } else {
      d = a[0] > 12 || (t->dayfirst && a[1] <= 12) ? 0 : 1;
      m = 1 - d;
    }
  } else if (n == 1 && m < 0) {
    if (a[0] > 31 || t->width[0] > 2) {
      y = 0;
    } else {
      d = 0;
    }
  }
  if (y >= 0) {
    v->y = du_year(a[y], t->width[y] > 2);
  }
  if (m >= 0) {
    v->mo = a[m];
  }
  if (v->mo < 1 || v->mo > 12 || v->y < 1 || v->y > 9999) {
    return 0;
  }
  int last = ziran_days_in_month(v->y, v->mo);
  if (d >= 0) {
    v->d = a[d];
  } else if (v->d > last) {
    v->d = last;
  }
  if (v->d < 1 || v->d > last) {
    return 0;
  }
  if (d < 0 && t->weekday >= 0) {
    int ord = ziran_ymd_to_ord(v->y, v->mo, v->d) +
              (t->weekday - ziran_weekday_of(v->y, v->mo, v->d) + 7) % 7;
    if (ord > 3652059) {
      return 0;
    }
    ziran_ord_to_ymd(ord, &v->y, &v->mo, &v->d);
  }
  return 1;
}

static int du_alpha(int c) {
  return du_lower(c) >= 'a' && du_lower(c) <= 'z';
}

static Value du_piece(const char *start, const char *end) {
  char *s = malloc(end - start + 1);
  memcpy(s, start, end - start);
  s[end - start] = 0;
  Value out = zxv_string(s);
  free(s);
  return out;
}

static int du_scan(const char *p, DuTokens *t, DuCivil *v, int fuzzy) {
  const char *ignored = NULL;
  while (*p) {
    const char *start = p;
    int skip = 0;
    if (du_digit(*p)) {
      int len = 0;
      while (du_digit(p[len])) {
        len++;
      }
      if (len > 8) {
        return 0;
      }
      int num = du_digits(&p, len);
      if (du_accept(&p, ':')) {
        v->h = num;
        v->mi = du_digits(&p, 2);
        t->clock = 1;
        if (du_accept(&p, ':')) {
          v->s = du_digits(&p, 2);
          if (du_accept(&p, '.') || du_accept(&p, ',')) {
            v->us = du_fraction(&p);
          }
        }
      } else if (len == 8 && !t->count) {
        t->numbers[0] = num / 10000;
        t->numbers[1] = num / 100 % 100;
        t->numbers[2] = num % 100;
        t->width[0] = 4;
        t->count = 3;
      } else if (t->count == 3 && (len == 4 || len == 6)) {
        v->h = len == 4 ? num / 100 : num / 10000;
        v->mi = len == 4 ? num % 100 : num / 100 % 100;
        if (len == 6) {
          v->s = num % 100;
        }
        t->clock = 1;
      } else if ((*p == 'h' || *p == 'm' || *p == 's') && !du_alpha(p[1])) {
        if (*p == 'h') {
          v->h = num;
        } else if (*p == 'm') {
          v->mi = num;
        } else {
          v->s = num;
        }
        p++;
        t->clock = 1;
      } else {
        const char *next = p;
        while (*next == ' ') {
          next++;
        }
        if ((du_lower(*next) == 'a' || du_lower(*next) == 'p') &&
            du_lower(next[1]) == 'm') {
          v->h = num;
          t->clock = 1;
        } else {
          if (t->count >= 3) {
            return 0;
          }
          t->numbers[t->count] = num;
          t->width[t->count++] = len;
        }
      }
    } else if (du_alpha(*p)) {
      while (du_alpha(*p)) {
        p++;
      }
      size_t len = p - start;
      int month = du_lookup(1, start, len), weekday = du_lookup(0, start, len),
          ampm = du_lookup(3, start, len);
      if (month >= 0) {
        if (t->count >= 3 || t->month_at >= 0) {
          return 0;
        }
        t->month_at = t->count;
        t->numbers[t->count++] = month + 1;
      } else if (weekday >= 0) {
        t->weekday = weekday;
      } else if (ampm >= 0 && t->clock) {
        if (v->h > 12) {
          return 0;
        }
        v->h = v->h % 12 + ampm * 12;
      } else if (t->clock && du_lookup(6, start, len) >= 0) {
        v->has_zone = 1;
        v->offset = 0;
        t->zone_name = du_piece(start, p);
      } else if (t->clock && len <= 5 && *start >= 'A' && *start <= 'Z') {
        t->zone_name = du_piece(start, p);
      } else if (fuzzy || du_lookup(4, start, len) >= 0) {
        skip = 1;
      } else {
        return 0;
      }
    } else if (t->clock && (*p == '+' || *p == '-')) {
      int sign = *p++ == '-' ? -1 : 1;
      int h = du_digits(&p, 2), m = 0;
      if (du_accept(&p, ':') || du_digit(*p)) {
        m = du_digits(&p, 2);
      }
      if (h < 0 || m < 0 || h > 23 || m > 59) {
        return 0;
      }
      v->has_zone = 1;
      v->offset = sign * (3600 * h + 60 * m);
    } else {
      if (!fuzzy && du_lookup(4, p, 1) < 0 && *p != '\t' && *p != '\n' && *p != '(' &&
          *p != ')') {
        return 0;
      }
      p++;
      skip = 1;
    }
    if (skip && !ignored) {
      ignored = start;
    }
    if (!skip && ignored) {
      if (!py_absent(t->skipped)) {
        zxv_append(t->skipped, du_piece(ignored, start));
      }
      ignored = NULL;
    }
  }
  if (ignored && !py_absent(t->skipped)) {
    zxv_append(t->skipped, du_piece(ignored, p));
  }
  return du_assign_date(t, v) && v->h >= 0 && v->h < 24 && v->mi >= 0 && v->mi < 60 &&
         v->s >= 0 && v->s < 60 && v->us >= 0;
}

static Value du_parse(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value text = py_require_arg(args, n, 0, kw, "timestr");
  int top = zx_truth(zx_get(ctx, "top"));
  Value info = zx_get(ctx, "info");
  if (top) {
    Value custom = py_arg(args, n, 1, kw, "parserinfo", zx_null());
    if (!py_absent(custom)) {
      info = custom;
    }
  }
  Value base = py_arg(args, n, top ? 2 : 1, kw, "default", zx_null());
  if (py_absent(base)) {
    base = date_today(zx_null(), zx_array());
  }
  DuCivil v = {0};
  v.y = calendar_field(base, "year", 0);
  v.mo = calendar_field(base, "month", 0);
  v.d = calendar_field(base, "day", 0);
  v.h = calendar_field(base, "hour", 0);
  v.mi = calendar_field(base, "minute", 0);
  v.s = calendar_field(base, "second", 0);
  v.us = calendar_field(base, "microsecond", 0);
  DuTokens t = {0};
  t.month_at = t.weekday = -1;
  t.zone_name = zx_null();
  Value df = py_arg(args, n, 10, kw, "dayfirst", zx_null()),
        yf = py_arg(args, n, 11, kw, "yearfirst", zx_null());
  t.dayfirst = zx_truth(py_absent(df) ? zx_get(info, "dayfirst") : df);
  t.yearfirst = zx_truth(py_absent(yf) ? zx_get(info, "yearfirst") : yf);
  int tokens = zx_truth(py_arg(args, n, 12, kw, "fuzzy_with_tokens", zx_bool(0)));
  t.skipped = tokens ? zx_array() : zx_null();
  size_t length;
  char *buf = du_input(text, &length);
  int ok = strlen(buf) == length &&
           du_scan(buf, &t, &v,
                   tokens || zx_truth(py_arg(args, n, 13, kw, "fuzzy", zx_bool(0))));
  free(buf);
  if (!ok) {
    Value error =
        zx_call(zx_get(ctx, "ParserError"), "Unknown string format: %s", text);
    zx_set(error, "message", zx_join("Unknown string format: ", zxv_to_string(text)));
    zxv_throw(error);
  }
  Value zone = zx_get(base, "tzinfo");
  if (py_absent(zone)) {
    zone = zx_null();
  }
  if (!zx_truth(py_arg(args, n, top ? 3 : 2, kw, "ignoretz", zx_bool(0)))) {
    Value infos = py_arg(args, n, top ? 4 : 3, kw, "tzinfos", zx_null()),
          mapped = zx_undefined();
    if (!py_absent(infos)) {
      if (zx_equal(zxv_typeof(infos), "function")) {
        mapped = zx_call(infos, t.zone_name, v.has_zone ? zx(v.offset) : zx_null());
      } else if (!py_absent(t.zone_name)) {
        mapped = zxv_method1(infos, "get", t.zone_name);
      }
    }
    if (zxv_is_number(mapped)) {
      zone =
          dateutil_fixed(make_timedelta_us(zx_number(mapped) * 1000000LL), t.zone_name);
    } else if (!py_absent(mapped)) {
      zone = mapped;
    } else if (v.has_zone) {
      zone = du_zone_value(zx_get(ctx, "utc"), &v, 1);
    }
  }
  Value result = make_datetime(v.y, v.mo, v.d, v.h, v.mi, v.s, v.us, zone);
  return tokens ? py_tuple_from_array(zx_list(result, py_tuple_from_array(t.skipped)))
                : result;
}

static Value du_parser_ctor(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value info = py_arg(args, n, 0, kw, "info", zx_null());
  if (py_absent(info)) {
    info = zx_get(ctx, "info");
  }
  Value self = zx_props("info", info, "utc", zx_get(ctx, "utc"), "ParserError",
                        zx_get(ctx, "ParserError"));
  zx_set(self, "parse", zxv_bind(du_parse, self));
  return self;
}

static Value du_parser_module(Value utc) {
  Value cls = du_info_class(), error = du_error_type("ParserError", "ValueError");
  Value ctx = zx_props("utc", utc, "top", zx_bool(1), "info", zxv_call0(cls),
                       "ParserError", error);
  return zx_props("parserinfo", cls, "parser", zxv_bind(du_parser_ctor, ctx), "parse",
                  zxv_bind(du_parse, ctx), "isoparse",
                  zxv_bind(du_iso, zx_list(0, utc, 0)), "isoparser",
                  zxv_bind(du_iso_ctor, utc), "ParserError", error,
                  "UnknownTimezoneWarning",
                  du_error_type("UnknownTimezoneWarning", "RuntimeWarning"));
}
