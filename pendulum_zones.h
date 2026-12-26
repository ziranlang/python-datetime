/* Pendulum 3.1.0 (MIT) semantics over the shared ZoneInfo/TZif reader.
 * Keep Pendulum instances separate from the stdlib cache. */
#include "zoneinfo_tzif.h"

static Value delta(int seconds) {
  return make_timedelta_us(seconds * 1000000LL);
}

#include "zoneinfo_impl.h"

static Value pz_default, pz_utc, pz_named, pz_fixed, pz_cache, pz_mock, pz_system,
    pz_names;

static Value pz_localize(Value zone, Value dt, int strict) {
  long long wall = dt_to_epoch_us(dt);
  int fold = (int)zx_number(zx_get(dt, "fold"));
  Value result = epoch_us_to_dt(wall, zone);
  if (py_absent(zx_get(zone, "key"))) {
    return result;
  }
  long long before = td_total_us(zxv_method1(zone, "utcoffset", result));
  with_fold(result, zx(1));
  long long after = td_total_us(zxv_method1(zone, "utcoffset", result));
  if (strict && before != after) {
    py_throw(before < after ? "NonExistingTime" : "AmbiguousTime",
             "Unknown local time");
  }
  if (after > before) {
    return epoch_us_to_dt(wall + (fold ? after - before : before - after), zone);
  }
  return with_fold(result, zx(fold));
}

static Value pz_convert(Value zone, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value dt = py_require_arg(args, n, 0, kw, "dt");
  int strict = zx_truth(py_arg(args, n, 1, kw, "raise_on_unknown_times", zx_bool(0)));
  Value result = py_absent(zx_get(dt, "tzinfo")) ? pz_localize(zone, dt, strict)
                                                 : dt_astimezone(dt, zx_list(zone));
  return !py_absent(zx_get(dt, "in_tz")) ? pendulum_wrap(result) : result;
}

static Value pz_datetime(Value zone, Value args) {
  return pz_localize(zone, with_fold(dt_ctor(zx_null(), args), zx(1)), 0);
}

static Value pz_equal(Value self, Value args) {
  Value other = zx_get(args, 0), type = zx_get(self, "$type");
  if (py_absent(other) || !zx_equal(zx_get(other, "$type"), type)) {
    return zx_bool(0);
  }
  const char *key = zx_equal(type, pz_named) ? "key" : "offset";
  return zx_bool(zx_equal(zx_get(self, key), zx_get(other, key)));
}

static Value pz_finish(Value zone, Value type, Value name, Value repr) {
  zx_set(zone, "$type", type);
  zx_set(zone, "__eq__", zxv_bind(pz_equal, zone));
  zx_set(zone, "name", name);
  zx_set(zone, "__repr__", zxv_bind(calendar_constant, repr));
  zx_set(zone, "__str__", zxv_bind(calendar_constant, repr));
  zx_set(zone, "convert", zxv_bind(pz_convert, zone));
  zx_set(zone, "datetime", zxv_bind(pz_datetime, zone));
  return zone;
}

static Value pz_make(Value mode, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int fixed = zx_equal(mode, "fixed"), file = zx_equal(mode, "from_file"),
      factory = zx_equal(mode, "timezone");
  Value key = py_require_arg(args, n, 0, kw,
                             fixed     ? "offset"
                             : factory ? "name"
                             : file    ? "file_obj"
                                       : "key");
  if (factory && zxv_is_string(key) && zx_equal(zx_method(key, "toLowerCase"), "utc")) {
    return pz_utc;
  }
  int cached = factory || zx_equal(mode, "named");
  Value id =
      zx_join(zxv_is_number(key) ? zx("offset:") : zx("key:"), zxv_to_string(key));
  if (cached && !py_absent(zxv_get(pz_cache, id))) {
    return zxv_get(pz_cache, id);
  }
  Value zone;
  if (fixed || (factory && zxv_is_number(key))) {
    if (!zxv_is_number(key)) {
      py_throw("TypeError", "expected numeric offset");
    }
    double seconds = zx_number(key);
    if (!(seconds > -86400 && seconds < 86400)) {
      py_throw("ValueError", "offset must be less than a day");
    }
    Value name = factory ? zx_null() : py_arg(args, n, 1, kw, "name", zx_null());
    if (!zx_truth(name)) {
      int minutes = (int)(fabs(seconds) / 60);
      char buf[16];
      snprintf(buf, sizeof(buf), "%c%02d:%02d", seconds < 0 ? '-' : '+', minutes / 60,
               minutes % 60);
      name = zx(buf);
    }
    zone = make_timezone(make_timedelta_us((long long)(seconds * 1000000)), name);
    zx_set(zone, "offset", key);
    zx_set(zone, "dst", zxv_bind(calendar_constant, make_timedelta_us(0)));
    pz_finish(zone, pz_fixed, name,
              zx_join("FixedTimezone(", zxv_to_string(key), ", name=\"", name, "\")"));
  } else {
    Value data;
    if (file) {
      data = zxv_method0(key, "read");
      key = py_arg(args, n, 1, kw, "key", zx_null());
    } else {
      if (!zxv_is_string(key)) {
        py_throw("TypeError", "expected zone name");
      }
      data = zxv_call1(zxv_native("time.zoneFile"), key);
      if (py_absent(data)) {
        py_throw_val("InvalidTimezone", key);
      }
    }
    zone = zx_props("key", key);
    zoneinfo_load(zone, data);
    pz_finish(zone, pz_named, key,
              zx_join("Timezone('", py_absent(key) ? zx("None") : key, "')"));
    zx_set(zone, "__str__", zxv_bind(calendar_constant, key));
  }
  if (cached) {
    zxv_set(pz_cache, id, zone);
  }
  return zone;
}

static Value pz_clear(Value ctx, Value args) {
  (void)ctx;
  Value kw;
  py_split_args(args, &kw);
  Value keys = py_absent(kw) ? zx_null() : zx_get(kw, "only_keys");
  if (py_absent(keys)) {
    pz_cache = zx_object();
  } else {
    keys = py_to_array(keys);
    for (int i = 0; i < zx_length(keys); i++) {
      zxv_set(pz_cache, zx_join("key:", zx_get(keys, i)), zx_undefined());
    }
  }
  return zx_null();
}

/* Locale operations DATA_ZONE and DATA_VALUES(timeZone). */
static Value pz_system_zone(void) {
  if (py_absent(pz_system)) {
    const char *tz = getenv("TZ");
    Value name = tz && *tz ? zx(tz[0] == ':' ? tz + 1 : tz) : zxv_locale(8, zx_array());
    pz_system = pz_make(zx("timezone"), zx_list(name));
  }
  return pz_system;
}

static Value pz_local(Value ctx, Value args) {
  (void)ctx;
  (void)args;
  return py_absent(pz_mock) ? pz_system_zone() : pz_mock;
}

static Value pz_list(Value ctx, Value args) {
  (void)ctx;
  (void)args;
  if (py_absent(pz_names)) {
    pz_names = zxv_new_set(zxv_locale(6, zx_list(3)));
    zx_method(pz_names, "add", "UTC");
    /* The locale database lists canonical IDs. The IANA source index also
     * includes links such as US/Eastern and the Etc fixed-offset zones. */
    Value index = zxv_call2(zxv_native("process.readText"),
                            zx("/usr/share/zoneinfo/tzdata.zi"), zx(1048576));
    if (zxv_is_string(index)) {
      Value lines = zx_method(index, "split", "\n");
      for (int i = 0; i < zx_length(lines); i++) {
        Value line = zx_get(lines, i);
        if (zx_length(line) < 3) {
          continue;
        }
        int tag = zx_char_code(line, 0);
        if ((tag == 'L' || tag == 'Z') && zx_char_code(line, 1) == ' ') {
          Value parts = zx_method(line, "split", " ");
          zx_method(pz_names, "add", zx_get(parts, tag == 'L' ? 2 : 1));
        }
      }
    }
  }
  return pz_names;
}

static Value pz_set(Value mode, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value mock = py_arg(args, n, 0, kw, "mock", zx_null());
  if (zx_equal(mode, "test")) {
    return zx_props("__enter__", zxv_bind(pz_set, zx_list(mock)), "__exit__",
                    zxv_bind(pz_set, zx("exit")));
  }
  pz_mock = zx_equal(mode, "exit")  ? zx_null()
            : zx_equal(mode, "set") ? mock
                                    : zx_get(mode, 0);
  return zx_null();
}

static Value pendulum_zone(Value tz) {
  if (zx_equal(tz, pz_default)) {
    return pz_utc;
  }
  if (zx_equal(tz, "local")) {
    return pz_local(zx_null(), zx_null());
  }
  if (py_is_real(tz)) {
    tz = zxv_number(trunc(zx_number(tz) * 3600));
  } else if (!zxv_is_string(tz)) {
    return tz;
  }
  return pz_make(zx("timezone"), zx_list(tz));
}

static Value pz_change(Value ctx, Value args) {
  Value self = zx_get(ctx, 0), kw;
  int astimezone = zx_truth(zx_get(ctx, 1));
  size_t n = py_split_args(args, &kw);
  Value tz = astimezone ? py_arg(args, n, 0, kw, "tz", zx_null())
                        : py_require_arg(args, n, 0, kw, "tz");
  if (astimezone && (zxv_is_string(tz) || zxv_is_number(tz))) {
    py_throw("TypeError", "expected tzinfo");
  }
  /* datetime.astimezone consults the OS even under test_local_timezone. */
  Value zone = py_absent(tz)
                   ? (astimezone ? pz_system_zone() : pz_local(zx_null(), zx_null()))
                   : pendulum_zone(tz);
  if (py_absent(zx_get(self, "tzinfo"))) {
    if (!astimezone) {
      return pendulum_wrap(pz_localize(
          zone, with_fold(epoch_us_to_dt(dt_to_epoch_us(self), zx_null()), zx(1)), 0));
    }
    self = pz_localize(pz_system_zone(), self, 0);
  }
  return pendulum_wrap(dt_astimezone(self, zx_list(zone)));
}

static Value pz_test(Value ctx, Value args) {
  (void)args;
  Value self = zx_get(ctx, 0);
  if (zx_truth(zx_get(ctx, 1))) {
    Value dst = get_zone_info(zx_list(self, "dst"), zx_null());
    return zx_bool(py_absent(dst) || td_total_us(dst) != 0);
  }
  Value local = pz_change(zx_list(self, 0), zx_list(pz_local(zx_null(), zx_null())));
  return zx_bool(zx_equal(zx_get(self, "offset"), zx_get(local, "offset")));
}

static void pendulum_zones_attach(Value obj) {
  Value zone = zx_get(obj, "tzinfo");
  if (!py_absent(zone) && !py_absent(zx_get(zone, "name"))) {
    zx_set(obj, "timezone_name", zx_get(zone, "name"));
  }
  Value change = zxv_bind(pz_change, zx_list(obj, 0));
  zx_set(obj, "in_tz", change);
  zx_set(obj, "in_timezone", change);
  zx_set(obj, "astimezone", zxv_bind(pz_change, zx_list(obj, 1)));
  zx_set(obj, "is_dst", zxv_bind(pz_test, zx_list(obj, 1)));
  zx_set(obj, "is_local", zxv_bind(pz_test, zx_list(obj, 0)));
}

static void pendulum_zones_install(Value module) {
  pz_cache = zx_object();
  pz_mock = pz_system = pz_names = zx_null();
  pz_named = zxv_bind(pz_make, zx("named"));
  pz_fixed = zxv_bind(pz_make, zx("fixed"));
  zx_set(pz_named, "__name__", "Timezone");
  zx_set(pz_fixed, "__name__", "FixedTimezone");
  zx_set(pz_named, "no_cache", zxv_bind(pz_make, zx("no_cache")));
  zx_set(pz_named, "from_file", zxv_bind(pz_make, zx("from_file")));
  zx_set(pz_named, "clear_cache", zxv_bind(pz_clear, zx_null()));
  pz_default = zx_get(module, "UTC");
  pz_utc = make_timezone(make_timedelta_us(0), zx("UTC"));
  zx_set(pz_utc, "key", "UTC");
  zx_set(pz_utc, "dst", zxv_bind(calendar_constant, make_timedelta_us(0)));
  pz_finish(pz_utc, pz_named, zx("UTC"), zx("Timezone('UTC')"));
  zx_set(pz_utc, "__str__", zxv_bind(calendar_constant, zx("UTC")));
  zx_set(pz_cache, "key:UTC", pz_utc);
  zx_set(module, "UTC", pz_utc);
  zx_set(module, "Timezone", pz_named);
  zx_set(module, "FixedTimezone", pz_fixed);
  zx_set(module, "timezone", zxv_bind(pz_make, zx("timezone")));
  zx_set(module, "local_timezone", zxv_bind(pz_local, zx_null()));
  zx_set(module, "timezones", zxv_bind(pz_list, zx_null()));
  zx_set(module, "set_local_timezone", zxv_bind(pz_set, zx("set")));
  zx_set(module, "test_local_timezone", zxv_bind(pz_set, zx("test")));
}
