/* The public parserinfo vocabulary doubles as the parser's token table. */
static const char *du_tables[] = {"WEEKDAYS", "MONTHS",  "HMS",    "AMPM",
                                  "JUMP",     "PERTAIN", "UTCZONE"};
static const char *du_names[] = {"weekday",     "month",   "hms",     "ampm",
                                 "jump",        "pertain", "utczone", "tzoffset",
                                 "convertyear", "validate"};
static const char *du_words[] = {
    "Mon Monday|Tue Tuesday|Wed Wednesday|Thu Thursday|Fri Friday|Sat Saturday|Sun "
    "Sunday",
    "Jan January|Feb February|Mar March|Apr April|May May|Jun June|Jul July|Aug "
    "August|Sep Sept September|Oct October|Nov November|Dec December",
    "h hour hours|m minute minutes|s second seconds",
    "am a|pm p",
    " |.|,|;|-|/|'|at|on|and|ad|m|t|of|st|nd|rd|th",
    "of",
    "UTC|GMT|Z|z"};

static int du_lower(int c) {
  return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int du_lookup(int table, const char *word, size_t len) {
  const char *p = du_words[table];
  int index = 0;
  while (*p) {
    size_t n = 0;
    int match = 1;
    while (*p && *p != '|' && (table >= 4 || *p != ' ')) {
      if (n >= len || du_lower(*p) != du_lower(word[n])) {
        match = 0;
      }
      n++;
      p++;
    }
    if (match && n == len) {
      return index;
    }
    if (*p == '|') {
      index++;
    }
    if (*p) {
      p++;
    }
  }
  return -1;
}

static int du_year(int year, int full) {
  if (full || year >= 100) {
    return year;
  }
  int now = calendar_field(date_today(zx_null(), zx_array()), "year", 0);
  int start = now - 50;
  return start + (year - start % 100 + 100) % 100;
}

static Value du_info_lookup(Value ctx, Value args) {
  int table = zx_number(zx_get(ctx, 0));
  Value info = zx_get(ctx, 1), kw;
  size_t n = py_split_args(args, &kw);
  Value arg = py_require_arg(args, n, 0, kw,
                             table == 9   ? "res"
                             : table == 8 ? "year"
                                          : "name");
  if (table == 8) {
    return zx(
        du_year(zx_number(arg),
                zx_truth(py_arg(args, n, 1, kw, "century_specified", zx_bool(0)))));
  }
  if (table == 9) {
    if (!py_absent(zx_get(arg, "year"))) {
      zx_set(arg, "year",
             du_year(calendar_field(arg, "year", 0),
                     zx_truth(zx_get(arg, "century_specified"))));
    }
    Value name = zx_get(arg, "tzname"), offset = zx_get(arg, "tzoffset");
    if ((zx_equal(offset, zx(0)) && !zx_truth(name)) || zx_equal(name, "Z") ||
        zx_equal(name, "z")) {
      zx_set(arg, "tzname", "UTC");
      zx_set(arg, "tzoffset", 0);
    } else if (zx_truth(name) && zx_truth(zxv_method1(info, "utczone", name))) {
      zx_set(arg, "tzoffset", 0);
    }
    return zx_bool(1);
  }
  if (table == 7) {
    if (zx_equal(arg, "utc") || zx_equal(arg, "gmt") || zx_equal(arg, "z")) {
      return zx(0);
    }
    Value result = zxv_method1(zx_get(info, "TZOFFSET"), "get", arg);
    return py_absent(result) ? zx_null() : result;
  }
  size_t len;
  char *word = py_cstr(arg, &len);
  int index = du_lookup(table, word, len);
  free(word);
  if (table >= 4) {
    return zx_bool(index >= 0);
  }
  return index < 0 ? zx_null() : zx(index + (table == 1));
}

static Value du_info_new(Value cls, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value info = zx_props("dayfirst", py_arg(args, n, 0, kw, "dayfirst", zx_bool(0)),
                        "yearfirst", py_arg(args, n, 1, kw, "yearfirst", zx_bool(0)),
                        "TZOFFSET", zx_get(cls, "TZOFFSET"));
  for (int i = 0; i < 7; i++) {
    zx_set(info, du_tables[i], zx_get(cls, du_tables[i]));
  }
  for (int i = 0; i < 10; i++) {
    zx_set(info, du_names[i], zxv_bind(du_info_lookup, zx_list(i, info)));
  }
  return info;
}

static Value du_info_class(void) {
  Value tables = zx_object(), cls = zxv_bind(du_info_new, tables);
  for (int i = 0; i < 7; i++) {
    Value groups = zxv_split(zxv_string(du_words[i]), zx("|"));
    if (i < 4) {
      for (int j = 0; j < zx_length(groups); j++) {
        zx_set(groups, j, py_tuple_from_array(zxv_split(zx_get(groups, j), zx(" "))));
      }
    }
    zx_set(tables, du_tables[i], groups);
    zx_set(cls, du_tables[i], groups);
  }
  Value map = zxv_new_map(zx_array());
  zx_set(tables, "TZOFFSET", map);
  zx_set(cls, "TZOFFSET", map);
  return cls;
}

static Value du_error_new(Value ctx, Value args) {
  Value name = zx_get(ctx, "kind");
  Value error = zx_props("kind", name, "$type", zx_get(ctx, "type"), "args",
                         py_tuple_from_array(py_to_array(args)), "message",
                         zx_length(args) ? zx_get(args, 0) : zx(""));
  zx_set(error, "add_note", zxv_bind(calendar_note, error));
  zx_set(error, "with_traceback", zxv_bind(calendar_traceback, error));
  zx_set(error, "__traceback__", zx_null());
  return error;
}

static Value du_error_type(const char *name, const char *base) {
  Value ctx = zx_props("kind", name), type = zxv_bind(du_error_new, ctx);
  zx_set(ctx, "type", type);
  zx_set(type, "kind", name);
  zx_set(type, "__name__", name);
  zx_set(type, "__module__", "dateutil.parser._parser");
  zx_set(type, "__base__",
         zx_get(zxv_import("ziran/python/exceptions.c", "types"), base));
  return type;
}
