/* WeekDay is an IntEnum with the same Monday-first numbering as calendar.Day. */
static Value pendulum_week_configure(Value end, Value args) {
  int index = pendulum_week_index(zx_get(args, 0));
  if (zx_truth(end)) {
    pendulum_week_end = index;
  } else {
    pendulum_week_start = index;
  }
  return zx_null();
}

static void pendulum_week_install(Value module) {
  static const char *const days[] = {"MONDAY", "TUESDAY",  "WEDNESDAY", "THURSDAY",
                                     "FRIDAY", "SATURDAY", "SUNDAY"};
  Value type = calendar_register_enum("WeekDay", days, 0, 7);
  zx_set(type, "__module__", "pendulum.day");
  zx_set(module, "WeekDay", type);
  for (int i = 0; i < 7; i++) {
    Value member = zx_get(type, days[i]);
    zx_set(member, "__repr__",
           zxv_bind(calendar_constant,
                    zx_join("<WeekDay.", days[i], ": ", zxv_to_string(zx(i)), ">")));
    zx_set(module, days[i], member);
  }
  pendulum_week_start = 0;
  pendulum_week_end = 6;
  zx_set(module, "week_starts_at", zxv_bind(pendulum_week_configure, zx_bool(0)));
  zx_set(module, "week_ends_at", zxv_bind(pendulum_week_configure, zx_bool(1)));
  zx_set(module, "__version__", "3.1.0");
  zx_set(module, "DAYS_PER_WEEK", 7);
  zx_set(module, "HOURS_PER_DAY", 24);
  zx_set(module, "MINUTES_PER_HOUR", 60);
  zx_set(module, "MONTHS_PER_YEAR", 12);
  zx_set(module, "SECONDS_PER_DAY", 86400);
  zx_set(module, "SECONDS_PER_HOUR", 3600);
  zx_set(module, "SECONDS_PER_MINUTE", 60);
  zx_set(module, "WEEKS_PER_YEAR", 52);
  zx_set(module, "YEARS_PER_CENTURY", 100);
  zx_set(module, "YEARS_PER_DECADE", 10);
}
