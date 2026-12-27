static double wall(Value dt) {
  return ziran_days_from_civil(field(dt, "year"), field(dt, "month"),
                               field(dt, "day")) *
             86400 +
         field(dt, "hour") * 3600 + field(dt, "minute") * 60 + field(dt, "second");
}

static Value zone_method(Value ctx, Value args) {
  Value z = zx_get(ctx, 0), op = zx_get(ctx, 1), dt = zx_get(args, 0), type;
  if (zx_length(args) != 1) {
    py_throw("TypeError", "expected one argument");
  }
  if (zx_equal(op, "fromutc")) {
    if (py_absent(dt) || !zx_truth(zx_get(dt, "_dt"))) {
      py_throw("TypeError", "fromutc: argument must be a datetime");
    }
    if (!zx_equal(zx_get(dt, "tzinfo"), z)) {
      py_throw("ValueError", "fromutc: dt.tzinfo is not self");
    }
    double utc = wall(dt), local = utc + zone_offset(&z, utc), first, last;
    int count = ziran_zone_instants(local, zone_offset, &z, &first, &last);
    Value result = zxv_method1(dt, "__add__", delta((int)(local - utc)));
    zx_set(result, "fold", count == 2 && utc == last);
    return result;
  }
  if (py_absent(dt)) {
    if (!zx_truth(zx_get(z, "fixed"))) {
      return zx_null();
    }
    type = type_at(z, 0);
  } else {
    double local = wall(dt), first, last;
    int fold = field(dt, "fold");
    int count = ziran_zone_instants(local, zone_offset, &z, &first, &last);
    /* A skipped time uses the pre-transition offset for fold=0. */
    type = type_at(z, count ? (fold ? last : first) : local + (fold ? 86400 : -86400));
  }
  if (zx_equal(op, "tzname")) {
    return zx_get(type, "name");
  }
  Value result = delta(field(type, zx_equal(op, "dst") ? "dst" : "offset"));
  Value factory = py_numeric_factory(z);
  if (!py_absent(factory)) {
    zx_set(result, "$float", factory);
  }
  return result;
}

static void zoneinfo_load(Value z, Value data) {
  load_tzif(z, data);
  const char *methods[] = {"fromutc", "utcoffset", "dst", "tzname"};
  for (int i = 0; i < 4; i++) {
    zx_set(z, methods[i], zxv_bind(zone_method, zx_list(z, methods[i])));
  }
}
