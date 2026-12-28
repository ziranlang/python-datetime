#include "../python/py_common.h"
#include "../python/py_warnings.h"
#include "../python/py_members.h"
#include "../python/py_text.h"
#include <zx.h>

static Value date_class, datetime_class;
static Value tz_fromutc(Value self, Value args);
static Value zone_dst(Value self, Value args);
static Value civil_timezone(Value ctx, Value args);
static Value get_zone_info(Value ctx, Value args);
static Value dt_timetz(Value self, Value args);
static Value time_parse(Value ctx, Value args);
static Value time_replace(Value self, Value args);
static Value dt_astimezone(Value self, Value args);
static Value civil_ctime(Value self, Value args);
static Value tuple_of(Value self, int utc);
static Value civil_tuple(Value self, Value args);
static Value utc_tuple(Value self, Value args);
static Value from_week(Value dt, Value args);
static Value dt_ordinal(Value ctx, Value args);

#define DT_MINYEAR 1
#define DT_MAXYEAR 9999

#include "../time/gregorian.h"

static void checked_ordinal(long long n, int *y_out, int *m_out, int *d_out) {
  if (n < 1 || n > 3652059LL) {
    py_throw("ValueError", "ordinal out of range");
  }
  ziran_ord_to_ymd(n, y_out, m_out, d_out);
}

static void check_date(int y, int m, int d) {
  if (y < DT_MINYEAR || y > DT_MAXYEAR) {
    py_throw("ValueError", "year is out of range");
  }
  if (m < 1 || m > 12) {
    py_throw("ValueError", "month must be in 1..12");
  }
  int dim = ziran_days_in_month(y, m);
  if (d < 1 || d > dim) {
    py_throw("ValueError", "day is out of range for month");
  }
}

static void check_time(int h, int m, int s, int us) {
  if (h < 0 || h > 23) {
    py_throw("ValueError", "hour must be in 0..23");
  }
  if (m < 0 || m > 59) {
    py_throw("ValueError", "minute must be in 0..59");
  }
  if (s < 0 || s > 59) {
    py_throw("ValueError", "second must be in 0..59");
  }
  if (us < 0 || us > 999999) {
    py_throw("ValueError", "microsecond must be in 0..999999");
  }
}

static long long floor_div(long long a, long long b) {
  long long q = a / b;
  long long r = a % b;
  if (r != 0 && ((r < 0) != (b < 0))) {
    q--;
  }
  return q;
}

/* Compares two values for == != < <= > >=, numbered from 0. */
static int compared(long long a, long long b, int mode) {
  switch (mode) {
  case 0:
    return a == b;
  case 1:
    return a != b;
  case 2:
    return a < b;
  case 3:
    return a <= b;
  case 4:
    return a > b;
  default:
    return a >= b;
  }
}

static int incomparable(int mode, const char *message) {
  if (mode > 1) {
    py_throw("TypeError", message);
  }
  return mode == 1;
}

/* Hashes are integers that a double holds exactly. */
static Value hash_of(long long value) {
  return zxv_number((double)(value % 9007199254740881LL));
}

/* ---- timedelta ---- */

static zx_value make_timedelta_us(long long total_us);
static Value make_delta(long long days, long long secs, long long us);
static Value numeric_delta(Value context, Value result);

static long long td_total_us(zx_value td) {
  double d = zxv_as_number(zxv_get(td, zxv_string("days")));
  double s = zxv_as_number(zxv_get(td, zxv_string("seconds")));
  double u = zxv_as_number(zxv_get(td, zxv_string("microseconds")));
  return (long long)d * 86400000000LL + (long long)s * 1000000LL + (long long)u;
}

static zx_value td_total_seconds(zx_value self, zx_value args) {
  (void)args;
  return py_float(self, zx_number(zx_get(self, "days")) * 86400 +
                            zx_number(zx_get(self, "seconds")) +
                            zx_number(zx_get(self, "microseconds")) / 1000000.0);
}

/* Work on normalized fields. The full Python day range cannot be stored
 * as a single signed 64-bit count of microseconds. */
static Value td_signed(Value self, int negate) {
  long long days = (long long)zx_number(zx_get(self, "days"));
  long long secs = (long long)zx_number(zx_get(self, "seconds"));
  long long us = (long long)zx_number(zx_get(self, "microseconds"));
  if (!days && !secs && !us) {
    return self;
  }
  if (negate) {
    days = -days;
    if (secs || us) {
      days--;
      secs = 86400 - secs;
      if (us) {
        secs--;
        us = 1000000 - us;
      }
    }
    if (days < -999999999) {
      py_throw("OverflowError", "days=-1000000000; must have magnitude <= 999999999");
    }
  }
  return numeric_delta(self, make_delta(days, secs, us));
}

static Value td_neg(Value self, Value args) {
  (void)args;
  return td_signed(self, 1);
}

static Value td_pos(Value self, Value args) {
  (void)args;
  return td_signed(self, 0);
}

static Value td_abs(Value self, Value args) {
  (void)args;
  return td_signed(self, zx_number(zx_get(self, "days")) < 0);
}

static zx_value td_add(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (!py_absent(zxv_get(other, zxv_string("_td")))) {
    return numeric_delta(self,
                         make_timedelta_us(td_total_us(self) + td_total_us(other)));
  }
  if (!py_absent(zxv_get(other, zxv_string("_dt"))) ||
      !py_absent(zxv_get(other, zxv_string("_date")))) {
    return zxv_method1(other, "__add__", self);
  }
  py_throw("TypeError", "unsupported operand type(s) for +");
}

static zx_value td_sub(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (py_absent(zxv_get(other, zxv_string("_td")))) {
    py_throw("TypeError", "unsupported operand type(s) for -");
  }
  return numeric_delta(self, make_timedelta_us(td_total_us(self) - td_total_us(other)));
}

static zx_value td_mul(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (!py_is_real(other)) {
    py_throw("TypeError", "unsupported operand type(s) for *");
  }
  double k = zxv_as_number(other);
  return numeric_delta(
      self, make_timedelta_us((long long)llround((double)td_total_us(self) * k)));
}

static zx_value td_truediv(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (!py_absent(zxv_get(other, zxv_string("_td")))) {
    long long d = td_total_us(other);
    if (d == 0) {
      py_throw("ZeroDivisionError", "timedelta division by zero");
    }
    return py_float(self, (double)td_total_us(self) / (double)d);
  }
  if (py_is_real(other)) {
    double d = zxv_as_number(other);
    if (d == 0.0) {
      py_throw("ZeroDivisionError", "timedelta division by zero");
    }
    return numeric_delta(
        self, make_timedelta_us((long long)llround((double)td_total_us(self) / d)));
  }
  py_throw("TypeError", "unsupported operand type(s) for /");
}

static zx_value td_cmp(zx_value mode_val, zx_value args) {
  int mode = (int)zxv_as_number(mode_val);
  zx_value self = zxv_get(args, zxv_number(0));
  zx_value other = zxv_get(args, zxv_number(1));
  if (py_absent(other) || py_absent(zxv_get(other, zxv_string("_td")))) {
    return zxv_boolean(incomparable(mode, "can't compare timedelta to this type"));
  }
  return zxv_boolean(compared(td_total_us(self), td_total_us(other), mode));
}

static Value td_hash(Value self, Value args) {
  (void)args;
  return hash_of(td_total_us(self));
}

static zx_value td_bool(zx_value self, zx_value args) {
  (void)args;
  return zxv_boolean(td_total_us(self) != 0);
}

static zx_value td_str(zx_value self, zx_value args) {
  (void)args;
  long long days = (long long)zxv_as_number(zxv_get(self, zxv_string("days")));
  long long secs = (long long)zxv_as_number(zxv_get(self, zxv_string("seconds")));
  long long us = (long long)zxv_as_number(zxv_get(self, zxv_string("microseconds")));
  long long hh = secs / 3600;
  long long mm = (secs % 3600) / 60;
  long long ss = secs % 60;
  char buf[128];
  int pos = 0;
  if (days != 0) {
    pos += snprintf(buf + pos, sizeof(buf) - pos, "%lld %s, ", days,
                    (days == 1 || days == -1) ? "day" : "days");
  }
  pos += snprintf(buf + pos, sizeof(buf) - pos, "%lld:%02lld:%02lld", hh, mm, ss);
  if (us != 0) {
    snprintf(buf + pos, sizeof(buf) - pos, ".%06lld", us);
  }
  return zxv_string(buf);
}

static zx_value td_repr(zx_value self, zx_value args) {
  (void)args;
  long long days = (long long)zxv_as_number(zxv_get(self, zxv_string("days")));
  long long secs = (long long)zxv_as_number(zxv_get(self, zxv_string("seconds")));
  long long us = (long long)zxv_as_number(zxv_get(self, zxv_string("microseconds")));
  char buf[128];
  if (us) {
    snprintf(buf, sizeof(buf),
             "datetime.timedelta(days=%lld, seconds=%lld, microseconds=%lld)", days,
             secs, us);
  } else if (secs) {
    snprintf(buf, sizeof(buf), "datetime.timedelta(days=%lld, seconds=%lld)", days,
             secs);
  } else {
    snprintf(buf, sizeof(buf), "datetime.timedelta(days=%lld)", days);
  }
  return zxv_string(buf);
}

static zx_value bind_cmp(zx_value (*fn)(zx_value, zx_value), zx_value self, int mode) {
  /* Pack [mode, self] or just bind self? Using helper wrapper below. */
  (void)fn;
  (void)self;
  (void)mode;
  return zxv_undefined();
}

static zx_value td_eq(zx_value self, zx_value args) {
  return td_cmp(zxv_number(0), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value td_ne(zx_value self, zx_value args) {
  return td_cmp(zxv_number(1), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value td_lt(zx_value self, zx_value args) {
  return td_cmp(zxv_number(2), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value td_le(zx_value self, zx_value args) {
  return td_cmp(zxv_number(3), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value td_gt(zx_value self, zx_value args) {
  return td_cmp(zxv_number(4), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value td_ge(zx_value self, zx_value args) {
  return td_cmp(zxv_number(5), zxv_list(self, zxv_get(args, zxv_number(0))));
}

static zx_value make_timedelta_us(long long total_us) {
  long long total_secs = floor_div(total_us, 1000000LL);
  long long us = total_us - total_secs * 1000000LL;
  long long days = floor_div(total_secs, 86400LL);
  long long secs = total_secs - days * 86400LL;
  return make_delta(days, secs, us);
}

static Value make_delta(long long days, long long secs, long long us) {
  zx_value obj =
      zxv_record("_td", zxv_boolean(1), "days", zxv_number((double)days), "seconds",
                 zxv_number((double)secs), "microseconds", zxv_number((double)us));
  zxv_set(obj, zxv_string("total_seconds"), zxv_bind(td_total_seconds, obj));
  zx_set(obj, "__neg__", zxv_bind(td_neg, obj));
  zx_set(obj, "__pos__", zxv_bind(td_pos, obj));
  zx_set(obj, "__abs__", zxv_bind(td_abs, obj));
  zxv_set(obj, zxv_string("__add__"), zxv_bind(td_add, obj));
  zxv_set(obj, zxv_string("__radd__"), zxv_bind(td_add, obj));
  zxv_set(obj, zxv_string("__sub__"), zxv_bind(td_sub, obj));
  zxv_set(obj, zxv_string("__mul__"), zxv_bind(td_mul, obj));
  zxv_set(obj, zxv_string("__rmul__"), zxv_bind(td_mul, obj));
  zxv_set(obj, zxv_string("__truediv__"), zxv_bind(td_truediv, obj));
  zxv_set(obj, zxv_string("__bool__"), zxv_bind(td_bool, obj));
  zxv_set(obj, zxv_string("__str__"), zxv_bind(td_str, obj));
  zxv_set(obj, zxv_string("__repr__"), zxv_bind(td_repr, obj));
  zxv_set(obj, zxv_string("__eq__"), zxv_bind(td_eq, obj));
  zx_set(obj, "__hash__", zxv_bind(td_hash, obj));
  zxv_set(obj, zxv_string("__ne__"), zxv_bind(td_ne, obj));
  zxv_set(obj, zxv_string("__lt__"), zxv_bind(td_lt, obj));
  zxv_set(obj, zxv_string("__le__"), zxv_bind(td_le, obj));
  zxv_set(obj, zxv_string("__gt__"), zxv_bind(td_gt, obj));
  zxv_set(obj, zxv_string("__ge__"), zxv_bind(td_ge, obj));
  (void)bind_cmp;
  return obj;
}

static Value numeric_delta(Value context, Value result) {
  Value factory = py_numeric_factory(context);
  if (!py_absent(factory)) {
    zx_set(result, "$float", factory);
  }
  return result;
}

static zx_value timedelta_ctor(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  double days = zxv_as_number(py_arg(args, n, 0, kw, "days", zxv_number(0)));
  double secs = zxv_as_number(py_arg(args, n, 1, kw, "seconds", zxv_number(0)));
  double us = zxv_as_number(py_arg(args, n, 2, kw, "microseconds", zxv_number(0)));
  double ms = zxv_as_number(py_arg(args, n, 3, kw, "milliseconds", zxv_number(0)));
  double mins = zxv_as_number(py_arg(args, n, 4, kw, "minutes", zxv_number(0)));
  double hrs = zxv_as_number(py_arg(args, n, 5, kw, "hours", zxv_number(0)));
  double wks = zxv_as_number(py_arg(args, n, 6, kw, "weeks", zxv_number(0)));
  double total_us =
      ((((wks * 7.0 + days) * 24.0 + hrs) * 60.0 + mins) * 60.0 + secs) * 1000000.0 +
      ms * 1000.0 + us;
  return numeric_delta(ctx, make_timedelta_us((long long)llround(total_us)));
}

/* ---- timezone ---- */

static zx_value tz_utcoffset(zx_value self, zx_value args) {
  (void)args;
  return zxv_get(self, zxv_string("_offset"));
}

static zx_value tz_tzname(zx_value self, zx_value args) {
  (void)args;
  return zxv_get(self, zxv_string("_name"));
}

static Value tz_eq(Value self, Value args) {
  Value other = zx_get(args, 0);
  return zxv_boolean(!py_absent(other) && zx_truth(zx_get(other, "_tz")) &&
                     td_total_us(zx_get(self, "_offset")) ==
                         td_total_us(zx_get(other, "_offset")));
}

static Value tz_hash(Value self, Value args) {
  (void)args;
  return hash_of(td_total_us(zx_get(self, "_offset")));
}

static zx_value make_timezone(zx_value offset, zx_value name_val) {
  if (py_absent(name_val)) {
    long long us = td_total_us(offset);
    if (us == 0) {
      name_val = zxv_string("UTC");
    } else {
      char sign = us < 0 ? '-' : '+';
      long long abs_s = (us < 0 ? -us : us) / 1000000LL;
      char buf[32];
      snprintf(buf, sizeof(buf), "UTC%c%02lld:%02lld", sign, abs_s / 3600,
               (abs_s % 3600) / 60);
      name_val = zxv_string(buf);
    }
  }
  zx_value obj =
      zxv_record("_tz", zxv_boolean(1), "_offset", offset, "_name", name_val);
  zx_set(obj, "dst", zxv_bind(zone_dst, obj));
  zx_set(obj, "fromutc", zxv_bind(tz_fromutc, obj));
  zx_set(obj, "__eq__", zxv_bind(tz_eq, obj));
  zx_set(obj, "__hash__", zxv_bind(tz_hash, obj));
  zxv_set(obj, zxv_string("utcoffset"), zxv_bind(tz_utcoffset, obj));
  zxv_set(obj, zxv_string("tzname"), zxv_bind(tz_tzname, obj));
  zxv_set(obj, zxv_string("__str__"), zxv_bind(tz_tzname, obj));
  return obj;
}

static zx_value timezone_ctor(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  zx_value offset = py_require_arg(args, n, 0, kw, "offset");
  zx_value name = py_arg(args, n, 1, kw, "name", zxv_null());
  if (!zx_truth(zx_get(offset, "_td"))) {
    py_throw("TypeError", "offset must be a timedelta");
  }
  double seconds = zx_number(td_total_seconds(offset, zx_array()));
  if (seconds <= -86400 || seconds >= 86400) {
    py_throw("ValueError", "offset must be strictly between -24h and 24h");
  }
  Value zone = make_timezone(offset, name);
  zx_set(zone, "$type", ctx);
  return zone;
}

/* ---- date & datetime formatting ---- */

static const char *const WEEKDAYS[] = {"Monday", "Tuesday",  "Wednesday", "Thursday",
                                       "Friday", "Saturday", "Sunday"};
static const char *const WEEKDAYS_ABBR[] = {"Mon", "Tue", "Wed", "Thu",
                                            "Fri", "Sat", "Sun"};
static const char *const MONTHS[] = {
    "",     "January", "February",  "March",   "April",    "May",     "June",
    "July", "August",  "September", "October", "November", "December"};
static const char *const MONTHS_ABBR[] = {"",    "Jan", "Feb", "Mar", "Apr",
                                          "May", "Jun", "Jul", "Aug", "Sep",
                                          "Oct", "Nov", "Dec"};

static void iso_calendar_of(int y, int m, int d, int *iso_y, int *iso_w, int *iso_d) {
  int wd = ziran_weekday_of(y, m, d); /* 0..6 */
  *iso_d = wd + 1;
  long long ord = ziran_ymd_to_ord(y, m, d);
  /* Thursday of this ISO week determines ISO year. */
  long long thu = ord + (3 - wd);
  int ty, tm, td;
  checked_ordinal(thu, &ty, &tm, &td);
  *iso_y = ty;
  long long jan4 = ziran_ymd_to_ord(ty, 1, 4);
  int jan4_wd = ziran_weekday_of(ty, 1, 4);
  long long week1_mon = jan4 - jan4_wd;
  *iso_w = (int)((ord - week1_mon) / 7 + 1);
}

static void format_offset(char *out, Value offset, int colon) {
  long long seconds = td_total_us(offset) / 1000000LL;
  char sign = seconds < 0 ? '-' : '+';
  if (seconds < 0) {
    seconds = -seconds;
  }
  const char *sep = colon ? ":" : "";
  int n =
      sprintf(out, "%c%02lld%s%02lld", sign, seconds / 3600, sep, seconds / 60 % 60);
  if (seconds % 60) {
    sprintf(out + n, "%s%02lld", sep, seconds % 60);
  }
}

static zx_value format_strftime(Value self, const char *fmt, size_t flen, int y, int m,
                                int d, int hh, int mm, int ss, int us) {
  char *out = (char *)malloc(flen * 16 + 64);
  size_t pos = 0;
  int wd = ziran_weekday_of(y, m, d);
  int yday = (int)(ziran_ymd_to_ord(y, m, d) - ziran_ymd_to_ord(y, 1, 1) + 1);
  int iy, iw, id;
  iso_calendar_of(y, m, d, &iy, &iw, &id);
  for (size_t i = 0; i < flen; i++) {
    if (fmt[i] != '%' || i + 1 >= flen) {
      out[pos++] = fmt[i];
      continue;
    }
    char code = fmt[++i];
    if (code == 'z' || code == 'Z') {
      Value info =
          get_zone_info(zx_list(self, code == 'z' ? "utcoffset" : "tzname"), zx_null());
      if (!py_absent(info)) {
        if (code == 'z') {
          format_offset(out + pos, info, 0);
          pos += strlen(out + pos);
        } else {
          size_t len;
          char *name = py_cstr(info, &len);
          out = realloc(out, pos + len + flen * 16 + 64);
          memcpy(out + pos, name, len);
          pos += len;
          free(name);
        }
      }
    } else if (code == 'Y') {
      pos += (size_t)sprintf(out + pos, "%04d", y);
    } else if (code == 'y') {
      pos += (size_t)sprintf(out + pos, "%02d", y % 100);
    } else if (code == 'm') {
      pos += (size_t)sprintf(out + pos, "%02d", m);
    } else if (code == 'd') {
      pos += (size_t)sprintf(out + pos, "%02d", d);
    } else if (code == 'H') {
      pos += (size_t)sprintf(out + pos, "%02d", hh);
    } else if (code == 'I') {
      int h12 = hh % 12;
      if (h12 == 0) {
        h12 = 12;
      }
      pos += (size_t)sprintf(out + pos, "%02d", h12);
    } else if (code == 'p') {
      pos += (size_t)sprintf(out + pos, "%s", hh < 12 ? "AM" : "PM");
    } else if (code == 'M') {
      pos += (size_t)sprintf(out + pos, "%02d", mm);
    } else if (code == 'S') {
      pos += (size_t)sprintf(out + pos, "%02d", ss);
    } else if (code == 'f') {
      pos += (size_t)sprintf(out + pos, "%06d", us);
    } else if (code == 'j') {
      pos += (size_t)sprintf(out + pos, "%03d", yday);
    } else if (code == 'w') {
      pos += (size_t)sprintf(out + pos, "%d", (wd + 1) % 7);
    } else if (code == 'u') {
      pos += (size_t)sprintf(out + pos, "%d", id);
    } else if (code == 'V') {
      pos += (size_t)sprintf(out + pos, "%02d", iw);
    } else if (code == 'G') {
      pos += (size_t)sprintf(out + pos, "%04d", iy);
    } else if (code == 'a') {
      pos += (size_t)sprintf(out + pos, "%s", WEEKDAYS_ABBR[wd]);
    } else if (code == 'A') {
      pos += (size_t)sprintf(out + pos, "%s", WEEKDAYS[wd]);
    } else if (code == 'b') {
      pos += (size_t)sprintf(out + pos, "%s", MONTHS_ABBR[m]);
    } else if (code == 'B') {
      pos += (size_t)sprintf(out + pos, "%s", MONTHS[m]);
    } else if (code == 'F') {
      pos += (size_t)sprintf(out + pos, "%04d-%02d-%02d", y, m, d);
    } else if (code == 'T') {
      pos += (size_t)sprintf(out + pos, "%02d:%02d:%02d", hh, mm, ss);
    } else if (code == '%') {
      out[pos++] = '%';
    } else {
      out[pos++] = '%';
      out[pos++] = code;
    }
  }
  zx_value res = py_str_n(out, pos);
  free(out);
  return res;
}

/* ---- date ---- */

static zx_value make_date(int y, int m, int d);
static zx_value make_datetime(int y, int m, int d, int hh, int mm, int ss, int us,
                              zx_value tz);

static zx_value date_isoformat(zx_value self, zx_value args) {
  (void)args;
  char buf[32];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
           (int)zxv_as_number(zxv_get(self, zxv_string("year"))),
           (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
           (int)zxv_as_number(zxv_get(self, zxv_string("day"))));
  return zxv_string(buf);
}

static zx_value date_toordinal(zx_value self, zx_value args) {
  (void)args;
  return zxv_number(
      (double)ziran_ymd_to_ord((int)zxv_as_number(zxv_get(self, zxv_string("year"))),
                               (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
                               (int)zxv_as_number(zxv_get(self, zxv_string("day")))));
}

static zx_value date_weekday(zx_value self, zx_value args) {
  (void)args;
  return zxv_number(
      (double)ziran_weekday_of((int)zxv_as_number(zxv_get(self, zxv_string("year"))),
                               (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
                               (int)zxv_as_number(zxv_get(self, zxv_string("day")))));
}

static zx_value date_isoweekday(zx_value self, zx_value args) {
  return zxv_number(zxv_as_number(date_weekday(self, args)) + 1.0);
}

static zx_value date_isocalendar(zx_value self, zx_value args) {
  (void)args;
  int iy, iw, id;
  iso_calendar_of((int)zxv_as_number(zxv_get(self, zxv_string("year"))),
                  (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
                  (int)zxv_as_number(zxv_get(self, zxv_string("day"))), &iy, &iw, &id);
  return py_tuple_from_array(zxv_list(zxv_number(iy), zxv_number(iw), zxv_number(id)));
}

static zx_value date_strftime(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  size_t flen = 0;
  char *fmt = py_cstr(py_require_arg(args, n, 0, kw, "format"), &flen);
  zx_value res = format_strftime(
      self, fmt, flen, (int)zxv_as_number(zxv_get(self, zxv_string("year"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("day"))), 0, 0, 0, 0);
  free(fmt);
  return res;
}

static zx_value date_replace(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  int y = (int)zxv_as_number(
      py_arg(args, n, 0, kw, "year", zxv_get(self, zxv_string("year"))));
  int m = (int)zxv_as_number(
      py_arg(args, n, 1, kw, "month", zxv_get(self, zxv_string("month"))));
  int d = (int)zxv_as_number(
      py_arg(args, n, 2, kw, "day", zxv_get(self, zxv_string("day"))));
  return make_date(y, m, d);
}

static Value apply_relative(Value self, Value delta, int sign);

static zx_value date_add(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (zx_truth(zx_get(other, "$relative"))) {
    return apply_relative(self, other, 1);
  }
  if (py_absent(zxv_get(other, zxv_string("_td")))) {
    py_throw("TypeError", "unsupported operand type(s) for +");
  }
  long long ord = (long long)zxv_as_number(date_toordinal(self, zxv_array())) +
                  (long long)zxv_as_number(zxv_get(other, zxv_string("days")));
  int y, m, d;
  checked_ordinal(ord, &y, &m, &d);
  return make_date(y, m, d);
}

static zx_value date_sub(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (zx_truth(zx_get(other, "$relative"))) {
    return apply_relative(self, other, -1);
  }
  if (!py_absent(zxv_get(other, zxv_string("_td")))) {
    long long ord = (long long)zxv_as_number(date_toordinal(self, zxv_array())) -
                    (long long)zxv_as_number(zxv_get(other, zxv_string("days")));
    int y, m, d;
    checked_ordinal(ord, &y, &m, &d);
    return make_date(y, m, d);
  }
  if (!py_absent(zxv_get(other, zxv_string("_date")))) {
    long long diff = (long long)zxv_as_number(date_toordinal(self, zxv_array())) -
                     (long long)zxv_as_number(date_toordinal(other, zxv_array()));
    return make_timedelta_us(diff * 86400000000LL);
  }
  py_throw("TypeError", "unsupported operand type(s) for -");
}

static long long date_ordinal(Value date) {
  return ziran_ymd_to_ord((int)zxv_as_number(zx_get(date, "year")),
                          (int)zxv_as_number(zx_get(date, "month")),
                          (int)zxv_as_number(zx_get(date, "day")));
}

static int date_cmp_val(zx_value a, zx_value b, int mode) {
  if (py_absent(b) || py_absent(zxv_get(b, zxv_string("_date"))) ||
      !py_absent(zxv_get(b, zxv_string("_dt")))) {
    return incomparable(mode, "can't compare date to this type");
  }
  return compared(date_ordinal(a), date_ordinal(b), mode);
}

static Value date_hash(Value self, Value args) {
  (void)args;
  return hash_of(date_ordinal(self));
}

static zx_value date_eq(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 0));
}

static zx_value date_ne(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 1));
}

static zx_value date_lt(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 2));
}

static zx_value date_le(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 3));
}

static zx_value date_gt(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 4));
}

static zx_value date_ge(zx_value self, zx_value args) {
  return zxv_boolean(date_cmp_val(self, zxv_get(args, zxv_number(0)), 5));
}

static zx_value date_repr(zx_value self, zx_value args) {
  (void)args;
  char buf[64];
  snprintf(buf, sizeof(buf), "datetime.date(%d, %d, %d)",
           (int)zxv_as_number(zxv_get(self, zxv_string("year"))),
           (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
           (int)zxv_as_number(zxv_get(self, zxv_string("day"))));
  return zxv_string(buf);
}

static zx_value make_date(int y, int m, int d) {
  check_date(y, m, d);
  zx_value obj = zxv_record("_date", zxv_boolean(1), "year", zxv_number(y), "month",
                            zxv_number(m), "day", zxv_number(d));
  zx_set(obj, "$type", date_class);
  zx_set(obj, "ctime", zxv_bind(civil_ctime, obj));
  zx_set(obj, "timetuple", zxv_bind(civil_tuple, obj));
  zxv_set(obj, zxv_string("isoformat"), zxv_bind(date_isoformat, obj));
  zxv_set(obj, zxv_string("toordinal"), zxv_bind(date_toordinal, obj));
  zxv_set(obj, zxv_string("weekday"), zxv_bind(date_weekday, obj));
  zxv_set(obj, zxv_string("isoweekday"), zxv_bind(date_isoweekday, obj));
  zxv_set(obj, zxv_string("isocalendar"), zxv_bind(date_isocalendar, obj));
  zxv_set(obj, zxv_string("strftime"), zxv_bind(date_strftime, obj));
  zxv_set(obj, zxv_string("replace"), zxv_bind(date_replace, obj));
  zxv_set(obj, zxv_string("__add__"), zxv_bind(date_add, obj));
  zxv_set(obj, zxv_string("__sub__"), zxv_bind(date_sub, obj));
  zxv_set(obj, zxv_string("__str__"), zxv_bind(date_isoformat, obj));
  zxv_set(obj, zxv_string("__repr__"), zxv_bind(date_repr, obj));
  zxv_set(obj, zxv_string("__eq__"), zxv_bind(date_eq, obj));
  zx_set(obj, "__hash__", zxv_bind(date_hash, obj));
  zxv_set(obj, zxv_string("__ne__"), zxv_bind(date_ne, obj));
  zxv_set(obj, zxv_string("__lt__"), zxv_bind(date_lt, obj));
  zxv_set(obj, zxv_string("__le__"), zxv_bind(date_le, obj));
  zxv_set(obj, zxv_string("__gt__"), zxv_bind(date_gt, obj));
  zxv_set(obj, zxv_string("__ge__"), zxv_bind(date_ge, obj));
  return obj;
}

static zx_value date_ctor(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  int y = (int)zxv_as_number(py_require_arg(args, n, 0, kw, "year"));
  int m = (int)zxv_as_number(py_require_arg(args, n, 1, kw, "month"));
  int d = (int)zxv_as_number(py_require_arg(args, n, 2, kw, "day"));
  return make_date(y, m, d);
}

static zx_value date_fromordinal(zx_value ctx, zx_value args) {
  (void)ctx;
  int y, m, d;
  checked_ordinal((long long)zxv_as_number(zxv_get(args, zxv_number(0))), &y, &m, &d);
  return make_date(y, m, d);
}

static zx_value date_fromisoformat(zx_value ctx, zx_value args) {
  (void)ctx;
  size_t len = 0;
  char *s = py_cstr(zxv_get(args, zxv_number(0)), &len);
  int y = 0, m = 0, d = 0;
  int ok = (len == 10 && s[4] == '-' && s[7] == '-' &&
            sscanf(s, "%4d-%2d-%2d", &y, &m, &d) == 3) ||
           (len == 8 && sscanf(s, "%4d%2d%2d", &y, &m, &d) == 3);
  free(s);
  if (!ok) {
    py_throw("ValueError", "Invalid isoformat string");
  }
  return make_date(y, m, d);
}

static zx_value date_fromtimestamp(zx_value ctx, zx_value args) {
  (void)ctx;
  double sec = zxv_as_number(zxv_get(args, zxv_number(0)));
  long long days = floor_div((long long)floor(sec), 86400LL);
  long long ord = ziran_ymd_to_ord(1970, 1, 1) + days;
  int y, m, d;
  checked_ordinal(ord, &y, &m, &d);
  return make_date(y, m, d);
}

static zx_value date_today(zx_value ctx, zx_value args) {
  (void)args;
  return date_fromtimestamp(ctx, zxv_list(zxv_number(zxv_now() / 1000.0)));
}

/* ---- time ---- */

static zx_value time_isoformat(zx_value self, zx_value args) {
  (void)args;
  int hh = (int)zxv_as_number(zxv_get(self, zxv_string("hour")));
  int mm = (int)zxv_as_number(zxv_get(self, zxv_string("minute")));
  int ss = (int)zxv_as_number(zxv_get(self, zxv_string("second")));
  int us = (int)zxv_as_number(zxv_get(self, zxv_string("microsecond")));
  char buf[32];
  if (us) {
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%06d", hh, mm, ss, us);
  } else {
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, mm, ss);
  }
  Value offset = get_zone_info(zx_list(self, "utcoffset"), zx_null());
  if (!py_absent(offset)) {
    format_offset(buf + strlen(buf), offset, 1);
  }
  return zxv_string(buf);
}

static zx_value time_strftime(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  size_t flen = 0;
  char *fmt = py_cstr(py_require_arg(args, n, 0, kw, "format"), &flen);
  zx_value res =
      format_strftime(self, fmt, flen, 1900, 1, 1,
                      (int)zxv_as_number(zxv_get(self, zxv_string("hour"))),
                      (int)zxv_as_number(zxv_get(self, zxv_string("minute"))),
                      (int)zxv_as_number(zxv_get(self, zxv_string("second"))),
                      (int)zxv_as_number(zxv_get(self, zxv_string("microsecond"))));
  free(fmt);
  return res;
}

/* Moves a time with a zone to UTC. Returns whether it has one. */
static int utc_shift(Value moment, long long *at) {
  Value offset = get_zone_info(zx_list(moment, "utcoffset"), zx_undefined());
  if (py_absent(offset)) {
    return 0;
  }
  *at -= td_total_us(offset);
  return 1;
}

static long long time_us(Value time) {
  return ((long long)zxv_as_number(zx_get(time, "hour")) * 3600 +
          (long long)zxv_as_number(zx_get(time, "minute")) * 60 +
          (long long)zxv_as_number(zx_get(time, "second"))) *
             1000000LL +
         (long long)zxv_as_number(zx_get(time, "microsecond"));
}

static Value time_cmp(Value self, Value args, int mode) {
  Value other = zx_get(args, 0);
  if (py_absent(other) || py_absent(zx_get(other, "_time"))) {
    return zxv_boolean(incomparable(mode, "can't compare time to this type"));
  }
  long long a = time_us(self), b = time_us(other);
  if (utc_shift(self, &a) != utc_shift(other, &b)) {
    return zxv_boolean(
        incomparable(mode, "can't compare offset-naive and offset-aware times"));
  }
  return zxv_boolean(compared(a, b, mode));
}

static Value time_eq(Value self, Value args) {
  return time_cmp(self, args, 0);
}

static Value time_ne(Value self, Value args) {
  return time_cmp(self, args, 1);
}

static Value time_lt(Value self, Value args) {
  return time_cmp(self, args, 2);
}

static Value time_le(Value self, Value args) {
  return time_cmp(self, args, 3);
}

static Value time_gt(Value self, Value args) {
  return time_cmp(self, args, 4);
}

static Value time_ge(Value self, Value args) {
  return time_cmp(self, args, 5);
}

static Value time_hash(Value self, Value args) {
  (void)args;
  long long at = time_us(self);
  utc_shift(self, &at);
  return hash_of(at);
}

/* The repr omits the parts that are zero from the right, as CPython prints it. */
static zx_value time_repr(zx_value self, zx_value args) {
  (void)args;
  int hh = (int)zxv_as_number(zxv_get(self, zxv_string("hour")));
  int mm = (int)zxv_as_number(zxv_get(self, zxv_string("minute")));
  int ss = (int)zxv_as_number(zxv_get(self, zxv_string("second")));
  int us = (int)zxv_as_number(zxv_get(self, zxv_string("microsecond")));
  char buf[80];
  if (us) {
    snprintf(buf, sizeof(buf), "datetime.time(%d, %d, %d, %d)", hh, mm, ss, us);
  } else if (ss) {
    snprintf(buf, sizeof(buf), "datetime.time(%d, %d, %d)", hh, mm, ss);
  } else if (mm) {
    snprintf(buf, sizeof(buf), "datetime.time(%d, %d)", hh, mm);
  } else {
    snprintf(buf, sizeof(buf), "datetime.time(%d)", hh);
  }
  return zxv_string(buf);
}

static zx_value dt_repr(zx_value self, zx_value args) {
  (void)args;
  int y = (int)zxv_as_number(zxv_get(self, zxv_string("year")));
  int m = (int)zxv_as_number(zxv_get(self, zxv_string("month")));
  int d = (int)zxv_as_number(zxv_get(self, zxv_string("day")));
  int hh = (int)zxv_as_number(zxv_get(self, zxv_string("hour")));
  int mm = (int)zxv_as_number(zxv_get(self, zxv_string("minute")));
  int ss = (int)zxv_as_number(zxv_get(self, zxv_string("second")));
  int us = (int)zxv_as_number(zxv_get(self, zxv_string("microsecond")));
  char buf[112];
  if (us) {
    snprintf(buf, sizeof(buf), "datetime.datetime(%d, %d, %d, %d, %d, %d, %d)", y, m, d,
             hh, mm, ss, us);
  } else if (ss) {
    snprintf(buf, sizeof(buf), "datetime.datetime(%d, %d, %d, %d, %d, %d)", y, m, d, hh,
             mm, ss);
  } else if (mm || hh) {
    snprintf(buf, sizeof(buf), "datetime.datetime(%d, %d, %d, %d, %d)", y, m, d, hh,
             mm);
  } else {
    snprintf(buf, sizeof(buf), "datetime.datetime(%d, %d, %d)", y, m, d);
  }
  return zxv_string(buf);
}

static zx_value make_time(int hh, int mm, int ss, int us, zx_value tz) {
  check_time(hh, mm, ss, us);
  zx_value obj = zxv_record("_time", zxv_boolean(1), "hour", zxv_number(hh), "minute",
                            zxv_number(mm), "second", zxv_number(ss), "microsecond",
                            zxv_number(us), "tzinfo", tz);
  zx_set(obj, "fold", 0);
  zx_set(obj, "utcoffset", zxv_bind(get_zone_info, zx_list(obj, "utcoffset")));
  zx_set(obj, "tzname", zxv_bind(get_zone_info, zx_list(obj, "tzname")));
  zx_set(obj, "dst", zxv_bind(get_zone_info, zx_list(obj, "dst")));
  zx_set(obj, "replace", zxv_bind(time_replace, obj));
  zx_set(obj, "__eq__", zxv_bind(time_eq, obj));
  zx_set(obj, "__ne__", zxv_bind(time_ne, obj));
  zx_set(obj, "__lt__", zxv_bind(time_lt, obj));
  zx_set(obj, "__le__", zxv_bind(time_le, obj));
  zx_set(obj, "__gt__", zxv_bind(time_gt, obj));
  zx_set(obj, "__ge__", zxv_bind(time_ge, obj));
  zx_set(obj, "__hash__", zxv_bind(time_hash, obj));
  zxv_set(obj, zxv_string("isoformat"), zxv_bind(time_isoformat, obj));
  zxv_set(obj, zxv_string("strftime"), zxv_bind(time_strftime, obj));
  zxv_set(obj, zxv_string("__str__"), zxv_bind(time_isoformat, obj));
  zxv_set(obj, zxv_string("__repr__"), zxv_bind(time_repr, obj));
  return obj;
}

static Value with_fold(Value obj, Value fold) {
  if (!zx_equal(fold, 0) && !zx_equal(fold, 1)) {
    py_throw("ValueError", "fold must be either 0 or 1");
  }
  zx_set(obj, "fold", fold);
  return obj;
}

static zx_value time_ctor(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  int hh = (int)zxv_as_number(py_arg(args, n, 0, kw, "hour", zxv_number(0)));
  int mm = (int)zxv_as_number(py_arg(args, n, 1, kw, "minute", zxv_number(0)));
  int ss = (int)zxv_as_number(py_arg(args, n, 2, kw, "second", zxv_number(0)));
  int us = (int)zxv_as_number(py_arg(args, n, 3, kw, "microsecond", zxv_number(0)));
  zx_value tz = py_arg(args, n, 4, kw, "tzinfo", zxv_null());
  Value obj = make_time(hh, mm, ss, us, tz);
  Value fold = py_arg(args, n, 5, kw, "fold", zx(0));
  return with_fold(obj, fold);
}

/* ---- datetime ---- */

static long long dt_to_epoch_us(zx_value dt) {
  long long ord = ziran_ymd_to_ord((int)zxv_as_number(zxv_get(dt, zxv_string("year"))),
                                   (int)zxv_as_number(zxv_get(dt, zxv_string("month"))),
                                   (int)zxv_as_number(zxv_get(dt, zxv_string("day"))));
  long long hh = (long long)zxv_as_number(zxv_get(dt, zxv_string("hour")));
  long long mm = (long long)zxv_as_number(zxv_get(dt, zxv_string("minute")));
  long long ss = (long long)zxv_as_number(zxv_get(dt, zxv_string("second")));
  long long us = (long long)zxv_as_number(zxv_get(dt, zxv_string("microsecond")));
  long long epoch_days = ord - ziran_ymd_to_ord(1970, 1, 1);
  return ((epoch_days * 24LL + hh) * 60LL + mm) * 60LL * 1000000LL + ss * 1000000LL +
         us;
}

static zx_value epoch_us_to_dt(long long total_us, zx_value tz) {
  long long total_secs = floor_div(total_us, 1000000LL);
  int us = (int)(total_us - total_secs * 1000000LL);
  long long days = floor_div(total_secs, 86400LL);
  long long rem = total_secs - days * 86400LL;
  int hh = (int)(rem / 3600);
  int mm = (int)((rem % 3600) / 60);
  int ss = (int)(rem % 60);
  int y, m, d;
  checked_ordinal(ziran_ymd_to_ord(1970, 1, 1) + days, &y, &m, &d);
  return make_datetime(y, m, d, hh, mm, ss, us, tz);
}

static zx_value dt_isoformat(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  zx_value sep_val = py_arg(args, n, 0, kw, "sep", zxv_string("T"));
  char *sep = py_cstr(sep_val, NULL);
  int y = (int)zxv_as_number(zxv_get(self, zxv_string("year")));
  int m = (int)zxv_as_number(zxv_get(self, zxv_string("month")));
  int d = (int)zxv_as_number(zxv_get(self, zxv_string("day")));
  int hh = (int)zxv_as_number(zxv_get(self, zxv_string("hour")));
  int mm = (int)zxv_as_number(zxv_get(self, zxv_string("minute")));
  int ss = (int)zxv_as_number(zxv_get(self, zxv_string("second")));
  int us = (int)zxv_as_number(zxv_get(self, zxv_string("microsecond")));
  char buf[96];
  int pos = snprintf(buf, sizeof(buf), "%04d-%02d-%02d%s%02d:%02d:%02d", y, m, d, sep,
                     hh, mm, ss);
  if (us) {
    pos += snprintf(buf + pos, sizeof(buf) - pos, ".%06d", us);
  }
  Value offset = get_zone_info(zx_list(self, "utcoffset"), zx_null());
  if (!py_absent(offset)) {
    format_offset(buf + strlen(buf), offset, 1);
  }
  free(sep);
  return zxv_string(buf);
}

static zx_value dt_str(zx_value self, zx_value args) {
  (void)args;
  return dt_isoformat(self, zxv_list(zxv_string(" ")));
}

static zx_value dt_date(zx_value self, zx_value args) {
  (void)args;
  return make_date((int)zxv_as_number(zxv_get(self, zxv_string("year"))),
                   (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
                   (int)zxv_as_number(zxv_get(self, zxv_string("day"))));
}

static zx_value dt_time(zx_value self, zx_value args) {
  (void)args;
  return with_fold(
      make_time((int)zxv_as_number(zxv_get(self, zxv_string("hour"))),
                (int)zxv_as_number(zxv_get(self, zxv_string("minute"))),
                (int)zxv_as_number(zxv_get(self, zxv_string("second"))),
                (int)zxv_as_number(zxv_get(self, zxv_string("microsecond"))),
                zxv_null()),
      zx_get(self, "fold"));
}

static zx_value dt_timestamp(zx_value self, zx_value args) {
  (void)args;
  long long us = dt_to_epoch_us(self);
  utc_shift(self, &us);
  return zxv_number((double)us / 1000000.0);
}

static zx_value dt_strftime(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  size_t flen = 0;
  char *fmt = py_cstr(py_require_arg(args, n, 0, kw, "format"), &flen);
  zx_value res = format_strftime(
      self, fmt, flen, (int)zxv_as_number(zxv_get(self, zxv_string("year"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("month"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("day"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("hour"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("minute"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("second"))),
      (int)zxv_as_number(zxv_get(self, zxv_string("microsecond"))));
  free(fmt);
  return res;
}

static zx_value dt_replace(zx_value self, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  return with_fold(
      make_datetime(
          (int)zxv_as_number(
              py_arg(args, n, 0, kw, "year", zxv_get(self, zxv_string("year")))),
          (int)zxv_as_number(
              py_arg(args, n, 1, kw, "month", zxv_get(self, zxv_string("month")))),
          (int)zxv_as_number(
              py_arg(args, n, 2, kw, "day", zxv_get(self, zxv_string("day")))),
          (int)zxv_as_number(
              py_arg(args, n, 3, kw, "hour", zxv_get(self, zxv_string("hour")))),
          (int)zxv_as_number(
              py_arg(args, n, 4, kw, "minute", zxv_get(self, zxv_string("minute")))),
          (int)zxv_as_number(
              py_arg(args, n, 5, kw, "second", zxv_get(self, zxv_string("second")))),
          (int)zxv_as_number(py_arg(args, n, 6, kw, "microsecond",
                                    zxv_get(self, zxv_string("microsecond")))),
          py_arg(args, n, 7, kw, "tzinfo", zxv_get(self, zxv_string("tzinfo")))),
      py_arg(args, n, 8, kw, "fold", zx_get(self, "fold")));
}

static zx_value dt_add(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (zx_truth(zx_get(other, "$relative"))) {
    return apply_relative(self, other, 1);
  }
  if (py_absent(zxv_get(other, zxv_string("_td")))) {
    py_throw("TypeError", "unsupported operand type(s) for +");
  }
  return epoch_us_to_dt(dt_to_epoch_us(self) + td_total_us(other),
                        zxv_get(self, zxv_string("tzinfo")));
}

static zx_value dt_sub(zx_value self, zx_value args) {
  zx_value other = zxv_get(args, zxv_number(0));
  if (zx_truth(zx_get(other, "$relative"))) {
    return apply_relative(self, other, -1);
  }
  if (!py_absent(zxv_get(other, zxv_string("_td")))) {
    return epoch_us_to_dt(dt_to_epoch_us(self) - td_total_us(other),
                          zxv_get(self, zxv_string("tzinfo")));
  }
  if (!py_absent(zxv_get(other, zxv_string("_dt")))) {
    long long left = dt_to_epoch_us(self), right = dt_to_epoch_us(other);
    if (!zx_equal(zx_get(self, "tzinfo"), zx_get(other, "tzinfo")) &&
        utc_shift(self, &left) != utc_shift(other, &right)) {
      py_throw("TypeError", "can't subtract offset-naive and offset-aware datetimes");
    }
    return make_timedelta_us(left - right);
  }
  py_throw("TypeError", "unsupported operand type(s) for -");
}

static int fold_changes_offset(Value dt, long long instant) {
  Value other = epoch_us_to_dt(dt_to_epoch_us(dt), zx_get(dt, "tzinfo"));
  zx_set(other, "fold", 1 - zx_number(zx_get(dt, "fold")));
  long long at = dt_to_epoch_us(other);
  utc_shift(other, &at);
  return instant != at;
}

static int dt_cmp_val(zx_value a, zx_value b, int mode) {
  if (py_absent(b) || py_absent(zxv_get(b, zxv_string("_dt")))) {
    return incomparable(mode, "can't compare datetime to this type");
  }
  long long ua = dt_to_epoch_us(a), ub = dt_to_epoch_us(b);
  if (zx_equal(zx_get(a, "tzinfo"), zx_get(b, "tzinfo"))) {
    return compared(ua, ub, mode);
  }
  if (utc_shift(a, &ua) != utc_shift(b, &ub)) {
    return incomparable(mode, "can't compare offset-naive and offset-aware datetimes");
  }
  if (mode < 2 && ua == ub &&
      (fold_changes_offset(a, ua) || fold_changes_offset(b, ub))) {
    return mode == 1;
  }
  return compared(ua, ub, mode);
}

static Value dt_hash(Value self, Value args) {
  (void)args;
  long long at = dt_to_epoch_us(self);
  if (zx_truth(zx_get(self, "fold"))) {
    self = epoch_us_to_dt(at, zx_get(self, "tzinfo"));
  }
  utc_shift(self, &at);
  return hash_of(at);
}

static zx_value dt_eq(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 0));
}

static zx_value dt_ne(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 1));
}

static zx_value dt_lt(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 2));
}

static zx_value dt_le(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 3));
}

static zx_value dt_gt(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 4));
}

static zx_value dt_ge(zx_value self, zx_value args) {
  return zxv_boolean(dt_cmp_val(self, zxv_get(args, zxv_number(0)), 5));
}

static zx_value make_datetime(int y, int m, int d, int hh, int mm, int ss, int us,
                              zx_value tz) {
  check_date(y, m, d);
  check_time(hh, mm, ss, us);
  zx_value obj =
      zxv_record("_date", zxv_boolean(1), "_dt", zxv_boolean(1), "year", zxv_number(y),
                 "month", zxv_number(m), "day", zxv_number(d), "hour", zxv_number(hh),
                 "minute", zxv_number(mm), "second", zxv_number(ss), "microsecond",
                 zxv_number(us), "tzinfo", tz);
  zx_set(obj, "$type", datetime_class);
  zx_set(obj, "ctime", zxv_bind(civil_ctime, obj));
  zx_set(obj, "timetuple", zxv_bind(civil_tuple, obj));
  zx_set(obj, "fold", 0);
  zx_set(obj, "utcoffset", zxv_bind(get_zone_info, zx_list(obj, "utcoffset")));
  zx_set(obj, "tzname", zxv_bind(get_zone_info, zx_list(obj, "tzname")));
  zx_set(obj, "dst", zxv_bind(get_zone_info, zx_list(obj, "dst")));
  zx_set(obj, "timetz", zxv_bind(dt_timetz, obj));
  zx_set(obj, "utctimetuple", zxv_bind(utc_tuple, obj));
  zx_set(obj, "astimezone", zxv_bind(dt_astimezone, obj));
  zxv_set(obj, zxv_string("isoformat"), zxv_bind(dt_isoformat, obj));
  zxv_set(obj, zxv_string("date"), zxv_bind(dt_date, obj));
  zxv_set(obj, zxv_string("time"), zxv_bind(dt_time, obj));
  zxv_set(obj, zxv_string("timestamp"), zxv_bind(dt_timestamp, obj));
  zxv_set(obj, zxv_string("toordinal"), zxv_bind(date_toordinal, obj));
  zxv_set(obj, zxv_string("weekday"), zxv_bind(date_weekday, obj));
  zxv_set(obj, zxv_string("isoweekday"), zxv_bind(date_isoweekday, obj));
  zxv_set(obj, zxv_string("isocalendar"), zxv_bind(date_isocalendar, obj));
  zxv_set(obj, zxv_string("strftime"), zxv_bind(dt_strftime, obj));
  zxv_set(obj, zxv_string("replace"), zxv_bind(dt_replace, obj));
  zxv_set(obj, zxv_string("__add__"), zxv_bind(dt_add, obj));
  zxv_set(obj, zxv_string("__sub__"), zxv_bind(dt_sub, obj));
  zxv_set(obj, zxv_string("__str__"), zxv_bind(dt_str, obj));
  zxv_set(obj, zxv_string("__repr__"), zxv_bind(dt_repr, obj));
  zxv_set(obj, zxv_string("__eq__"), zxv_bind(dt_eq, obj));
  zx_set(obj, "__hash__", zxv_bind(dt_hash, obj));
  zxv_set(obj, zxv_string("__ne__"), zxv_bind(dt_ne, obj));
  zxv_set(obj, zxv_string("__lt__"), zxv_bind(dt_lt, obj));
  zxv_set(obj, zxv_string("__le__"), zxv_bind(dt_le, obj));
  zxv_set(obj, zxv_string("__gt__"), zxv_bind(dt_gt, obj));
  zxv_set(obj, zxv_string("__ge__"), zxv_bind(dt_ge, obj));
  return obj;
}

static zx_value dt_ctor(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  int y = (int)zxv_as_number(py_require_arg(args, n, 0, kw, "year"));
  int m = (int)zxv_as_number(py_require_arg(args, n, 1, kw, "month"));
  int d = (int)zxv_as_number(py_require_arg(args, n, 2, kw, "day"));
  int hh = (int)zxv_as_number(py_arg(args, n, 3, kw, "hour", zxv_number(0)));
  int mm = (int)zxv_as_number(py_arg(args, n, 4, kw, "minute", zxv_number(0)));
  int ss = (int)zxv_as_number(py_arg(args, n, 5, kw, "second", zxv_number(0)));
  int us = (int)zxv_as_number(py_arg(args, n, 6, kw, "microsecond", zxv_number(0)));
  zx_value tz = py_arg(args, n, 7, kw, "tzinfo", zxv_null());
  Value obj = make_datetime(y, m, d, hh, mm, ss, us, tz);
  Value fold = py_arg(args, n, 8, kw, "fold", zx(0));
  return with_fold(obj, fold);
}

static zx_value dt_fromtimestamp(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  double sec = zxv_as_number(py_require_arg(args, n, 0, kw, "timestamp"));
  zx_value tz = py_arg(args, n, 1, kw, "tz", zxv_null());
  long long us = (long long)llround(sec * 1000000.0);
  if (!py_absent(tz)) {
    return zxv_method1(tz, "fromutc", epoch_us_to_dt(us, tz));
  }
  return epoch_us_to_dt(us, tz);
}

static zx_value dt_now(zx_value ctx, zx_value args) {
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  zx_value tz = py_arg(args, n, 0, kw, "tz", zxv_null());
  return dt_fromtimestamp(ctx, zxv_list(zxv_number(zxv_now() / 1000.0), tz));
}

static Value dt_utcnow(Value ctx, Value args) {
  py_deprecated("datetime.datetime.utcnow() is deprecated and scheduled for removal "
                "in a future version. Use timezone-aware objects to represent "
                "datetimes in UTC: datetime.datetime.now(datetime.UTC).");
  return dt_now(ctx, args);
}

static Value dt_utcfromtimestamp(Value ctx, Value args) {
  py_deprecated("datetime.datetime.utcfromtimestamp() is deprecated and scheduled "
                "for removal in a future version. Use timezone-aware objects to "
                "represent datetimes in UTC: "
                "datetime.datetime.fromtimestamp(timestamp, datetime.UTC).");
  return dt_fromtimestamp(ctx, args);
}

static zx_value dt_fromisoformat(zx_value ctx, zx_value args) {
  (void)ctx;
  size_t len = 0;
  char *s = py_cstr(zxv_get(args, zxv_number(0)), &len);
  int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0, us = 0;
  if (len < 10 || sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3) {
    free(s);
    py_throw("ValueError", "Invalid isoformat string");
  }
  zx_value tz = zxv_null();
  if (len > 10) {
    const char *p = s + 10;
    if (*p != 'T' && *p != 't' && *p != ' ') {
      free(s);
      py_throw("ValueError", "Invalid isoformat string");
    }
    p++;
    if (sscanf(p, "%2d:%2d:%2d", &hh, &mm, &ss) < 2) {
      free(s);
      py_throw("ValueError", "Invalid isoformat string");
    }
    while (*p && *p != '.' && *p != 'Z' && *p != '+' && *p != '-') {
      p++;
    }
    if (*p == '.') {
      p++;
      int scale = 100000;
      while (*p >= '0' && *p <= '9') {
        if (scale > 0) {
          us += (*p - '0') * scale;
          scale /= 10;
        }
        p++;
      }
    }
    if (*p == 'Z') {
      tz = make_timezone(make_timedelta_us(0), zxv_string("UTC"));
    } else if (*p == '+' || *p == '-') {
      int sign = (*p == '-') ? -1 : 1;
      int oh = 0, om = 0;
      p++;
      if (sscanf(p, "%2d:%2d", &oh, &om) >= 1) {
        tz = make_timezone(
            make_timedelta_us(sign * (oh * 3600LL + om * 60LL) * 1000000LL),
            zxv_null());
      }
    }
  }
  free(s);
  return make_datetime(y, m, d, hh, mm, ss, us, tz);
}

static zx_value dt_combine(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  zx_value d = py_require_arg(args, n, 0, kw, "date");
  zx_value t = py_require_arg(args, n, 1, kw, "time");
  zx_value tz = py_arg(args, n, 2, kw, "tzinfo", zxv_get(t, zxv_string("tzinfo")));
  return with_fold(
      make_datetime((int)zxv_as_number(zxv_get(d, zxv_string("year"))),
                    (int)zxv_as_number(zxv_get(d, zxv_string("month"))),
                    (int)zxv_as_number(zxv_get(d, zxv_string("day"))),
                    (int)zxv_as_number(zxv_get(t, zxv_string("hour"))),
                    (int)zxv_as_number(zxv_get(t, zxv_string("minute"))),
                    (int)zxv_as_number(zxv_get(t, zxv_string("second"))),
                    (int)zxv_as_number(zxv_get(t, zxv_string("microsecond"))), tz),
      zx_get(t, "fold"));
}

static zx_value dt_strptime(zx_value ctx, zx_value args) {
  (void)ctx;
  zx_value kw;
  size_t n = py_split_args(args, &kw);
  char *str = py_cstr(py_require_arg(args, n, 0, kw, "date_string"), NULL);
  char *fmt = py_cstr(py_require_arg(args, n, 1, kw, "format"), NULL);
  int y = 1900, m = 1, d = 1, hh = 0, mm = 0, ss = 0, us = 0;
  const char *sp = str, *fp = fmt;
  while (*fp) {
    if (*fp != '%') {
      if (*sp != *fp) {
        free(str);
        free(fmt);
        py_throw("ValueError", "time data does not match format");
      }
      fp++;
      sp++;
      continue;
    }
    fp++;
    char code = *fp++;
    int val = 0, digits = 0;
    int maxd = (code == 'Y') ? 4 : (code == 'f') ? 6 : 2;
    while (digits < maxd && *sp >= '0' && *sp <= '9') {
      val = val * 10 + (*sp++ - '0');
      digits++;
    }
    if (digits == 0) {
      free(str);
      free(fmt);
      py_throw("ValueError", "time data does not match format");
    }
    if (code == 'Y') {
      y = val;
    } else if (code == 'y') {
      y = (val >= 69 ? 1900 : 2000) + val;
    } else if (code == 'm') {
      m = val;
    } else if (code == 'd') {
      d = val;
    } else if (code == 'H') {
      hh = val;
    } else if (code == 'M') {
      mm = val;
    } else if (code == 'S') {
      ss = val;
    } else if (code == 'f') {
      while (digits++ < 6) {
        val *= 10;
      }
      us = val;
    }
  }
  if (*sp != 0) {
    free(str);
    free(fmt);
    py_throw("ValueError", "unconverted data remains");
  }
  free(str);
  free(fmt);
  return make_datetime(y, m, d, hh, mm, ss, us, zxv_null());
}

static Value tz_fromutc(Value self, Value args) {
  Value keywords;
  size_t count = py_split_args(args, &keywords);
  Value owner = zx_truth(zx_get(self, "_tz")) ? zx("timezone") : zx("tzinfo");
  if (!py_absent(keywords) && zx_length(zxv_keys(keywords))) {
    py_throw_val("TypeError", zx_join(owner, ".fromutc() takes no keyword arguments"));
  }
  if (count != 1) {
    py_throw_val("TypeError", zx_join(owner, ".fromutc() takes exactly one argument (",
                                      py_digits(count), " given)"));
  }
  Value t = zx_get(args, 0);
  if (py_absent(t) || !zx_truth(zx_get(t, "_dt"))) {
    py_throw("TypeError", "fromutc: argument must be a datetime");
  }
  if (!zx_equal(zx_get(t, "tzinfo"), self)) {
    py_throw("ValueError", "fromutc: dt.tzinfo is not self");
  }
  if (zx_truth(zx_get(self, "_tz"))) {
    return epoch_us_to_dt(dt_to_epoch_us(t) + td_total_us(zx_get(self, "_offset")),
                          self);
  }
  // Resolve standard time first, then re-evaluate DST at the shifted date.
  Value offset = zxv_call1(zx_get(self, "utcoffset"), t);
  if (py_absent(offset)) {
    py_throw("ValueError", "fromutc() requires a non-None utcoffset() result");
  }
  Value dst = zxv_call1(zx_get(self, "dst"), t);
  if (py_absent(dst)) {
    py_throw("ValueError", "fromutc() requires a non-None dst() result");
  }
  long long standard = td_total_us(offset) - td_total_us(dst);
  if (standard != 0) {
    t = epoch_us_to_dt(dt_to_epoch_us(t) + standard, self);
    dst = zxv_call1(zx_get(self, "dst"), t);
    if (py_absent(dst)) {
      py_throw("ValueError",
               "fromutc(): dt.dst gave inconsistent results; cannot convert");
    }
  }
  return epoch_us_to_dt(dt_to_epoch_us(t) + td_total_us(dst), self);
}

static Value zone_dst(Value self, Value args) {
  (void)self;
  (void)args;
  return zx_null();
}

static Value abstract_zone_method(Value message, Value args) {
  (void)args;
  py_throw_val("NotImplementedError", message);
  return zx_null();
}

static Value civil_timezone(Value ctx, Value args) {
  (void)args;
  Value obj = zx_props("$type", zx_get(ctx, "type"));
  zx_set(obj, "dst",
         zxv_bind(abstract_zone_method, zx("a tzinfo subclass must implement dst()")));
  zx_set(obj, "utcoffset",
         zxv_bind(abstract_zone_method,
                  zx("a tzinfo subclass must implement utcoffset()")));
  zx_set(
      obj, "tzname",
      zxv_bind(abstract_zone_method, zx("a tzinfo subclass must implement tzname()")));
  zx_set(obj, "fromutc", zxv_bind(tz_fromutc, obj));
  return obj;
}

static Value get_zone_info(Value ctx, Value args) {
  (void)args;
  Value obj = zx_get(ctx, 0), zone = zx_get(obj, "tzinfo");
  if (py_absent(zone)) {
    return zx_null();
  }
  Value arg = zx_truth(zx_get(obj, "_dt")) ? obj : zx_null();
  return zxv_call1(zxv_get(zone, zx_get(ctx, 1)), arg);
}

static Value dt_timetz(Value self, Value args) {
  Value time = dt_time(self, args);
  zx_set(time, "tzinfo", zx_get(self, "tzinfo"));
  return time;
}

static Value time_parse(Value ctx, Value args) {
  Value text = zx_get(args, 0);
  if (zx_char_code(text, 0) == 'T') {
    text = zxv_units_after(text, 1);
  }
  Value parsed = dt_fromisoformat(ctx, zx_list(zx_join("1900-01-01T", text)));
  return dt_timetz(parsed, zx_array());
}

static Value time_replace(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value t = make_time(
      (int)zx_number(py_arg(args, n, 0, kw, "hour", zx_get(self, "hour"))),
      (int)zx_number(py_arg(args, n, 1, kw, "minute", zx_get(self, "minute"))),
      (int)zx_number(py_arg(args, n, 2, kw, "second", zx_get(self, "second"))),
      (int)zx_number(
          py_arg(args, n, 3, kw, "microsecond", zx_get(self, "microsecond"))),
      py_arg(args, n, 4, kw, "tzinfo", zx_get(self, "tzinfo")));
  return with_fold(t, py_arg(args, n, 5, kw, "fold", zx_get(self, "fold")));
}

static Value dt_astimezone(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value dest = py_arg(args, n, 0, kw, "tz", zx_null());
  if (py_absent(dest)) {
    dest = make_timezone(make_timedelta_us(0), zx("UTC"));
  }
  if (zx_equal(dest, zx_get(self, "tzinfo"))) {
    return self;
  }
  long long absolute = dt_to_epoch_us(self);
  utc_shift(self, &absolute);
  return zxv_method1(dest, "fromutc", epoch_us_to_dt(absolute, dest));
}

static Value civil_ctime(Value self, Value args) {
  (void)args;
  int y = (int)zx_number(zx_get(self, "year")),
      m = (int)zx_number(zx_get(self, "month")),
      d = (int)zx_number(zx_get(self, "day"));
  int dt = zx_truth(zx_get(self, "_dt"));
  char buf[64];
  snprintf(buf, sizeof(buf), "%s %s %2d %02d:%02d:%02d %04d",
           WEEKDAYS_ABBR[ziran_weekday_of(y, m, d)], MONTHS_ABBR[m], d,
           dt ? (int)zx_number(zx_get(self, "hour")) : 0,
           dt ? (int)zx_number(zx_get(self, "minute")) : 0,
           dt ? (int)zx_number(zx_get(self, "second")) : 0, y);
  return zx(buf);
}

static Value tuple_of(Value self, int utc) {
  int dt = zx_truth(zx_get(self, "_dt"));
  if (utc && !py_absent(zx_get(self, "tzinfo"))) {
    self = dt_astimezone(self, zx_array());
  }
  int y = (int)zx_number(zx_get(self, "year")),
      m = (int)zx_number(zx_get(self, "month")),
      d = (int)zx_number(zx_get(self, "day"));
  int isdst = utc ? 0 : -1;
  if (dt && !utc) {
    Value dst = get_zone_info(zx_list(self, "dst"), zx_null());
    if (!py_absent(dst)) {
      isdst = td_total_us(dst) != 0;
    }
  }
  return py_tuple_from_array(
      zx_list(y, m, d, dt ? zx_get(self, "hour") : zx(0),
              dt ? zx_get(self, "minute") : zx(0), dt ? zx_get(self, "second") : zx(0),
              ziran_weekday_of(y, m, d), ziran_days_before_month(y, m) + d, isdst));
}

static Value civil_tuple(Value self, Value args) {
  (void)args;
  return tuple_of(self, 0);
}

static Value utc_tuple(Value self, Value args) {
  (void)args;
  return tuple_of(self, 1);
}

static Value from_week(Value dt, Value args) {
  int year = (int)zx_number(zx_get(args, 0)), week = (int)zx_number(zx_get(args, 1)),
      day = (int)zx_number(zx_get(args, 2));
  check_date(year, 1, 4);
  if (week < 1 || week > 53 || day < 1 || day > 7) {
    py_throw("ValueError", "invalid ISO week date");
  }
  long long ord = ziran_ymd_to_ord(year, 1, 4) - ziran_weekday_of(year, 1, 4) +
                  (week - 1) * 7 + day - 1;
  int y, m, d, iy, iw, id;
  checked_ordinal(ord, &y, &m, &d);
  iso_calendar_of(y, m, d, &iy, &iw, &id);
  if (iy != year) {
    py_throw("ValueError", "invalid ISO week");
  }
  return zx_truth(dt) ? make_datetime(y, m, d, 0, 0, 0, 0, zx_null())
                      : make_date(y, m, d);
}

static Value dt_ordinal(Value ctx, Value args) {
  return dt_combine(
      ctx, zx_list(date_fromordinal(ctx, args), make_time(0, 0, 0, 0, zx_null())));
}

static Value python_numeric(Value unused, Value args) {
  (void)unused;
  Value ctx = py_numeric_context(zx_get(args, 0), zx_undefined());
  Value ctor = zxv_bind(timedelta_ctor, ctx);
  zx_set(ctor, "min", numeric_delta(ctx, make_delta(-999999999, 0, 0)));
  zx_set(ctor, "max", numeric_delta(ctx, make_delta(999999999, 86399, 999999)));
  zx_set(ctor, "resolution", numeric_delta(ctx, make_delta(0, 0, 1)));
  return zx_props("timedelta", ctor);
}

#include "date_libraries.h"

static void zx_module_init(void) {
  zxv_export("_python_numeric", zxv_bind(python_numeric, zx_undefined()));
  Value ctx = zx_object();
  Value base = zxv_bind(civil_timezone, ctx);
  zx_set(ctx, "type", base);
  zx_set(base, "__name__", "tzinfo");
  zxv_export("tzinfo", base);
  zx_value utc = make_timezone(make_timedelta_us(0), zxv_string("UTC"));
  zx_set(utc, "$type", base);
  zxv_export_optional("_dateutil", dateutil_module(utc));
  zxv_export_optional("_pendulum", pendulum_module(utc));
  zx_value tz_fn = zxv_bind(timezone_ctor, base);
  zx_set(tz_fn, "__base__", base);
  zx_set(tz_fn, "min", make_timezone(make_timedelta_us(-86340000000LL), zx_null()));
  zx_set(tz_fn, "max", make_timezone(make_timedelta_us(86340000000LL), zx_null()));
  zxv_set(tz_fn, zxv_string("utc"), utc);

  zx_value d_fn = zxv_bind(date_ctor, zxv_undefined());
  zxv_set(d_fn, zxv_string("today"), zxv_bind(date_today, zxv_undefined()));
  zxv_set(d_fn, zxv_string("fromtimestamp"),
          zxv_bind(date_fromtimestamp, zxv_undefined()));
  zxv_set(d_fn, zxv_string("fromordinal"), zxv_bind(date_fromordinal, zxv_undefined()));
  zxv_set(d_fn, zxv_string("fromisoformat"),
          zxv_bind(date_fromisoformat, zxv_undefined()));

  zx_value dt_fn = zxv_bind(dt_ctor, zxv_undefined());
  datetime_class = dt_fn;
  zx_set(dt_fn, "__name__", "datetime");
  zx_set(dt_fn, "__module__", "datetime");
  zx_set(dt_fn, "__base__", d_fn);
  static const char *const methods[] = {
      "astimezone", "ctime",        "date",    "dst",       "isocalendar",
      "isoformat",  "isoweekday",   "replace", "strftime",  "time",
      "timestamp",  "timetuple",    "timetz",  "toordinal", "tzname",
      "utcoffset",  "utctimetuple", "weekday", NULL};
  static const char *const civil_fields[] = {"year", "month", "day", NULL};
  static const char *const fields[] = {"hour",   "minute", "second", "microsecond",
                                       "tzinfo", "fold",   NULL};
  static const char *const no_methods[] = {NULL};
  date_class = d_fn;
  zx_set(d_fn, "__name__", "date");
  zx_set(d_fn, "__module__", "datetime");
  py_class_members(d_fn, no_methods, civil_fields);
  py_class_members(dt_fn, methods, fields);
  for (size_t i = 0; civil_fields[i]; ++i) {
    zx_set(dt_fn, civil_fields[i], zx_get(d_fn, civil_fields[i]));
  }
  zxv_set(dt_fn, zxv_string("now"), zxv_bind(dt_now, zxv_undefined()));
  zxv_set(dt_fn, zxv_string("today"), zxv_bind(dt_now, zxv_undefined()));
  zxv_set(dt_fn, zxv_string("fromtimestamp"),
          zxv_bind(dt_fromtimestamp, zxv_undefined()));
  zxv_set(dt_fn, zxv_string("fromisoformat"),
          zxv_bind(dt_fromisoformat, zxv_undefined()));
  zxv_set(dt_fn, zxv_string("combine"), zxv_bind(dt_combine, zxv_undefined()));
  zxv_set(dt_fn, zxv_string("strptime"), zxv_bind(dt_strptime, zxv_undefined()));

  Value time_fn = zxv_bind(time_ctor, zx_undefined()),
        delta_fn = zxv_bind(timedelta_ctor, zx_undefined());
  zx_set(time_fn, "fromisoformat", zxv_bind(time_parse, zx_undefined()));
  zx_set(dt_fn, "fromordinal", zxv_bind(dt_ordinal, zx_undefined()));
  zx_set(dt_fn, "utcfromtimestamp", zxv_bind(dt_utcfromtimestamp, zx_undefined()));
  zx_set(dt_fn, "utcnow", zxv_bind(dt_utcnow, zx_undefined()));
  zx_set(dt_fn, "fromisocalendar", zxv_bind(from_week, zx_bool(1)));
  zx_set(d_fn, "fromisocalendar", zxv_bind(from_week, zx_bool(0)));
  zx_set(d_fn, "min", make_date(1, 1, 1));
  zx_set(d_fn, "max", make_date(9999, 12, 31));
  zx_set(dt_fn, "min", make_datetime(1, 1, 1, 0, 0, 0, 0, zx_null()));
  zx_set(dt_fn, "max", make_datetime(9999, 12, 31, 23, 59, 59, 999999, zx_null()));
  zx_set(time_fn, "min", make_time(0, 0, 0, 0, zx_null()));
  zx_set(time_fn, "max", make_time(23, 59, 59, 999999, zx_null()));
  zx_set(delta_fn, "min", make_delta(-999999999, 0, 0));
  zx_set(delta_fn, "max", make_delta(999999999, 86399, 999999));
  zx_set(d_fn, "resolution", make_delta(1, 0, 0));
  Value tick = make_delta(0, 0, 1);
  zx_set(dt_fn, "resolution", tick);
  zx_set(time_fn, "resolution", tick);
  zx_set(delta_fn, "resolution", tick);
  zxv_export("MINYEAR", zxv_number(DT_MINYEAR));
  zxv_export("MAXYEAR", zxv_number(DT_MAXYEAR));
  zxv_export("UTC", utc);
  zxv_export("timezone", tz_fn);
  zxv_export("timedelta", delta_fn);
  zxv_export("date", d_fn);
  zxv_export("time", time_fn);
  zxv_export("datetime", dt_fn);
  zxv_export("date_fromisoformat", zxv_bind(date_fromisoformat, zxv_undefined()));
  zxv_export("datetime_fromisoformat", zxv_bind(dt_fromisoformat, zxv_undefined()));
  zxv_export("datetime_strptime", zxv_bind(dt_strptime, zxv_undefined()));
  zxv_export("datetime_now", zxv_bind(dt_now, zxv_undefined()));
  zxv_export("datetime_combine", zxv_bind(dt_combine, zxv_undefined()));
}
