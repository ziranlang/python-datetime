/* Pendulum 3.1.0 exposes signed components alongside timedelta's normalized
 * representation. Keep the latter intact for arithmetic and conversion. */
static const char *const pd_fields[] = {
    "years",   "months",           "weeks", "remaining_days", "hours",
    "minutes", "remaining_seconds"};
static const long long pd_day = 86400000000LL;

static int pd_language(Value locale) {
  if (py_absent(locale)) {
    locale = pendulum_language;
  }
  if (!zxv_is_string(locale)) {
    locale = zx_get(locale, "_locale");
  }
  Value lang = zxv_units(locale, 0, 2);
  if (zx_equal(lang, zx("fr"))) {
    return 1;
  }
  if (zx_equal(lang, zx("es"))) {
    return 2;
  }
  if (!zx_equal(lang, zx("en"))) {
    py_throw("ValueError", "Unsupported Pendulum locale");
  }
  return 0;
}

static Value pd_label(int lang, int i, int count) {
  static const char *const names[][8] = {
      {"year", "month", "week", "day", "hour", "minute", "second", "microsecond"},
      {"an", "mois", "semaine", "jour", "heure", "minute", "seconde", "microseconde"},
      {"año", "mes", "semana", "día", "hora", "minuto", "segundo", "microsegundo"}};
  char buf[80];
  const char *suffix = abs(count) == 1 || (lang == 1 && (i == 1 || count == 0)) ? ""
                       : lang == 2 && i == 1                                    ? "es"
                                                                                : "s";
  snprintf(buf, sizeof buf, "%d %s%s", count, names[lang][i], suffix);
  return zxv_string(buf);
}

static Value pd_words(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int lang = pd_language(py_arg(args, n, 0, kw, "locale", zx_null()));
  Value parts = zxv_array();
  for (int i = 0; i < 7; i++) {
    int count = calendar_field(self, pd_fields[i], 0);
    if (count) {
      zxv_append(parts, pd_label(lang, i, count));
    }
  }
  if (!zxv_length(parts)) {
    int us = calendar_field(self, "microseconds", 0);
    if (!us) {
      return pd_label(lang, 7, 0);
    }
    char buf[40];
    snprintf(buf, sizeof buf, "%.2f", abs(us) / 1e6);
    return zx_join(zxv_string(buf), zxv_units(pd_label(lang, 6, 1), 1, 30));
  }
  return zxv_join_items(parts, py_arg(args, n, 1, kw, "separator", zx(" ")));
}

static Value pd_human(Value d, int now, int absolute, Value locale) {
  int lang = pd_language(locale), v[7];
  for (int i = 0; i < 7; i++) {
    v[i] = calendar_field(d, pd_fields[i], 0);
  }
  int days = v[2] * 7 + v[3];
  if (v[0] > 0) {
    v[0] += v[1] > 6;
  } else if (v[1] == 11 && days > 15) {
    v[0] = 1;
  } else if (v[1] > 0) {
    v[1] += days >= 27;
  } else if (v[2] > 0) {
    v[2] += v[3] > 3;
  } else if (v[3] > 0) {
    v[3] += v[4] >= 22;
  }
  int k = 0;
  while (k < 6 && v[k] <= 0) {
    k++;
  }
  static const char *const few[] = {"a few seconds", "quelques secondes",
                                    "unos segundos"};
  Value text = k == 6 && v[k] <= 10 ? zxv_string(few[lang]) : pd_label(lang, k, v[k]);
  if (absolute) {
    return text;
  }
  int future = zx_truth(zx_get(d, "invert"));
  static const char *const before[] = {" before", " avant", " antes"},
                           *const after[] = {" after", " après", " después"};
  static const char *const prefix[] = {"in ", "dans ", "dentro de "}, *const past[] = {
                                                                          "", "il y a ",
                                                                          "hace "};
  if (!now) {
    return zx_join(text, zxv_string(future ? after[lang] : before[lang]));
  }
  if (!future && !lang) {
    return zx_join(text, " ago");
  }
  return zx_join(zxv_string(future ? prefix[lang] : past[lang]), text);
}

static Value pd_format_diff(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  return pd_human(py_require_arg(args, n, 0, kw, "diff"),
                  zx_truth(py_arg(args, n, 1, kw, "is_now", zx_bool(1))),
                  zx_truth(py_arg(args, n, 2, kw, "absolute", zx_bool(0))),
                  py_arg(args, n, 3, kw, "locale", zx_null()));
}

static Value pd_result(Value result, Value args) {
  return result;
}

/* Separate whole days before converting to microseconds. Duration.max is
 * wider than a signed 64-bit microsecond count. */
static Value pd_duration(long long days, long long remainder, int years, int months) {
  days += floor_div(remainder, pd_day);
  remainder %= pd_day;
  if (remainder < 0) {
    remainder += pd_day;
  }
  long long normalized = days + 365LL * years + 30LL * months;
  if (normalized < -999999999 || normalized > 999999999) {
    py_throw("OverflowError", "duration out of range");
  }
  Value td = make_delta(normalized, remainder / 1000000, remainder % 1000000);
  double total = normalized * 86400.0 + remainder / 1e6;
  if (days < 0 && remainder) {
    days++;
    remainder -= pd_day;
  }
  long long secs = remainder / 1000000, us = remainder % 1000000;
  int whole = days;
  Value obj = zx_object();
  zx_set(obj, "days", zx_get(td, "days"));
  zx_set(obj, "years", years);
  zx_set(obj, "months", months);
  zx_set(obj, "weeks", whole / 7);
  zx_set(obj, "remaining_days", whole % 7);
  zx_set(obj, "seconds", secs % 86400);
  zx_set(obj, "remaining_seconds", secs % 60);
  zx_set(obj, "hours", secs / 3600 % 24);
  zx_set(obj, "minutes", secs / 60 % 60);
  zx_set(obj, "microseconds", us);
  zx_set(obj, "invert", zx_bool(total < 0));
  const char *units[] = {"seconds", "minutes", "hours", "days", "weeks"};
  double factors[] = {1, 60, 3600, 86400, 604800};
  for (int i = 0; i < 5; i++) {
    char name[32];
    double value = total / factors[i];
    snprintf(name, sizeof name, "total_%s", units[i]);
    zx_set(obj, name, zxv_bind(pd_result, zx(value)));
    snprintf(name, sizeof name, "in_%s", units[i]);
    zx_set(obj, name, zxv_bind(pd_result, zx((long long)value)));
  }
  zx_set(obj, "as_timedelta", zxv_bind(pd_result, td));
  zx_set(obj, "in_words", zxv_bind(pd_words, obj));
  zx_set(obj, "__str__", zxv_bind(pd_words, obj));
  return obj;
}

static Value pd_ctor(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n > 9) {
    py_throw("TypeError", "too many arguments");
  }
  Value y = py_arg(args, n, 7, kw, "years", zx(0)),
        m = py_arg(args, n, 8, kw, "months", zx(0));
  if (py_is_float(y) || py_is_float(m)) {
    py_throw("ValueError", "Float year and months are not supported");
  }
  double years = zx_number(y), months = zx_number(m), days = years * 365 + months * 30;
  if (!(fabs(years) <= 999999999 && fabs(months) <= 999999999 &&
        fabs(days) <= 999999999)) {
    py_throw("OverflowError", "duration out of range");
  }
  double whole = zx_number(py_arg(args, n, 0, kw, "days", zx(0))) +
                 7 * zx_number(py_arg(args, n, 6, kw, "weeks", zx(0)));
  if (!(fabs(whole + days) <= 999999999)) {
    py_throw("OverflowError", "duration out of range");
  }
  Value td = timedelta_ctor(ctx, zx_list(whole - trunc(whole),
                                         py_arg(args, n, 1, kw, "seconds", zx(0)),
                                         py_arg(args, n, 2, kw, "microseconds", zx(0)),
                                         py_arg(args, n, 3, kw, "milliseconds", zx(0)),
                                         py_arg(args, n, 4, kw, "minutes", zx(0)),
                                         py_arg(args, n, 5, kw, "hours", zx(0))));
  return pd_duration((long long)whole, td_total_us(td), years, months);
}

static Value pd_as_duration(Value td, Value args) {
  return pd_duration(0, td_total_us(td), 0, 0);
}

static long long pd_instant(Value obj) {
  if (!zx_truth(zx_get(obj, "_dt"))) {
    return date_ordinal(obj) * pd_day;
  }
  long long value = dt_to_epoch_us(obj);
  utc_shift(obj, &value);
  return value;
}

static Value pd_step(Value state, Value args) {
  if (zx_truth(zx_get(state, "done"))) {
    return zxv_record("done", zx_bool(1));
  }
  Value start = zx_get(state, "start"), end = zx_get(state, "end");
  double offset = zx_number(zx_get(state, "offset")),
         step = zx_number(zx_get(state, "step"));
  Value item = start;
  if (offset) {
    Value delta = zx_object();
    zx_set(delta, zx_get(state, "unit"), offset);
    item = apply_relative(start, delta, 1);
  }
  long long distance = pd_instant(end) - pd_instant(item);
  if (step > 0 ? distance < 0 : distance > 0) {
    return zxv_record("done", zx_bool(1));
  }
  zx_set(state, "done", zx_bool(!distance));
  zx_set(state, "offset", offset + step);
  return zxv_record("done", zx_bool(0), "value", offset ? pendulum_wrap(item) : item);
}

static Value pd_range(Value obj, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value unit = py_arg(args, n, 0, kw, "unit", zx("days"));
  double step = zx_number(py_arg(args, n, 1, kw, "amount", zx(1)));
  Value start = zx_get(obj, "start"), end = zx_get(obj, "end");
  const char *units[] = {"years", "months",  "weeks",   "days",
                         "hours", "minutes", "seconds", "microseconds"};
  int count = zx_truth(zx_get(start, "_dt")) ? 8 : 4, i = 0;
  while (i < count && !zx_equal(unit, zxv_string(units[i]))) {
    i++;
  }
  if (i == count || !(step > 0 && step == floor(step))) {
    py_throw("ValueError", "invalid interval step");
  }
  if (pd_instant(start) > pd_instant(end)) {
    step = -step;
  }
  Value state = zxv_record("start", start, "end", end, "unit", unit, "offset", zx(0),
                           "step", zx(step));
  Value iter = zxv_record("next", zxv_bind(pd_step, state));
  zx_set(iter, "__iter__", zxv_bind(py_iterator_self, iter));
  return iter;
}

static Value pd_interval(Value start, Value end, int absolute) {
  int timed = zx_truth(zx_get(start, "_dt"));
  if (py_absent(zx_get(start, "year")) || py_absent(zx_get(end, "year")) ||
      timed != zx_truth(zx_get(end, "_dt")) ||
      py_absent(zx_get(start, "tzinfo")) != py_absent(zx_get(end, "tzinfo"))) {
    py_throw("TypeError", "incompatible interval endpoints");
  }
  long long elapsed = pd_instant(end) - pd_instant(start);
  int invert = elapsed < 0, sign = invert && !absolute ? -1 : 1;
  Value a = invert ? end : start, b = invert ? start : end;
  if (invert && absolute) {
    elapsed = -elapsed;
  }
  Value obj = pd_duration(0, elapsed, 0, 0);
  zx_set(obj, "start", sign < 0 ? b : a);
  zx_set(obj, "end", sign < 0 ? a : b);
  zx_set(obj, "invert", zx_bool(invert));
  int days = elapsed ? date_ordinal(b) - date_ordinal(a) : 0;
  if (timed) {
    Value za = zx_get(a, "tzinfo"), zb = zx_get(b, "tzinfo");
    if (!days ||
        (!py_absent(za) && !zx_equal(zx_get(za, "name"), zx_get(zb, "name")))) {
      a = epoch_us_to_dt(pd_instant(a), zx_null());
      b = epoch_us_to_dt(pd_instant(b), zx_null());
    }
  }
  long long clock = timed ? time_us(b) - time_us(a) : 0;
  int y = calendar_field(b, "year", 0), m = calendar_field(b, "month", 0),
      day = calendar_field(a, "day", 0);
  int months =
      (y - calendar_field(a, "year", 0)) * 12 + m - calendar_field(a, "month", 0);
  int rem = calendar_field(b, "day", 0) - day - (clock < 0);
  if (clock < 0) {
    clock += pd_day;
  }
  if (rem < 0) {
    int prev = ziran_days_in_month(y - (m == 1), m == 1 ? 12 : m - 1),
        gap = ziran_days_in_month(y, m) - prev;
    if (rem == gap) {
      rem = 0;
    } else {
      rem += rem < gap && prev < day ? day : prev;
      months--;
    }
  }
  zx_set(obj, "years", sign * months / 12);
  zx_set(obj, "months", sign * months % 12);
  zx_set(obj, "weeks", sign * rem / 7);
  zx_set(obj, "remaining_days", (elapsed <= -pd_day ? -1 : 1) * (rem % 7));
  zx_set(obj, "days", elapsed / pd_day);
  zx_set(obj, "hours", sign * (clock / 3600000000LL));
  zx_set(obj, "minutes", sign * (clock / 60000000 % 60));
  zx_set(obj, "in_years", zxv_bind(pd_result, zx(sign * months / 12)));
  zx_set(obj, "in_months", zxv_bind(pd_result, zx(sign * months)));
  zx_set(obj, "in_days", zxv_bind(pd_result, zx(sign * days)));
  zx_set(obj, "in_weeks", zxv_bind(pd_result, zx(sign * days / 7)));
  zx_set(obj, "range", zxv_bind(pd_range, obj));
  zx_set(obj, "__iter__", zxv_bind(pd_range, obj));
  zx_set(obj, "as_duration", zxv_bind(pd_as_duration, make_timedelta_us(elapsed)));
  return obj;
}

static Value pd_interval_ctor(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n > 3 || (!n && py_absent(kw))) {
    py_throw("TypeError", "expected interval endpoints");
  }
  return pd_interval(py_require_arg(args, n, 0, kw, "start"),
                     py_require_arg(args, n, 1, kw, "end"),
                     zx_truth(py_arg(args, n, 2, kw, "absolute", zx_bool(0))));
}

static Value pd_diff(Value ctx, Value args) {
  Value self = zx_get(ctx, 0), kw;
  int human = zx_truth(zx_get(ctx, 1));
  size_t n = py_split_args(args, &kw);
  Value other = py_arg(args, n, 0, kw, human ? "other" : "dt", zx_null());
  int now = py_absent(other),
      absolute = human || zx_truth(py_arg(args, n, 1, kw, "abs", zx_bool(1)));
  Value diff;
  if (py_absent(zx_get(self, "year"))) {
    if (now) {
      other = pendulum_wrap_time(dt_time(pendulum_current(zx_null()), zxv_array()));
    }
    long long delta = (time_us(other) / 1000000 - time_us(self) / 1000000) * 1000000;
    diff = pd_duration(0, absolute && delta < 0 ? -delta : delta, 0, 0);
    zx_set(diff, "invert", zx_bool(delta < 0));
    zx_set(diff, "days", floor_div(delta, pd_day));
  } else {
    if (zx_truth(zx_get(self, "_dt"))) {
      if (now) {
        other = pendulum_wrap(pendulum_current(zx_get(self, "tzinfo")));
      }
    } else if (now) {
      other = pendulum_wrap(dt_date(pendulum_current(zx_null()), zx_array()));
    } else if (zx_truth(zx_get(other, "_dt"))) {
      other = pendulum_wrap(make_date(calendar_field(other, "year", 0),
                                      calendar_field(other, "month", 0),
                                      calendar_field(other, "day", 0)));
    }
    diff = pd_interval(self, other, absolute);
  }
  return human ? pd_human(diff, now,
                          zx_truth(py_arg(args, n, 1, kw, "absolute", zx_bool(0))),
                          py_arg(args, n, 2, kw, "locale", zx_null()))
               : diff;
}

static void pendulum_duration_attach(Value obj) {
  zx_set(obj, "diff", zxv_bind(pd_diff, zx_list(obj, 0)));
  zx_set(obj, "diff_for_humans", zxv_bind(pd_diff, zx_list(obj, 1)));
}

static void pendulum_duration_install(Value module) {
  Value duration = zxv_bind(pd_ctor, module),
        interval = zxv_bind(pd_interval_ctor, module);
  Value min = pd_duration(-999999999, 0, 0, 0), max = pd_duration(999999999, 0, 0, 0),
        resolution = pd_duration(0, 1, 0, 0);
  /* At the upper limit total_seconds rounds to the following day. */
  zx_set(max, "weeks", 1000000000 / 7);
  zx_set(max, "remaining_days", 1000000000 % 7);
  for (int i = 0; i < 2; i++) {
    Value type = i ? interval : duration;
    zx_set(type, "min", min);
    zx_set(type, "max", max);
    zx_set(type, "resolution", resolution);
  }
  zx_set(module, "Duration", duration);
  zx_set(module, "duration", duration);
  zx_set(module, "Interval", interval);
  zx_set(module, "interval", interval);
  zx_set(module, "format_diff", zxv_bind(pd_format_diff, module));
}
