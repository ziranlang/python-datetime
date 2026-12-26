/* Python dateutil recurrence adapter. Keep RFC 5545 expansion in ziran/time.
 * Each iterator requests progressively larger prefixes so searches over open
 * rules can terminate without materializing the rest of the calendar. */
static const char *rr_freq[] = {"YEARLY", "MONTHLY",  "WEEKLY",  "DAILY",
                                "HOURLY", "MINUTELY", "SECONDLY"};
static const char *rr_days[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
static const char *rr_args[] = {"freq",       "dtstart",   "interval", "wkst",
                                "count",      "until",     "bysetpos", "bymonth",
                                "bymonthday", "byyearday", "byeaster", "byweekno",
                                "byweekday",  "byhour",    "byminute", "bysecond"};
static const char *rr_keys[] = {"FREQ",       "DTSTART",   "INTERVAL", "WKST",
                                "COUNT",      "UNTIL",     "BYSETPOS", "BYMONTH",
                                "BYMONTHDAY", "BYYEARDAY", "BYEASTER", "BYWEEKNO",
                                "BYDAY",      "BYHOUR",    "BYMINUTE", "BYSECOND"};

static Value rr_date(Value text, Value tz) {
  size_t len;
  char *s = py_cstr(text, &len);
  int y, m, d, h = 0, i = 0, b = 0;
  int fields = sscanf(s, "%4d%2d%2dT%2d%2d%2d", &y, &m, &d, &h, &i, &b);
  int valid = (len == 8 && fields == 3) ||
              ((len == 15 || (len == 16 && s[15] == 'Z')) && fields == 6);
  free(s);
  if (!valid) {
    py_throw("ValueError", "invalid recurrence date");
  }
  check_date(y, m, d);
  check_time(h, i, b, 0);
  return make_datetime(y, m, d, h, i, b, 0, tz);
}

static Value rr_stamp(Value dt) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%04d%02d%02dT%02d%02d%02d", calendar_field(dt, "year", 0),
           calendar_field(dt, "month", 0), calendar_field(dt, "day", 0),
           calendar_field(dt, "hour", 0), calendar_field(dt, "minute", 0),
           calendar_field(dt, "second", 0));
  return zxv_string(buf);
}

static int rr_cmp(Value a, Value b) {
  long long x = dt_to_epoch_us(a), y = dt_to_epoch_us(b);
  if (utc_shift(a, &x) != utc_shift(b, &y)) {
    py_throw("TypeError", "can't compare offset-naive and offset-aware datetimes");
  }
  return (x > y) - (x < y);
}

static Value rr_expand(Value rule, int limit) {
  Value values = zx_call(zxv_import("../time/recurrence.c", "expandRRule"),
                         zx_get(rule, "start"), zx_get(rule, "spec"), limit);
  if (py_absent(values)) {
    py_throw("ValueError", "invalid recurrence rule");
  }
  return values;
}

static Value rr_cursor(Value rule) {
  if (py_absent(zx_get(rule, "spec"))) {
    return zx_props("single", rule);
  }
  return zx_props("rule", rule, "at", 0, "dates", zx_array(), "limit", 0);
}

static Value rr_take(Value cur) {
  Value rule = zx_get(cur, "rule");
  if (py_absent(rule)) {
    Value v = zx_get(cur, "single");
    zx_set(cur, "single", zx_null());
    return v;
  }
  Value total = zx_get(rule, "total");
  if (!py_absent(total) && zx_number(zx_get(cur, "at")) >= zx_number(total)) {
    return zx_null();
  }
  int at = zx_number(zx_get(cur, "at"));
  Value dates = zx_get(cur, "dates");
  if (at >= zx_length(dates)) {
    int limit = zx_number(zx_get(cur, "limit"));
    if (at < limit || limit == 2147483647) {
      return zx_null();
    }
    limit = limit == 0 ? 8 : limit > 1073741823 ? 2147483647 : limit * 2;
    dates = rr_expand(rule, limit);
    zx_set(cur, "dates", dates);
    zx_set(cur, "limit", limit);
    if (at >= zx_length(dates)) {
      return zx_null();
    }
  }
  zx_set(cur, "at", at + 1);
  return rr_date(zx_get(dates, at), zx_get(rule, "tz"));
}

static Value rr_streams(Value rules) {
  Value result = zx_array();
  for (int i = 0; i < zx_length(rules); i++) {
    Value cur = rr_cursor(zx_get(rules, i));
    zx_set(cur, "head", rr_take(cur));
    zxv_append(result, cur);
  }
  return result;
}

static Value rr_state(Value self) {
  if (!py_absent(zx_get(self, "spec"))) {
    return rr_cursor(self);
  }
  return zx_props("include", rr_streams(zx_get(self, "include")), "exclude",
                  rr_streams(zx_get(self, "exclude")));
}

/* Merge sorted inclusion streams, consuming ties together. Advance each
 * exclusion only as far as the current candidate, even for infinite rules. */
static Value rr_pull(Value state) {
  Value inc = zx_get(state, "include"), exc = zx_get(state, "exclude");
  if (py_absent(inc)) {
    return rr_take(state);
  }
  for (;;) {
    Value best = zx_null();
    for (int i = 0; i < zx_length(inc); i++) {
      Value v = zx_get(zx_get(inc, i), "head");
      if (!py_absent(v) && (py_absent(best) || rr_cmp(v, best) < 0)) {
        best = v;
      }
    }
    if (py_absent(best)) {
      return best;
    }
    int skip = 0;
    for (int k = 0; k < 2; k++) {
      Value list = k ? exc : inc;
      for (int i = 0; i < zx_length(list); i++) {
        Value cur = zx_get(list, i), v = zx_get(cur, "head");
        while (!py_absent(v) && rr_cmp(v, best) <= 0) {
          if (k && rr_cmp(v, best) == 0) {
            skip = 1;
          }
          v = rr_take(cur);
          zx_set(cur, "head", v);
        }
      }
    }
    if (!skip) {
      return best;
    }
  }
}

static Value rr_next(Value state, Value args) {
  Value v = zx_null(), lower = zx_get(state, "lower");
  int left = calendar_field(state, "left", -1);
  if (left) {
    do {
      v = rr_pull(state);
    } while (!py_absent(v) && !py_absent(lower) &&
             rr_cmp(v, lower) < (zx_truth(zx_get(state, "inc")) ? 0 : 1));
    if (left > 0) {
      zx_set(state, "left", left - 1);
    }
  }
  return zx_props("done", zx_bool(py_absent(v)), "value", v);
}

static Value rr_iterator(Value state) {
  Value it = zx_props("next", zxv_bind(rr_next, state));
  zx_set(it, "__iter__", zxv_bind(py_iterator_self, it));
  return it;
}

static Value rr_iter(Value self, Value args) {
  return rr_iterator(rr_state(self));
}

static Value rr_xafter(Value self, Value args) {
  Value kw, state = rr_state(self);
  size_t n = py_split_args(args, &kw);
  zx_set(state, "lower", py_require_arg(args, n, 0, kw, "dt"));
  zx_set(state, "left", py_arg(args, n, 1, kw, "count", zx_null()));
  zx_set(state, "inc", py_arg(args, n, 2, kw, "inc", zx_bool(0)));
  return rr_iterator(state);
}

enum { RR_COUNT, RR_BEFORE, RR_AFTER, RR_BETWEEN };

static Value rr_query(Value ctx, Value args) {
  Value kw, state = rr_state(zx_get(ctx, 0));
  size_t n = py_split_args(args, &kw);
  int op = zx_number(zx_get(ctx, 1));
  Value low = zx_null(), high = zx_null(),
        out = op == RR_BETWEEN ? zx_array() : zx_null();
  if (op == RR_BETWEEN) {
    low = py_require_arg(args, n, 0, kw, "after");
    high = py_require_arg(args, n, 1, kw, "before");
  }
  if (op == RR_BEFORE) {
    high = py_require_arg(args, n, 0, kw, "dt");
  }
  if (op == RR_AFTER) {
    low = py_require_arg(args, n, 0, kw, "dt");
  }
  int inc = zx_truth(py_arg(args, n, op == RR_BETWEEN ? 2 : 1, kw, "inc", zx_bool(0))),
      count = 0;
  for (;;) {
    Value v = rr_pull(state);
    if (py_absent(v)) {
      break;
    }
    if (!py_absent(high) && rr_cmp(v, high) >= inc) {
      break;
    }
    if (!py_absent(low) && rr_cmp(v, low) <= -inc) {
      continue;
    }
    if (op == RR_AFTER) {
      return v;
    }
    if (op == RR_BEFORE) {
      out = v;
    }
    if (op == RR_BETWEEN) {
      zxv_append(out, v);
    }
    count++;
  }
  return op == RR_COUNT ? zx(count) : out;
}

static Value rr_methods(Value obj) {
  const char *methods[] = {"count", "before", "after", "between"};
  for (int i = 0; i < 4; i++) {
    zx_set(obj, methods[i], zxv_bind(rr_query, zx_list(obj, i)));
  }
  zx_set(obj, "__iter__", zxv_bind(rr_iter, obj));
  zx_set(obj, "xafter", zxv_bind(rr_xafter, obj));
  return obj;
}

static const char *rr_set_methods[] = {"rrule", "rdate", "exrule", "exdate"};

static Value rr_add(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int method = zx_number(zx_get(ctx, 1));
  zxv_append(zx_get(ctx, 0), py_require_arg(args, n, 0, kw, rr_set_methods[method]));
  return zx_null();
}

static Value rr_set(Value ctx, Value args) {
  Value inc = zx_array(), exc = zx_array(),
        obj = zx_props("include", inc, "exclude", exc);

  for (int i = 0; i < 4; i++) {
    zx_set(obj, rr_set_methods[i], zxv_bind(rr_add, zx_list(i < 2 ? inc : exc, i)));
  }
  return rr_methods(obj);
}

static Value rr_part(int key, Value val) {
  if (zxv_is_string(val)) {
    return val;
  }
  if (key == 0) {
    int f = zx_number(val);
    if (f < 0 || f > 6) {
      py_throw("ValueError", "invalid frequency");
    }
    return zxv_string(rr_freq[f]);
  }
  if (key == 5) {
    return rr_stamp(val);
  }
  Value values = zxv_is_array(val) ? val : zx_list(val), items = zx_array();
  for (int i = 0; i < zx_length(values); i++) {
    Value v = zx_get(values, i);
    if (key == 3 || key == 12) {
      int day = zxv_is_number(v) ? (int)zx_number(v) : calendar_field(v, "weekday", -1);
      if (day < 0 || day > 6) {
        py_throw("ValueError", "invalid weekday");
      }
      int ord = zxv_is_number(v) ? 0 : calendar_field(v, "n", 0);
      v = ord ? zx_join(zxv_to_string(zx(ord)), rr_days[day])
              : zxv_string(rr_days[day]);
    }
    zxv_append(items, v);
  }
  return py_join_str(zx(","), items);
}

static Value rr_construct(Value base, Value args);

static Value rr_build(Value opts) {
  Value dt = zx_get(opts, 1), until = zx_get(opts, 5);
  if (py_absent(dt)) {
    dt = dt_now(zx_null(),
                zx_list(py_absent(until) ? zx_null() : zx_get(until, "tzinfo")));
    zx_set(opts, 1, dt);
  }
  Value tz = zx_get(dt, "tzinfo");
  if (py_absent(tz)) {
    tz = zx_null();
  }
  if (!py_absent(until) && py_absent(tz) != py_absent(zx_get(until, "tzinfo"))) {
    py_throw(
        "ValueError",
        "RRULE UNTIL values must be specified in UTC when DTSTART is timezone-aware");
  }
  Value fields = zx_array();
  for (int i = 0; i < 16; i++) {
    Value v = zx_get(opts, i);
    if (i == 1 || py_absent(v)) {
      continue;
    }
    if (i == 4 && zx_number(v) <= 0) {
      continue;
    }
    if (i == 4 && !py_absent(until)) {
      continue;
    }
    if (i == 5 && !py_absent(tz)) {
      v = dt_astimezone(v, zx_list(tz));
    }
    zxv_append(fields, zx_join(rr_keys[i], "=", rr_part(i, v)));
  }
  Value rule = zx_props("spec", py_join(zx(";"), fields), "tz", tz, "start",
                        rr_stamp(dt), "total", zx_get(opts, 4));
  rr_expand(rule, 0);
  zx_set(rule, "replace", zxv_bind(rr_construct, opts));
  return rr_methods(rule);
}

static Value rr_construct(Value base, Value args) {
  Value kw, opts = zx_array();
  size_t n = py_split_args(args, &kw);
  for (int i = 0; i < 16; i++) {
    zxv_append(opts, py_arg(args, n, i, kw, rr_args[i],
                            py_absent(base) ? zx_null() : zx_get(base, i)));
  }
  return rr_build(opts);
}

static Value rr_parse_date(Value text, Value utc) {
  return rr_date(text, zx_length(text) == 16 ? utc : zx_null());
}

static Value rr_parse(Value utc, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value text = py_require_arg(args, n, 0, kw, "s"),
        dt = py_arg(args, n, 1, kw, "dtstart", zx_null());
  int compatible = zx_truth(py_arg(args, n, 5, kw, "compatible", zx_bool(0)));
  int force = compatible || zx_truth(py_arg(args, n, 4, kw, "forceset", zx_bool(0)));
  int unfold = compatible || zx_truth(py_arg(args, n, 3, kw, "unfold", zx_bool(0)));
  if (zx_truth(py_arg(args, n, 6, kw, "ignoretz", zx_bool(0)))) {
    utc = zx_null();
  }
  char *s = py_cstr(text, NULL);
  int j = 0;
  for (int i = 0; s[i]; i++) {
    char c = s[i];
    if (c == '\r') {
      continue;
    }
    if (unfold && c == '\n' && (s[i + 1] == ' ' || s[i + 1] == '\t')) {
      i++;
      continue;
    }
    if (c == ' ' || c == '\t') {
      c = '\n';
    }
    s[j++] = c >= 'a' && c <= 'z' ? c - 32 : c;
  }
  s[j] = 0;
  Value lines = py_split(zxv_string(s), zx("\n"));
  free(s);
  Value set = rr_set(utc, zx_array()), inc = zx_get(set, "include"),
        exc = zx_get(set, "exclude");
  for (int i = 0; i < zx_length(lines); i++) {
    Value pair = py_split(zx_get(lines, i), zx(":"));
    if (zx_equal(zx_get(pair, 0), "DTSTART")) {
      dt = rr_parse_date(zx_get(pair, 1), utc);
      zx_set(lines, i, "");
    }
  }
  for (int i = 0; i < zx_length(lines); i++) {
    Value line = zx_get(lines, i);
    if (!zx_length(line)) {
      continue;
    }
    Value pair = py_split(line, zx(":")),
          key = zx_length(pair) == 1 ? zx("RRULE") : zx_get(pair, 0),
          body = zx_length(pair) == 1 ? line : zx_get(pair, 1);
    if (zx_equal(key, "RDATE") || zx_equal(key, "EXDATE")) {
      Value dates = py_split(body, zx(","));
      force = 1;
      for (int d = 0; d < zx_length(dates); d++) {
        zxv_append(zx_equal(key, "RDATE") ? inc : exc,
                   rr_parse_date(zx_get(dates, d), utc));
      }
      continue;
    }
    if (!zx_equal(key, "RRULE") && !zx_equal(key, "EXRULE")) {
      py_throw("ValueError", "unsupported recurrence property");
    }
    Value opts = zx_array();
    zx_set(opts, 1, dt);
    Value parts = py_split(body, zx(";"));
    for (int p = 0; p < zx_length(parts); p++) {
      Value field = py_split(zx_get(parts, p), zx("="));
      int k = 0;
      while (k < 16 && !zx_equal(zx_get(field, 0), rr_keys[k])) {
        k++;
      }
      if (k == 16 || k == 1 || zx_length(field) != 2) {
        py_throw("ValueError", "invalid recurrence parameter");
      }
      Value v = zx_get(field, 1);
      if (k == 5) {
        v = rr_parse_date(v, utc);
      }
      if (k == 4) {
        char *digits = py_cstr(v, NULL);
        int count;
        char extra;
        int ok = sscanf(digits, "%d%c", &count, &extra) == 1;
        free(digits);
        if (!ok) {
          py_throw("ValueError", "invalid count");
        }
        v = zx(count);
      }
      zx_set(opts, k, v);
    }
    zxv_append(zx_equal(key, "RRULE") ? inc : exc, rr_build(opts));
  }
  if (!force && zx_length(inc) == 1 && !zx_length(exc)) {
    return zx_get(inc, 0);
  }
  if (compatible && !py_absent(dt)) {
    zxv_append(inc, dt);
  }
  if (!zx_length(inc) && !zx_length(exc)) {
    py_throw("ValueError", "empty string");
  }
  return set;
}

static Value du_rrule_module(Value utc, Value relative) {
  Value module = zx_props("rrule", zxv_bind(rr_construct, zx_null()), "rruleset",
                          zxv_bind(rr_set, utc), "rrulestr", zxv_bind(rr_parse, utc));
  for (int i = 0; i < 7; i++) {
    zx_set(module, rr_freq[i], i);
    zx_set(module, rr_days[i], zx_get(relative, rr_days[i]));
  }
  return module;
}
