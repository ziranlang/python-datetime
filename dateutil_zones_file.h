/* TZif decoding and UTC transition lookup are shared with ZoneInfo. */
#include "zoneinfo_tzif.h"

static Value du_file_method(Value ctx, Value args) {
  Value zone = zx_get(ctx, 0), op = zx_get(ctx, 1), dt = zx_get(args, 0);
  double first, last;
  if (zx_equal(op, "fromutc")) {
    if (!zx_truth(zx_get(dt, "_dt"))) {
      py_throw("TypeError", "fromutc() requires a datetime argument");
    }
    if (!zx_equal(zx_get(dt, "tzinfo"), zone)) {
      py_throw("ValueError", "dt.tzinfo is not self");
    }
    long long us = dt_to_epoch_us(dt);
    double utc = floor_div(us, 1000000LL), offset = zone_offset(&zone, utc);
    int count = ziran_zone_instants(utc + offset, zone_offset, &zone, &first, &last);
    Value out = epoch_us_to_dt(us + (long long)offset * 1000000LL, zone);
    zx_set(out, "fold", count == 2 && utc == last);
    return out;
  }
  if (py_absent(dt) && !zx_truth(zx_get(zone, "_localFixed"))) {
    return zx_null();
  }
  double wall =
      py_absent(dt) ? zxv_now() / 1000 : floor_div(dt_to_epoch_us(dt), 1000000LL);
  int count = ziran_zone_instants(wall, zone_offset, &zone, &first, &last);
  if (zx_equal(op, "is_ambiguous")) {
    return zx_bool(count == 2);
  }
  Value type;
  if (count) {
    type = type_at(zone, !py_absent(dt) && field(dt, "fold") ? last : first);
  } else {
    /* dateutil indexes transitions in standard wall time. A DST jump
     * selects the new offset, a jump of the base offset keeps the old one. */
    Value before = type_at(zone, wall - 86400), after = type_at(zone, wall + 86400);
    type = field(before, "dst") != field(after, "dst") ? after : before;
  }
  if (zx_equal(op, "tzname")) {
    return zx_get(type, "name");
  }
  return make_timedelta_us(1000000LL *
                           field(type, zx_equal(op, "dst") ? "dst" : "offset"));
}

static Value du_file_zone(Value data, Value filename, int local) {
  Value zone = zx_props("_filename", filename);
  load_tzif(zone, data);
  if (local) {
    double now = zxv_now() / 1000;
    /* tzlocal snapshots the current standard and daylight offsets. With
     * no daylight saving it uses today's standard offset for every year. */
    if (zone_offset(&zone, now) == zone_offset(&zone, now - 182 * 86400)) {
      Value current = type_at(zone, now);
      zx_set(zone, "_localFixed", zx_bool(1));
      zx_set(zone, "at", zx_array());
      zx_set(zone, "standard", current);
      zx_set(zone, "summer", zx_null());
    }
  }
  const char *methods[] = {"utcoffset", "dst", "tzname", "fromutc", "is_ambiguous"};
  for (int i = 0; i < 5; i++) {
    zx_set(zone, methods[i], zxv_bind(du_file_method, zx_list(zone, methods[i])));
  }
  Value repr =
      local ? zx("tzlocal()") : zx_join("tzfile(", calendar_repr(filename), ")");
  zx_set(zone, "__repr__", zxv_bind(calendar_constant, repr));
  zx_set(zone, "__str__", zxv_bind(calendar_constant, repr));
  return zone;
}

static Value du_zone_key(Value name) {
  if (zx_equal(name, "/etc/localtime")) {
    return zx("localtime");
  }
  size_t len;
  char *s = py_cstr(name, &len);
  const char *roots[] = {"/usr/share/zoneinfo/", "/usr/lib/zoneinfo/",
                         "/usr/share/lib/zoneinfo/", "/etc/zoneinfo/"};
  for (int i = 0; i < 4; i++) {
    size_t n = strlen(roots[i]);
    if (len >= n && !strncmp(s, roots[i], n)) {
      name = zxv_units_after(name, n);
      break;
    }
  }
  free(s);
  return name;
}

static Value du_tzfile(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value f = py_require_arg(args, n, 0, kw, "fileobj"),
        name = py_arg(args, n, 1, kw, "filename", zx_null()), data;
  if (zxv_is_string(f)) {
    name = f;
    Value key = du_zone_key(f);
    if (!zx_equal(key, f)) {
      data = zxv_call1(zxv_native("time.zoneFile"), key);
      if (py_absent(data)) {
        py_throw("FileNotFoundError", "No such zone file");
      }
      return du_file_zone(data, name, 0);
    }
    Value file =
        zxv_call2(zxv_import("ziran/python/builtin_io.c", "open"), f, zx("rb"));
    data = zxv_method0(file, "read");
    zxv_method0(file, "close");
  } else {
    data = zxv_method0(f, "read");
    if (py_absent(name)) {
      name = zx_get(f, "name");
      if (py_absent(name)) {
        name = calendar_repr(f);
      }
    }
  }
  return du_file_zone(data, name, 0);
}

static Value du_zone_lookup(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value name = py_arg(args, n, 0, kw, "name", zx_null());
  int local = zx_truth(zx_get(ctx, "local")),
      implicit = local || py_absent(name) || zx_equal(name, "");
  if (implicit) {
    const char *env = getenv("TZ");
    name = env && *env ? zx(env) : zx("/etc/localtime");
  }
  if (!zxv_is_string(name)) {
    py_throw("TypeError", "tzname argument must be a string or None");
  }
  if (zx_char_code(name, 0) == ':') {
    name = zxv_units_after(name, 1);
  }
  Value cache = zx_get(ctx, "cache"), key = du_zone_key(name);
  if (!implicit && !py_absent(zxv_get(cache, name))) {
    return zxv_get(cache, name);
  }
  Value data = zxv_call1(zxv_native("time.zoneFile"), key), zone = zx_null();
  if (!py_absent(data)) {
    Value path =
        zx_char_code(name, 0) == '/' ? name : zx_join("/usr/share/zoneinfo/", key);
    zone = du_file_zone(data, path, local);
  } else {
    Value rules = zx_get(zx_get(ctx, "tz"), "tzstr");
    for (int i = 0; i < zx_length(name) && !py_absent(rules); i++) {
      int c = zx_char_code(name, i);
      if (c >= '0' && c <= '9') {
        zone = zxv_call1(rules, name);
        break;
      }
      if (c == '/') {
        break;
      }
    }
  }
  if (!implicit && !py_absent(zone)) {
    zxv_set(cache, name, zone);
  }
  return zone;
}
