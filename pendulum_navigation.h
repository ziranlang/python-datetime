/* Work in ordinals for civil selections. A clock is retained only by next/previous
 * with keep_time, and by explicit field replacements. */
static Value pendulum_civil(Value self, long long ordinal, int keep) {
  int y, m, d;
  checked_ordinal(ordinal, &y, &m, &d);
  if (!zx_truth(zx_get(self, "_dt"))) {
    return pendulum_wrap(make_date(y, m, d));
  }
  Value dt = keep ? dt_replace(self, zx_list(y, m, d))
                  : make_datetime(y, m, d, 0, 0, 0, 0, zx_get(self, "tzinfo"));
  return pendulum_wrap(dt);
}

static Value pendulum_neighbor(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  size_t n = py_split_args(args, &kw);
  int direction = zx_number(zx_get(context, 1));
  int day = zx_number(date_weekday(self, args));
  Value target = py_arg(args, n, 0, kw, "day_of_week", zx_null());
  int offset = py_absent(target) ? 0 : pendulum_week_index(target) - day;
  int steps = (direction * offset + 6) % 7 + 1;
  return pendulum_civil(self, date_ordinal(self) + direction * steps,
                        zx_truth(py_arg(args, n, 1, kw, "keep_time", zx_bool(0))));
}

static Value pendulum_occurrence(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  size_t n = py_split_args(args, &kw);
  int mode = zx_number(zx_get(context, 1));
  Value unit = py_require_arg(args, n, 0, kw, "unit");
  int span = zx_equal(unit, "month")     ? 1
             : zx_equal(unit, "quarter") ? 3
             : zx_equal(unit, "year")    ? 12
                                         : 0;
  if (!span) {
    py_throw("ValueError", "invalid calendar unit");
  }
  int year = calendar_field(self, "year", 0), month = calendar_field(self, "month", 0);
  int first = (month - 1) / span * span + 1, last = first + span - 1;
  long long start = ziran_ymd_to_ord(year, first, 1),
            end = ziran_ymd_to_ord(year, last, ziran_days_in_month(year, last));
  long long ord = mode < 0 ? end : start;
  Value target = mode ? py_arg(args, n, 1, kw, "day_of_week", zx_null())
                      : py_require_arg(args, n, 2, kw, "day_of_week");
  if (!py_absent(target)) {
    int day = pendulum_week_index(target), current = (ord - 1) % 7;
    double nth = mode ? 1 : zx_number(py_require_arg(args, n, 1, kw, "nth"));
    if (!(nth >= 1 && nth <= 53 && floor(nth) == nth)) {
      py_throw("ValueError", "invalid weekday occurrence");
    }
    ord += mode < 0 ? -((current - day + 7) % 7)
                    : (day - current + 7) % 7 + 7 * ((int)nth - 1);
    if (ord > end) {
      py_throw("ValueError", "weekday outside calendar unit");
    }
  }
  return pendulum_civil(self, ord, 0);
}

static Value pendulum_set(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  size_t n = py_split_args(args, &kw);
  int timed = zx_truth(zx_get(self, "_dt")), at = zx_truth(zx_get(context, 1));
  const char *keys[] = {"year",   "month",  "day",         "hour",
                        "minute", "second", "microsecond", "tz"};
  Value fields = zx_array();
  for (int i = 0; i < (timed ? 8 : 3); i++) {
    Value old = zx_get(self, i == 7 ? "tzinfo" : keys[i]);
    Value val = at && (i < 3 || i == 7)
                    ? old
                    : py_arg(args, n, at ? i - 3 : i, kw, keys[i], at ? zx(0) : old);
    if (py_absent(val)) {
      val = old;
    }
    zxv_append(fields, i == 7 ? pendulum_zone(val) : val);
  }
  return pendulum_wrap(timed ? dt_replace(self, fields) : date_replace(self, fields));
}

static long long pendulum_point(Value obj) {
  if (zx_truth(zx_get(obj, "_time"))) {
    return time_us(obj);
  }
  if (!zx_truth(zx_get(obj, "_dt"))) {
    return date_ordinal(obj);
  }
  long long us = dt_to_epoch_us(obj);
  utc_shift(obj, &us);
  return us;
}

static Value pendulum_distance(Value context, Value args) {
  Value self = zx_get(context, 0), kw;
  int far = zx_truth(zx_get(context, 1)), timed = zx_truth(zx_get(self, "_dt"));
  size_t n = py_split_args(args, &kw);
  if (!n || (!timed && n != 2)) {
    py_throw("TypeError", "expected comparison values");
  }
  long long origin = pendulum_point(self), best = 0, best_point = 0;
  Value result = zx_null();
  for (size_t i = 0; i < n; i++) {
    Value candidate = zx_get(args, i);
    long long at = pendulum_point(candidate),
              distance = at > origin ? at - origin : origin - at;
    if (i == 0 || (far ? distance > best : distance < best) ||
        (distance == best && (!timed || (far ? at > best_point : at < best_point)))) {
      result = candidate;
      best = distance;
      best_point = at;
    }
  }
  return result;
}

static Value pendulum_average(Value self, Value args) {
  Value other = zx_get(args, 0);
  int timed = zx_truth(zx_get(self, "_dt"));
  if (py_absent(other)) {
    other = timed ? pendulum_current(zx_get(self, "tzinfo"))
                  : dt_date(pendulum_current(zx_null()), zx_array());
  }
  long long a = pendulum_point(self), diff = pendulum_point(other) - a;
  if (!timed) {
    return pendulum_civil(self, a + diff / 2, 0);
  }
  return pendulum_wrap(epoch_us_to_dt(dt_to_epoch_us(self) + floor_div(diff, 2),
                                      zx_get(self, "tzinfo")));
}

static void pendulum_navigation(Value obj) {
  zx_set(obj, "closest", zxv_bind(pendulum_distance, zx_list(obj, 0)));
  zx_set(obj, "farthest", zxv_bind(pendulum_distance, zx_list(obj, 1)));
  if (zx_truth(zx_get(obj, "_time"))) {
    return;
  }
  zx_set(obj, "average", zxv_bind(pendulum_average, obj));
  zx_set(obj, "next", zxv_bind(pendulum_neighbor, zx_list(obj, 1)));
  zx_set(obj, "previous", zxv_bind(pendulum_neighbor, zx_list(obj, -1)));
  zx_set(obj, "first_of", zxv_bind(pendulum_occurrence, zx_list(obj, 1)));
  zx_set(obj, "last_of", zxv_bind(pendulum_occurrence, zx_list(obj, -1)));
  zx_set(obj, "nth_of", zxv_bind(pendulum_occurrence, zx_list(obj, 0)));
  zx_set(obj, "set", zxv_bind(pendulum_set, zx_list(obj, 0)));
  if (zx_truth(zx_get(obj, "_dt"))) {
    zx_set(obj, "on", zx_get(obj, "set"));
    zx_set(obj, "at", zxv_bind(pendulum_set, zx_list(obj, 1)));
  }
}
