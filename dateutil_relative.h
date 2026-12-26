/* Preserve fractional fields until normalized() or calendar application. */
static Value du_normalized(Value self, Value args);

static Value du_delta(Value source, int normalize) {
  const char *fields[] = {"days", "hours", "minutes", "seconds", "microseconds"};
  const int units[] = {1, 24, 60, 60, 1000000};
  double values[5];
  for (int i = 0; i < 5; i++) {
    Value v = zx_get(source, fields[i]);
    values[i] = py_absent(v) ? 0 : zx_number(v);
    if (!isfinite(values[i])) {
      py_throw("ValueError", "invalid relative field");
    }
  }
  if (!normalize && !py_absent(zx_get(source, "weeks"))) {
    values[0] += 7 * zx_number(zx_get(source, "weeks"));
  }
  if (normalize) {
    for (int i = 1; i < 5; i++) {
      double whole = trunc(values[i - 1]);
      values[i] += (values[i - 1] - whole) * units[i];
      values[i - 1] = whole;
    }
    values[4] = nearbyint(values[4]);
  }
  for (int i = 4; i > 0; i--) {
    values[i - 1] += trunc(values[i] / units[i]);
    values[i] = fmod(values[i], units[i]);
  }
  int months = calendar_field(source, "months", 0);
  Value result = zx_props("$relative", zx_bool(1), "years",
                          calendar_field(source, "years", 0) + months / 12, "months",
                          months % 12, "weeks", trunc(values[0] / 7), "leapdays",
                          calendar_field(source, "leapdays", 0));
  for (int i = 0; i < 5; i++) {
    zx_set(result, fields[i], values[i]);
  }
  const char *absolute[] = {"year",   "month",  "day",         "hour",
                            "minute", "second", "microsecond", "weekday"};
  for (int i = 0; i < 8; i++) {
    Value field = zx_get(source, absolute[i]);
    zx_set(result, absolute[i], py_absent(field) ? zx_null() : field);
  }
  zx_set(result, "normalized", zxv_bind(du_normalized, result));
  return result;
}

static Value du_normalized(Value self, Value args) {
  return du_delta(self, 1);
}

static Value relative_ctor(Value ctx, Value args) {
  Value kw;
  if (py_split_args(args, &kw)) {
    py_throw("TypeError", "expected calendar keywords");
  }
  return du_delta(py_absent(kw) ? zx_object() : kw, 0);
}
