#include "../python/py_common.h"
#include <zx.h>
#include "zoneinfo_tzif.h"

static Value missing_class;

static Value delta(int seconds) {
  return zxv_call2(zxv_import("./datetime.c", "timedelta"), zx(0), zx(seconds));
}

#include "zoneinfo_impl.h"

static Value zone_string(Value ctx, Value args) {
  (void)args;
  return ctx;
}

static Value missing(Value ctx, Value args) {
  (void)ctx;
  return zx_props("kind", "ZoneInfoNotFoundError", "$type", missing_class, "args",
                  py_tuple_from_array(args), "message", zx_get(args, 0));
}

static Value make_zone(Value binding, Value args) {
  Value state = zx_get(binding, 0), mode = zx_get(binding, 1);
  Value cache = zx_get(state, "cache"), zone_class = zx_get(state, "type");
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
  Value factory = py_numeric_factory(state);
  if (!py_absent(factory)) {
    zx_set(z, "$float", factory);
  }
  zoneinfo_load(z, data);
  Value repr = py_absent(key) ? zx("zoneinfo.ZoneInfo.from_file(...)")
                              : zx_join("zoneinfo.ZoneInfo(key='", key, "')");
  zx_set(z, "__repr__", zxv_bind(zone_string, repr));
  zx_set(z, "__str__", zxv_bind(zone_string, py_absent(key) ? repr : key));
  if (cached) {
    zxv_set(cache, key, z);
  }
  return z;
}

static Value clear_cache(Value state, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n) {
    py_throw("TypeError", "clear_cache takes no positional arguments");
  }
  const char *only = "only_keys";
  py_validate_keywords(kw, 0, &only, 1);
  Value keys = py_absent(kw) ? zx_null() : zx_get(kw, "only_keys");
  if (py_absent(keys)) {
    zx_set(state, "cache", zx_object());
  } else {
    Value cache = zx_get(state, "cache");
    keys = py_to_array(keys);
    for (int i = 0; i < zx_length(keys); i++) {
      zxv_set(cache, zx_get(keys, i), zx_undefined());
    }
  }
  return zx_null();
}

/* The Python binding and ordinary typed consumers have separate caches.
 * Reusing a zone must also preserve its constructor and number representation. */
static Value zone_constructor(Value factory) {
  Value state = zx_props("cache", zx_object(), "$float", factory);
  Value zone_class = zxv_bind(make_zone, zx_list(state, "cache"));
  zx_set(state, "type", zone_class);
  zx_set(zone_class, "__name__", "ZoneInfo");
  zx_set(zone_class, "__module__", "zoneinfo");
  zx_set(zone_class, "__base__", zxv_import("./datetime.c", "tzinfo"));
  zx_set(zone_class, "clear_cache", zxv_bind(clear_cache, state));
  zx_set(zone_class, "no_cache", zxv_bind(make_zone, zx_list(state, "new")));
  zx_set(zone_class, "from_file", zxv_bind(make_zone, zx_list(state, "file")));
  return zone_class;
}

static Value python_numeric(Value unused, Value args) {
  (void)unused;
  return zx_props("ZoneInfo", zone_constructor(zx_get(args, 0)));
}

static void zx_module_init(void) {
  zxv_export("ZoneInfo", zone_constructor(zx_undefined()));
  zxv_export("_python_numeric", zxv_bind(python_numeric, zx_undefined()));
  missing_class = zxv_bind(missing, zx_null());
  zx_set(missing_class, "__module__", "zoneinfo");
  zx_set(missing_class, "kind", "ZoneInfoNotFoundError");
  zx_set(missing_class, "__name__", "ZoneInfoNotFoundError");
  zx_set(missing_class, "__base__",
         zx_get(zxv_import("ziran/python/exceptions.c", "types"), "KeyError"));
  zxv_export("ZoneInfoNotFoundError", missing_class);
}
