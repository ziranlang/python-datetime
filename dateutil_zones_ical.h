/* python-dateutil 2.9.0 tzical (Apache-2.0/BSD-3-Clause) semantics.
 * Keep expansion and exclusions in the shared dateutil/time recurrence engine.
 * VTIMEZONE onsets are local wall times, including when UNTIL ends in Z. */
#include "../python/py_case.h"

static Value ical_component(Value zone, long long wall, int fold) {
  Value comps = zx_get(zone, "_comps"), best = zx_get(comps, 0);
  if (zx_length(comps) == 1) {
    return best;
  }
  /* Offset, DST and name queries usually share the same wall time. Onsets
   * have second precision, so cache exact integral seconds even near year 9999. */
  Value cache = zx_get(zone, "_cache");
  long long second = floor_div(wall, 1000000LL);
  for (int i = 0; i < zx_length(cache); i++) {
    Value item = zx_get(cache, i);
    if (zx_number(zx_get(item, 0)) == second && zx_number(zx_get(item, 1)) == fold) {
      return zx_get(item, 2);
    }
  }
  int found = 0;
  long long latest = 0;
  for (int i = 0; i < zx_length(comps); i++) {
    Value comp = zx_get(comps, i);
    if (!found && zx_truth(zx_get(best, "daylight")) &&
        !zx_truth(zx_get(comp, "daylight"))) {
      best = comp;
    }
    long long change = td_total_us(zx_get(comp, "change"));
    Value bound = epoch_us_to_dt(wall - (fold && change < 0 ? change : 0), zx_null());
    Value onset = zxv_method2(zx_get(comp, "rules"), "before", bound, zx_bool(1));
    if (!py_absent(onset) && (!found || dt_to_epoch_us(onset) > latest)) {
      latest = dt_to_epoch_us(onset);
      best = comp;
      found = 1;
    }
  }
  if (zx_length(cache) == 10) {
    py_list_shift(cache);
  }
  zxv_append(cache, zx_list(zx((double)second), fold, best));
  return best;
}

static int ical_ambiguous(Value zone, long long wall) {
  Value first = ical_component(zone, wall, 0), second = ical_component(zone, wall, 1);
  return td_total_us(zx_get(first, "offset")) != td_total_us(zx_get(second, "offset"));
}

static Value ical_zone_method(Value ctx, Value args) {
  Value kw, zone = zx_get(ctx, 0), method = zx_get(ctx, 1);
  size_t n = py_split_args(args, &kw);
  Value dt = py_require_arg(args, n, 0, kw, "dt"), comps = zx_get(zone, "_comps");
  int convert = zx_equal(method, "fromutc");
  if (convert) {
    if (!zx_truth(zx_get(dt, "_dt"))) {
      py_throw("TypeError", "fromutc() requires a datetime argument");
    }
    if (!zx_equal(zx_get(dt, "tzinfo"), zone)) {
      py_throw("ValueError", "dt.tzinfo is not self");
    }
  }
  if (py_absent(dt)) {
    if (zx_equal(method, "utcoffset")) {
      return zx_null();
    }
    if (zx_length(comps) > 1) {
      py_throw("AttributeError", "'NoneType' object has no attribute 'replace'");
    }
  }
  long long wall = py_absent(dt) ? 0 : dt_to_epoch_us(dt);
  if (zx_equal(method, "is_ambiguous")) {
    return zx_bool(ical_ambiguous(zone, wall));
  }
  Value comp = ical_component(zone, wall, calendar_field(dt, "fold", 0));
  if (convert) {
    /* dateutil first shifts to standard time and resolves DST with fold=1. */
    long long standard =
        td_total_us(zx_get(comp, "offset")) - td_total_us(zx_get(comp, "dst"));
    wall += standard;
    long long dst = td_total_us(zx_get(ical_component(zone, wall, 1), "dst"));
    Value local = epoch_us_to_dt(wall + dst, zone);
    zx_set(local, "fold", !dst && ical_ambiguous(zone, wall));
    return local;
  }
  return zx_get(comp, zx_equal(method, "utcoffset") ? "offset"
                      : zx_equal(method, "dst")     ? "dst"
                                                    : "name");
}

static Value ical_zone(Value id, Value comps) {
  Value obj = zx_props("_tzid", id, "_comps", comps, "_cache", zx_array());
  const char *methods[] = {"utcoffset", "tzname", "dst", "is_ambiguous", "fromutc"};
  for (int i = 0; i < 5; i++) {
    zx_set(obj, methods[i], zxv_bind(ical_zone_method, zx_list(obj, methods[i])));
  }
  Value repr = zxv_bind(calendar_constant, zx_join("<tzicalvtz '", id, "'>"));
  zx_set(obj, "__repr__", repr);
  zx_set(obj, "__str__", repr);
  return obj;
}

static int ical_offset(Value s) {
  s = py_strip(s);
  if (!zx_length(s)) {
    py_throw("ValueError", "empty offset");
  }
  int c = zxv_char_code(s, 0), sign = c == '-' ? -1 : 1;
  if (c == '-' || c == '+') {
    s = zxv_units(s, 1, zx_length(s) - 1);
  }
  if (zx_length(s) != 4 && zx_length(s) != 6) {
    py_throw_val("ValueError", zx_join("invalid offset: ", s));
  }
  int seconds = 0;
  for (int i = 0; i < zx_length(s); i += 2) {
    int a = zxv_char_code(s, i) - '0', b = zxv_char_code(s, i + 1) - '0';
    if (a < 0 || a > 9 || b < 0 || b > 9) {
      py_throw_val("ValueError", zx_join("invalid literal for int() with base 10: '",
                                         zxv_units(s, i, 2), "'"));
    }
    seconds += (10 * a + b) * (i == 0 ? 3600 : i == 2 ? 60 : 1);
  }
  return sign * seconds;
}

static Value ical_lines(Value text) {
  if (!zx_length(text)) {
    py_throw("ValueError", "empty string");
  }
  Value lines = py_split(py_replace(text, zx("\r"), zx("\n")), zx("\n")),
        out = zx_array();
  for (int i = 0; i < zx_length(lines); i++) {
    Value line = zx_get(lines, i);
    int end = zx_length(line);
    while (end && py_space_unit(zxv_char_code(line, end - 1))) {
      end--;
    }
    if (!end) {
      continue;
    }
    int last = zx_length(out) - 1;
    if (last >= 0 && zxv_char_code(line, 0) == ' ') {
      zx_set(out, last, zx_join(zx_get(out, last), zxv_units(line, 1, end - 1)));
    } else {
      zxv_append(out, zxv_units(line, 0, end));
    }
  }
  return out;
}

static int ical_index(Value zones, Value id) {
  for (int i = 0; i < zx_length(zones); i++) {
    if (zx_equal(zx_get(zx_get(zones, i), "_tzid"), id)) {
      return i;
    }
  }
  return zx_length(zones);
}

static Value ical_parse(Value text) {
  Value lines = ical_lines(text), zones = zx_array(), comps = zx_array(),
        id = zx_null(), kind = zx_null();
  Value rules = zx_array(), name = zx_null(), from = zx_null(), to = zx_null();
  int inside = 0, started = 0;
  for (int i = 0; i < zx_length(lines); i++) {
    Value line = zx_get(lines, i);
    int colon = zxv_find(line, zx(":"), 0);
    if (colon < 0) {
      py_throw("ValueError", "not enough values to unpack (expected 2, got 1)");
    }
    Value parts = py_split(zxv_units(line, 0, colon), zx(";")),
          key = py_upper(zx_get(parts, 0)),
          value = zxv_units(line, colon + 1, zx_length(line) - colon - 1);
    if (!inside) {
      if (zx_equal(key, "BEGIN") && zx_equal(value, "VTIMEZONE")) {
        inside = 1;
        comps = zx_array();
        id = zx_null();
      }
    } else if (zx_equal(key, "BEGIN")) {
      if (!zx_equal(value, "STANDARD") && !zx_equal(value, "DAYLIGHT")) {
        py_throw_val("ValueError", zx_join("unknown component: ", value));
      }
      kind = value;
      started = 0;
      rules = zx_array();
      name = from = to = zx_null();
    } else if (zx_equal(key, "END")) {
      if (zx_equal(value, "VTIMEZONE")) {
        if (!py_absent(kind)) {
          py_throw_val("ValueError", zx_join("component not closed: ", kind));
        }
        if (!zx_truth(id)) {
          py_throw("ValueError", "mandatory TZID not found");
        }
        if (!zx_length(comps)) {
          py_throw("ValueError", "at least one component is needed");
        }
        zx_set(zones, ical_index(zones, id), ical_zone(id, comps));
        inside = 0;
      } else if (zx_equal(value, kind)) {
        if (!started) {
          py_throw("ValueError", "mandatory DTSTART not found");
        }
        if (py_absent(from) || py_absent(to)) {
          py_throw("ValueError", "mandatory TZOFFSETFROM not found");
        }
        Value options = zx_props("compatible", zx_bool(1), "ignoretz", zx_bool(1),
                                 "cache", zx_bool(1));
        Value set = rr_parse(zx_null(), zx_list(py_join(zx("\n"), rules),
                                                zx_props("$keywords", options)));
        int daylight = zx_equal(kind, "DAYLIGHT");
        Value change = make_timedelta_us((zx_number(to) - zx_number(from)) * 1000000LL);
        zxv_append(comps, zx_props("rules", set, "name", name, "offset",
                                   make_timedelta_us(zx_number(to) * 1000000LL),
                                   "daylight", zx_bool(daylight), "change", change,
                                   "dst", daylight ? change : make_timedelta_us(0)));
        kind = zx_null();
      } else {
        py_throw_val("ValueError", zx_join("invalid component end: ", value));
      }
    } else if (zx_equal(key, "COMMENT")) {
      continue;
    } else if (py_absent(kind) &&
               (zx_equal(key, "TZURL") || zx_equal(key, "LAST-MODIFIED"))) {
      continue;
    } else if (!py_absent(kind) && zx_equal(key, "DTSTART")) {
      for (int p = 1; p < zx_length(parts); p++) {
        if (!zx_equal(zx_get(parts, p), "VALUE=DATE-TIME")) {
          py_throw_val("ValueError", zx_join("Unsupported DTSTART param in VTIMEZONE: ",
                                             zx_get(parts, p)));
        }
      }
      started = 1;
      zxv_append(rules, zx_join(key, ":", value));
    } else if (!py_absent(kind) &&
               (zx_equal(key, "RRULE") || zx_equal(key, "RDATE") ||
                zx_equal(key, "EXRULE") || zx_equal(key, "EXDATE"))) {
      zxv_append(rules, zx_join(key, ":", value));
    } else {
      if (zx_length(parts) > 1) {
        py_throw_val("ValueError",
                     zx_join("unsupported ", key, " parm: ", zx_get(parts, 1),
                             zx_equal(key, "TZOFFSETFROM") ? " " : ""));
      }
      if (py_absent(kind) && zx_equal(key, "TZID")) {
        id = value;
      } else if (!py_absent(kind) && zx_equal(key, "TZNAME")) {
        name = value;
      } else if (!py_absent(kind) && zx_equal(key, "TZOFFSETFROM")) {
        from = zx(ical_offset(value));
      } else if (!py_absent(kind) && zx_equal(key, "TZOFFSETTO")) {
        to = zx(ical_offset(value));
      } else {
        py_throw_val("ValueError", zx_join("unsupported property: ", key));
      }
    }
  }
  return zones;
}

static Value ical_keys(Value zones, Value args) {
  Value keys = zx_array();
  for (int i = 0; i < zx_length(zones); i++) {
    zxv_append(keys, zx_get(zx_get(zones, i), "_tzid"));
  }
  return keys;
}

static Value ical_get(Value zones, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value id = py_arg(args, n, 0, kw, "tzid", zx_null());
  if (py_absent(id)) {
    if (!zx_length(zones)) {
      py_throw("ValueError", "no timezones defined");
    }
    if (zx_length(zones) > 1) {
      py_throw("ValueError", "more than one timezone available");
    }
    return zx_get(zones, 0);
  }
  int index = ical_index(zones, id);
  return index < zx_length(zones) ? zx_get(zones, index) : zx_null();
}

static Value ical_create(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value src = py_require_arg(args, n, 0, kw, "fileobj");
  int path = zxv_is_string(src);
  Value file =
      path ? zxv_call1(zxv_import("ziran/python/builtin_io.c", "open"), src) : src;
  Value text = zxv_method0(file, "read");
  if (path) {
    zxv_method0(file, "close");
  }
  Value zones = ical_parse(text), label = path ? src : zx_get(file, "name");
  if (py_absent(label)) {
    label = zxv_to_string(file);
  }
  Value repr = zxv_bind(calendar_constant, zx_join("tzical('", label, "')"));
  return zx_props("keys", zxv_bind(ical_keys, zones), "get", zxv_bind(ical_get, zones),
                  "__repr__", repr, "__str__", repr);
}

static void du_ical_install(Value tz) {
  zx_set(tz, "tzical", zxv_bind(ical_create, zx_null()));
}
