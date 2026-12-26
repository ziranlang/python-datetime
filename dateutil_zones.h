#include "dateutil_zones_file.h"
#include "dateutil_zones_ical.h"
#include "dateutil_zones_rules.h"

static Value du_enfold(Value ctx, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value dt = py_require_arg(args, n, 0, kw, "dt"),
        fold = py_arg(args, n, 1, kw, "fold", zx(1));
  return with_fold(dt_replace(dt, zx_array()), fold);
}

/* Round-trip through UTC so non-dateutil tzinfo implementations work too. */
static Value du_wall_check(Value op, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value dt = py_require_arg(args, n, 0, kw, "dt"),
        zone = py_arg(args, n, 1, kw, "tz", zx_null());
  int resolve = zx_equal(op, "resolve_imaginary");
  if (py_absent(zone)) {
    zone = zx_get(dt, "tzinfo");
  }
  if (py_absent(zone)) {
    if (resolve) {
      return dt;
    }
    py_throw("ValueError", "Datetime is naive and no time zone provided.");
  }
  long long wall = dt_to_epoch_us(dt);
  Value a = epoch_us_to_dt(wall, zone);
  if (zx_equal(op, "datetime_ambiguous")) {
    if (!py_absent(zx_get(zone, "is_ambiguous"))) {
      return zxv_method1(zone, "is_ambiguous", dt);
    }
    Value b = with_fold(epoch_us_to_dt(wall, zone), zx(1));
    Value da = zxv_method1(zone, "dst", a), db = zxv_method1(zone, "dst", b);
    int different = py_absent(da) || py_absent(db) ? py_absent(da) != py_absent(db)
                                                   : td_total_us(da) != td_total_us(db);
    return zx_bool(different || td_total_us(zxv_method1(zone, "utcoffset", a)) !=
                                    td_total_us(zxv_method1(zone, "utcoffset", b)));
  }
  long long utc = wall - td_total_us(zxv_method1(zone, "utcoffset", a));
  Value back = zxv_method1(zone, "fromutc", epoch_us_to_dt(utc, zone));
  int exists = dt_to_epoch_us(back) == wall;
  if (!resolve) {
    return zx_bool(exists);
  }
  if (exists) {
    return dt;
  }
  Value before = epoch_us_to_dt(wall - 86400000000LL, zone),
        after = epoch_us_to_dt(wall + 86400000000LL, zone);
  return epoch_us_to_dt(wall + td_total_us(zxv_method1(zone, "utcoffset", after)) -
                            td_total_us(zxv_method1(zone, "utcoffset", before)),
                        zone);
}

static Value du_warning(Value ctx, Value args) {
  Value type = zx_get(ctx, "DeprecatedTzFormatWarning");
  Value self = zxv_invoke_values(zx_get(type, "__base__"), args);
  zx_set(self, "$type", type);
  zx_set(self, "kind", zx_get(type, "__name__"));
  zx_set(self, "add_note", zxv_bind(calendar_note, self));
  zx_set(self, "with_traceback", zxv_bind(calendar_traceback, self));
  return self;
}

/* The pinned distribution ships no dateutil-zoneinfo.tar.gz. The separate
 * package database is therefore empty even when system TZif files exist. */
static Value du_db_get(Value db, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value key = py_require_arg(args, n, 0, kw, "name");
  Value result = zxv_method1(zx_get(db, "zones"), "get", key);
  return py_absent(result) ? py_arg(args, n, 1, kw, "default", zx_null()) : result;
}

static Value du_db_new(void) {
  Value db = zx_props("zones", zxv_new_map(zx_array()), "metadata", zx_null());
  zx_set(db, "get", zxv_bind(du_db_get, db));
  return db;
}

static Value du_db_instance(Value state, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (zx_truth(py_arg(args, n, 0, kw, "new_instance", zx_bool(0)))) {
    zx_set(state, "db", du_db_new());
  }
  return zx_get(state, "db");
}

static void du_zones(Value tz, Value zoneinfo) {
  du_ical_install(tz);
  du_rules_install(tz);
  Value lookup = zx_props("tz", tz, "cache", zx_object());
  zx_set(tz, "gettz", zxv_bind(du_zone_lookup, lookup));
  zx_set(tz, "tzfile", zxv_bind(du_tzfile, tz));
  zx_set(tz, "tzlocal",
         zxv_bind(du_zone_lookup, zx_props("tz", tz, "local", zx_bool(1))));
  zx_set(tz, "tzwin", zx_null());
  zx_set(tz, "tzwinlocal", zx_null());
  zx_set(tz, "enfold", zxv_bind(du_enfold, tz));
  const char *checks[] = {"datetime_exists", "datetime_ambiguous", "resolve_imaginary"};
  for (int i = 0; i < 3; i++) {
    zx_set(tz, checks[i], zxv_bind(du_wall_check, zx(checks[i])));
  }
  Value warning = zxv_bind(du_warning, tz);
  zx_set(warning, "__name__", "DeprecatedTzFormatWarning");
  zx_set(warning, "kind", "DeprecatedTzFormatWarning");
  zx_set(warning, "__module__", "dateutil.tz");
  zx_set(warning, "__base__",
         zx_get(zxv_import("ziran/python/exceptions.c", "types"), "Warning"));
  zx_set(tz, "DeprecatedTzFormatWarning", warning);
  Value legacy = du_db_new();
  zx_set(zoneinfo, "get_zonefile_instance",
         zxv_bind(du_db_instance, zx_props("db", du_db_new())));
  zx_set(zoneinfo, "gettz", zx_get(legacy, "get"));
  zx_set(zoneinfo, "gettz_db_metadata",
         zxv_bind(calendar_constant, zx_get(legacy, "metadata")));
}
