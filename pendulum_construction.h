/* Class factories preserve the input clock and fold. Only naive inputs acquire
 * the requested zone. */
static Value pendulum_instance(Value context, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value kind = zx_get(context, 0), src = py_require_arg(args, n, 0, kw,
                                                        zx_equal(kind, "time") ? "t"
                                                        : zx_equal(kind, "dt") ? "dt"
                                                                               : "obj");
  if (zx_equal(kind, "any") && !py_absent(zx_get(src, "format"))) {
    return src;
  }
  int timed = zx_truth(zx_get(src, "_dt")), clock = zx_truth(zx_get(src, "_time"));
  if (!timed && !clock) {
    if (py_absent(zx_get(src, "year"))) {
      py_throw("TypeError", "expected a date or time");
    }
    return pendulum_wrap(date_replace(src, zx_array()));
  }
  Value obj = timed ? dt_replace(src, zx_array()) : time_replace(src, zx_array());
  if (py_absent(zx_get(obj, "tzinfo"))) {
    zx_set(obj, "tzinfo",
           pendulum_zone(py_arg(args, n, 1, kw, "tz", zx_get(context, 1))));
  }
  return timed ? pendulum_wrap(obj) : pendulum_wrap_time(obj);
}

static Value pendulum_from_seconds(Value kind, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value seconds = py_require_arg(args, n, 0, kw, "t");
  Value zone = py_arg(args, n, 1, kw, "tz", zx_null());
  if (!zx_equal(kind, "utc")) {
    zone = pendulum_zone(py_absent(zone) ? zx("local") : zone);
  }
  Value dt = dt_fromtimestamp(kind, zx_list(seconds, zone));
  return pendulum_wrap(zx_equal(kind, "date") ? dt_date(dt, zx_array()) : dt);
}

static Value pendulum_combine(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value t = py_require_arg(args, n, 1, kw, "time"), tz = zx_get(t, "tzinfo");
  if (py_absent(tz)) {
    tz = pendulum_zone(py_arg(args, n, 2, kw, "tzinfo", zx_null()));
  }
  return pendulum_wrap(
      dt_combine(ctx, zx_list(py_require_arg(args, n, 0, kw, "date"), t, tz)));
}

static Value pendulum_strptime(Value utc, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value dt = dt_strptime(utc, zx_list(py_require_arg(args, n, 0, kw, "time"),
                                      py_require_arg(args, n, 1, kw, "fmt")));
  if (py_absent(zx_get(dt, "tzinfo"))) {
    zx_set(dt, "tzinfo", utc);
  }
  return pendulum_wrap(dt);
}

static void pendulum_factories(Value module) {
  Value utc = zx_get(module, "UTC"), dt = zx_get(module, "DateTime"),
        date = zx_get(module, "Date"), time = zx_get(module, "Time");
  zx_set(module, "instance", zxv_bind(pendulum_instance, zx_list("any", utc)));
  zx_set(dt, "instance", zxv_bind(pendulum_instance, zx_list("dt", utc)));
  zx_set(time, "instance", zxv_bind(pendulum_instance, zx_list("time", utc)));
  zx_set(dt, "create", zx_get(module, "datetime"));
  zx_set(dt, "combine", zxv_bind(pendulum_combine, utc));
  zx_set(dt, "strptime", zxv_bind(pendulum_strptime, utc));
  zx_set(dt, "fromtimestamp", zxv_bind(pendulum_from_seconds, zx("dt")));
  zx_set(dt, "utcfromtimestamp", zxv_bind(pendulum_from_seconds, zx("utc")));
  zx_set(date, "fromtimestamp", zxv_bind(pendulum_from_seconds, zx("date")));
  zx_set(date, "min", pendulum_wrap(make_date(1, 1, 1)));
  zx_set(date, "max", pendulum_wrap(make_date(9999, 12, 31)));
  zx_set(date, "resolution", make_delta(1, 0, 0));
  zx_set(dt, "min", pendulum_wrap(make_datetime(1, 1, 1, 0, 0, 0, 0, utc)));
  zx_set(dt, "max",
         pendulum_wrap(make_datetime(9999, 12, 31, 23, 59, 59, 999999, utc)));
  zx_set(dt, "EPOCH", pendulum_wrap(epoch_us_to_dt(0, utc)));
  zx_set(dt, "resolution", make_timedelta_us(1));
}
