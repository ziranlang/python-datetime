/* Pendulum's traveller moves an instant. Resolve the target civil timezone on
 * each read so changing the local timezone never changes the stored instant. */
static long long pendulum_anchor, pendulum_start;
static int pendulum_travelling, pendulum_frozen;
static Value pendulum_traveller;

static long long pendulum_ticks(void) {
  return (long long)(zxv_now() * 1000.0);
}

static long long pendulum_instant(void) {
  if (!pendulum_travelling) {
    return pendulum_ticks();
  }
  return pendulum_anchor + (pendulum_frozen ? 0 : pendulum_ticks() - pendulum_start);
}

static Value pendulum_current(Value zone) {
  if (py_absent(zone)) {
    zone = zx("local");
  }
  zone = pendulum_zone(zone);
  return zxv_method1(zone, "fromutc", epoch_us_to_dt(pendulum_instant(), zone));
}

static Value pendulum_now(Value kind, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value zone =
      zx_equal(kind, "utc") ? zx("UTC") : py_arg(args, n, 0, kw, "tz", zx_null());
  Value now = pendulum_current(zone);
  if (zx_equal(kind, "date")) {
    return pendulum_wrap(dt_date(now, zx_array()));
  }
  if (zxv_is_number(kind)) {
    return pendulum_civil(now, date_ordinal(now) + (int)zx_number(kind), 0);
  }
  return pendulum_wrap(now);
}

static Value pendulum_travel(Value mode, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (zx_equal(mode, "exit") || zx_equal(mode, "travel_back")) {
    pendulum_travelling = 0;
    return zx_equal(mode, "exit") ? zx_null() : pendulum_traveller;
  }
  long long instant = pendulum_instant();
  if (zx_equal(mode, "travel_to")) {
    instant = pendulum_point(py_require_arg(args, n, 0, kw, "dt"));
  }
  if (zx_equal(mode, "travel")) {
    instant =
        pendulum_point(pendulum_shift(zx_list(pendulum_current(zx_null()), 1), args));
  }
  if (!pendulum_travelling) {
    pendulum_frozen = zx_truth(zx_get(kw, "freeze"));
  }
  if (zx_equal(mode, "freeze")) {
    pendulum_frozen = 1;
  }
  pendulum_anchor = instant;
  pendulum_start = pendulum_ticks();
  pendulum_travelling = 1;
  return pendulum_traveller;
}

static Value pendulum_age(Value self, Value args) {
  Value now = pendulum_current(zx_get(self, "tzinfo"));
  int years = calendar_field(now, "year", 0) - calendar_field(self, "year", 0);
  int months = calendar_field(now, "month", 0) - calendar_field(self, "month", 0);
  int days = calendar_field(now, "day", 0) - calendar_field(self, "day", 0);
  if (years > 0 && months * 32 + days < 0) {
    years--;
  }
  if (years < 0 && months * 32 + days > 0) {
    years++;
  }
  return zx(years);
}

static Value pendulum_compare_now(Value ctx, Value args) {
  Value self = zx_get(ctx, 0);
  long long now = zx_truth(zx_get(self, "_dt"))
                      ? pendulum_instant()
                      : date_ordinal(pendulum_current(zx_null()));
  long long value = pendulum_point(self);
  return zx_bool(zx_truth(zx_get(ctx, 1)) ? value > now : value < now);
}

static void pendulum_clock_attach(Value obj) {
  zxv_define_property(obj, zx("age"), zx_props("get", zxv_bind(pendulum_age, obj)));
  zx_set(obj, "is_past", zxv_bind(pendulum_compare_now, zx_list(obj, 0)));
  zx_set(obj, "is_future", zxv_bind(pendulum_compare_now, zx_list(obj, 1)));
}

static void pendulum_clock_install(Value module) {
  Value dt = zx_get(module, "DateTime"), now = zxv_bind(pendulum_now, zx("now"));
  zx_set(dt, "now", now);
  zx_set(dt, "today", now);
  zx_set(dt, "utcnow", zxv_bind(pendulum_now, zx("utc")));
  zx_set(zx_get(module, "Date"), "today", zxv_bind(pendulum_now, zx("date")));
  zx_set(module, "local", zxv_bind(pendulum_datetime, zx("local")));
  zx_set(module, "now", now);
  zx_set(module, "today", zxv_bind(pendulum_now, zx(0)));
  zx_set(module, "tomorrow", zxv_bind(pendulum_now, zx(1)));
  zx_set(module, "yesterday", zxv_bind(pendulum_now, zx(-1)));
  pendulum_travelling = 0;
  pendulum_traveller = zx_object();
  zx_set(pendulum_traveller, "__enter__",
         zxv_bind(calendar_constant, pendulum_traveller));
  zx_set(pendulum_traveller, "__exit__", zxv_bind(pendulum_travel, zx("exit")));
  const char *actions[] = {"freeze", "travel", "travel_to", "travel_back"};
  for (int i = 0; i < 4; i++) {
    Value method = zxv_bind(pendulum_travel, zxv_string(actions[i]));
    zx_set(module, actions[i], method);
    zx_set(pendulum_traveller, actions[i], method);
  }
}
