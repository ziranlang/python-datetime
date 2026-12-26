#include "../python/py_common.h"
#include <zx.h>
#include "../time/tzif.h"

static void invalid_zone(void) {
  py_throw("ValueError", "Invalid TZif file");
}

static Value cache, zone_class, missing_class;

static double wall(Value dt) {
  return ziran_days_from_civil(field(dt, "year"), field(dt, "month"),
                               field(dt, "day")) *
             86400 +
         field(dt, "hour") * 3600 + field(dt, "minute") * 60 + field(dt, "second");
}

static Value delta(int seconds) {
  return zxv_call2(zxv_import("./datetime.c", "timedelta"), zx(0), zx(seconds));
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
  return delta(field(type, zx_equal(op, "dst") ? "dst" : "offset"));
}

static Value zone_string(Value ctx, Value args) {
  (void)args;
  return ctx;
}

static Value missing(Value ctx, Value args) {
  (void)ctx;
  return zx_props("kind", "ZoneInfoNotFoundError", "$type", missing_class, "args",
                  py_tuple_from_array(args), "message", zx_get(args, 0));
}

static Value make_zone(Value mode, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int file = zx_equal(mode, "file"), cached = zx_equal(mode, "cache");
  const char *names[] = {"file_obj", "key"};
  py_validate_keywords(kw, n, file ? names : names + 1, file ? 2 : 1);
  if (n > (file ? 2 : 1)) {
    py_throw("TypeError", "too many arguments");
  }
  Value key = file ? py_arg(args, n, 1, kw, "key", zx_null())
                   : py_require_arg(args, n, 0, kw, "key"),
        data;
  if (file) {
    Value f = py_require_arg(args, n, 0, kw, "file_obj");
    data = zxv_method0(f, "read");
    if (!py_is_bytes(data)) {
      py_throw("TypeError", "expected binary data");
    }
  } else {
    if (!zxv_is_string(key)) {
      py_throw("TypeError", "expected str");
    }
    size_t len;
    char *s = py_cstr(key, &len);
    int invalid =
        !len || strlen(s) != len || s[0] == '/' || s[len - 1] == '/' || strstr(s, "//");
    for (size_t i = 0; i < len; i++) {
      if ((!i || s[i - 1] == '/') && s[i] == '.' &&
          (!s[i + 1] || s[i + 1] == '/' ||
           (s[i + 1] == '.' && (!s[i + 2] || s[i + 2] == '/')))) {
        invalid = 1;
      }
    }
    free(s);
    if (invalid) {
      py_throw("ValueError", "ZoneInfo keys must be normalized relative paths");
    }
    if (cached && !py_absent(zxv_get(cache, key))) {
      return zxv_get(cache, key);
    }
    data = zxv_call1(zxv_native("time.zoneFile"), key);
    if (py_absent(data)) {
      zxv_throw(
          missing(zx_null(), zx_list(zx_join("No time zone found with key ", key))));
    }
  }
  Value z = zx_props("key", key, "$type", zone_class);
  load_tzif(z, data);
  const char *methods[] = {"fromutc", "utcoffset", "dst", "tzname"};
  for (int i = 0; i < 4; i++) {
    zx_set(z, methods[i], zxv_bind(zone_method, zx_list(z, methods[i])));
  }
  Value repr = py_absent(key) ? zx("zoneinfo.ZoneInfo.from_file(...)")
                              : zx_join("zoneinfo.ZoneInfo(key='", key, "')");
  zx_set(z, "__repr__", zxv_bind(zone_string, repr));
  zx_set(z, "__str__", zxv_bind(zone_string, py_absent(key) ? repr : key));
  if (cached) {
    zxv_set(cache, key, z);
  }
  return z;
}

static Value clear_cache(Value ctx, Value args) {
  (void)ctx;
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n) {
    py_throw("TypeError", "clear_cache takes no positional arguments");
  }
  const char *only = "only_keys";
  py_validate_keywords(kw, 0, &only, 1);
  Value keys = py_absent(kw) ? zx_null() : zx_get(kw, "only_keys");
  if (py_absent(keys)) {
    cache = zx_object();
  } else {
    keys = py_to_array(keys);
    for (int i = 0; i < zx_length(keys); i++) {
      zxv_set(cache, zx_get(keys, i), zx_undefined());
    }
  }
  return zx_null();
}

static void zx_module_init(void) {
  cache = zx_object();
  zone_class = zxv_bind(make_zone, zx("cache"));
  zx_set(zone_class, "__name__", "ZoneInfo");
  zx_set(zone_class, "__module__", "zoneinfo");
  zx_set(zone_class, "__base__", zxv_import("./datetime.c", "tzinfo"));
  zx_set(zone_class, "clear_cache", zxv_bind(clear_cache, zx_null()));
  zx_set(zone_class, "no_cache", zxv_bind(make_zone, zx("new")));
  zx_set(zone_class, "from_file", zxv_bind(make_zone, zx("file")));
  zxv_export("ZoneInfo", zone_class);
  missing_class = zxv_bind(missing, zx_null());
  zx_set(missing_class, "__module__", "zoneinfo");
  zx_set(missing_class, "kind", "ZoneInfoNotFoundError");
  zx_set(missing_class, "__name__", "ZoneInfoNotFoundError");
  zx_set(missing_class, "__base__",
         zx_get(zxv_import("ziran/python/exceptions.c", "types"), "KeyError"));
  zxv_export("ZoneInfoNotFoundError", missing_class);
}
