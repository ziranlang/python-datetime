/* Use the same localized tokens for formatting and parsing. */
static const char *pendulum_name(int lang, int month, int short_form, int index) {
  static const char *const fr_month[] = {
      "",        "janvier", "février",   "mars",    "avril",    "mai",     "juin",
      "juillet", "août",    "septembre", "octobre", "novembre", "décembre"};
  static const char *const fr_short[] = {"",     "janv.", "févr.", "mars", "avr.",
                                         "mai",  "juin",  "juil.", "août", "sept.",
                                         "oct.", "nov.",  "déc."};
  static const char *const es_month[] = {
      "",      "enero",  "febrero",    "marzo",   "abril",     "mayo",     "junio",
      "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre"};
  static const char *const es_short[] = {"",    "ene", "feb", "mar", "abr",
                                         "may", "jun", "jul", "ago", "sept",
                                         "oct", "nov", "dic"};
  static const char *const fr_days[] = {"lundi",    "mardi",  "mercredi", "jeudi",
                                        "vendredi", "samedi", "dimanche"};
  static const char *const fr_abbr[] = {"lun.", "mar.", "mer.", "jeu.",
                                        "ven.", "sam.", "dim."};
  static const char *const es_days[] = {"lunes",   "martes", "miércoles", "jueves",
                                        "viernes", "sábado", "domingo"};
  static const char *const es_abbr[] = {"lun", "mar", "mié", "jue",
                                        "vie", "sáb", "dom"};
  if (month) {
    if (lang == 1) {
      return short_form ? fr_short[index] : fr_month[index];
    }
    if (lang == 2) {
      return short_form ? es_short[index] : es_month[index];
    }
    return short_form ? MONTHS_ABBR[index] : MONTHS[index];
  }
  if (lang == 1) {
    return short_form ? fr_abbr[index] : fr_days[index];
  }
  if (lang == 2) {
    return short_form ? es_abbr[index] : es_days[index];
  }
  return short_form ? WEEKDAYS_ABBR[index] : WEEKDAYS[index];
}

static Value pendulum_locale(Value mode, Value args) {
  if (zx_equal(mode, "get")) {
    return pendulum_language;
  }
  Value name = zx_get(args, 0);
  pd_language(name);
  if (zx_equal(mode, "set")) {
    pendulum_language = name;
    return zx_null();
  }
  return zx_props("_locale", name);
}

static int pendulum_token(const char *s) {
  int n = 1;
  while (n < 6 && s[n] == *s) {
    n++;
  }
  return n;
}

static Value pendulum_render(Value self, Value format, Value locale) {
  int lang = pd_language(locale), year = calendar_field(self, "year", 1900),
      month = calendar_field(self, "month", 1), day = calendar_field(self, "day", 1);
  int hour = calendar_field(self, "hour", 0),
      minute = calendar_field(self, "minute", 0),
      second = calendar_field(self, "second", 0),
      us = calendar_field(self, "microsecond", 0);
  size_t len;
  char *fmt = py_cstr(format, &len), *out = malloc(len * 32 + 1), *dst = out;
  for (const char *p = fmt; *p;) {
    if (*p == '[') {
      p++;
      while (*p && *p != ']') {
        *dst++ = *p++;
      }
      if (*p) {
        p++;
      }
      continue;
    }
    int n = pendulum_token(p), v = 0;
    char token = *p;
    p += n;
    if ((token == 'M' || token == 'd') && n >= 3) {
      dst += sprintf(
          dst, "%s",
          pendulum_name(lang, token == 'M', n == 3,
                        token == 'M' ? month : ziran_weekday_of(year, month, day)));
      continue;
    }
    if (token == 'S') {
      char fraction[12];
      sprintf(fraction, "%06d", us);
      memcpy(dst, fraction, n);
      dst += n;
      continue;
    }
    if (token == 'Z') {
      Value off = get_zone_info(zx_list(self, "utcoffset"), zx_null());
      if (!py_absent(off)) {
        format_offset(dst, off, n == 1);
        dst += strlen(dst);
      }
      continue;
    }
    if (token == 'z') {
      Value name = n == 1 ? zx_get(self, "timezone_name")
                          : get_zone_info(zx_list(self, "tzname"), zx_null());
      if (!py_absent(name)) {
        char *text = py_cstr(name, NULL);
        size_t size = strlen(text);
        if (size > 31) {
          free(text);
          free(fmt);
          free(out);
          py_throw("ValueError", "timezone name too long");
        }
        memcpy(dst, text, size);
        dst += size;
        free(text);
      }
      continue;
    }
    if (token == 'A' || token == 'a') {
      dst += sprintf(dst, "%s",
                     token == 'A' ? (hour >= 12 ? "PM" : "AM")
                                  : (hour >= 12 ? "pm" : "am"));
      continue;
    }
    switch (token) {
    case 'Y':
      v = n == 2 ? year % 100 : year;
      break;
    case 'M':
      v = month;
      break;
    case 'D':
      v = n >= 3 ? ziran_days_before_month(year, month) + day : day;
      break;
    case 'd':
      v = ziran_weekday_of(year, month, day);
      break;
    case 'Q':
      v = (month - 1) / 3 + 1;
      break;
    case 'H':
      v = hour;
      break;
    case 'h':
      v = (hour + 11) % 12 + 1;
      break;
    case 'm':
      v = minute;
      break;
    case 's':
      v = second;
      break;
    default:
      memset(dst, token, n);
      dst += n;
      continue;
    }
    dst += sprintf(dst, "%0*d", n, v);
  }
  *dst = 0;
  Value result = zxv_string(out);
  free(out);
  free(fmt);
  return result;
}

static Value pendulum_format(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int i = py_absent(self);
  if (i) {
    self = py_require_arg(args, n, 0, kw, "dt");
  }
  return pendulum_render(self, py_require_arg(args, n, i, kw, "fmt"),
                         py_arg(args, n, i + 1, kw, "locale", zx_null()));
}

static Value pendulum_string(Value ctx, Value args) {
  Value self = zx_get(ctx, 0), fmt = zx_get(ctx, 1);
  if (zx_equal(fmt, "iso") || zx_equal(fmt, "rfc3339")) {
    Value text = dt_isoformat(self, zx_array());
    if (zx_equal(fmt, "iso") && zx_equal(zx_get(self, "timezone_name"), "UTC")) {
      return zx_join(zxv_units(text, 0, zxv_length(text) - 6), "Z");
    }
    return text;
  }
  return pendulum_render(self, fmt, zx_get(ctx, 2));
}

static void pendulum_strings(Value obj) {
  static const char *const names[] = {"to_formatted_date_string",
                                      "to_day_datetime_string",
                                      "to_cookie_string",
                                      "to_atom_string",
                                      "to_iso8601_string",
                                      "to_rfc3339_string",
                                      "to_rfc822_string",
                                      "to_rfc850_string",
                                      "to_rfc1036_string",
                                      "to_rfc1123_string",
                                      "to_rfc2822_string",
                                      "to_rss_string",
                                      "to_w3c_string"};
  static const char *const formats[] = {"MMM DD, YYYY",
                                        "ddd, MMM D, YYYY h:mm A",
                                        "dddd, DD-MMM-YYYY HH:mm:ss zz",
                                        "YYYY-MM-DDTHH:mm:ssZ",
                                        "iso",
                                        "rfc3339",
                                        "ddd, DD MMM YY HH:mm:ss ZZ",
                                        "dddd, DD-MMM-YY HH:mm:ss zz",
                                        "ddd, DD MMM YY HH:mm:ss ZZ",
                                        "ddd, DD MMM YYYY HH:mm:ss ZZ",
                                        "ddd, DD MMM YYYY HH:mm:ss ZZ",
                                        "ddd, DD MMM YYYY HH:mm:ss ZZ",
                                        "YYYY-MM-DDTHH:mm:ssZ"};
  int count = zx_truth(zx_get(obj, "_dt")) ? 13 : 1;
  for (int i = 0; i < count; i++) {
    zx_set(obj, names[i],
           zxv_bind(pendulum_string, zx_list(obj, zxv_string(formats[i]),
                                             i < 3 ? zx("en") : zx_null())));
  }
}

static int pendulum_digits(const char **input, int limit, int minimum) {
  const char *s = *input;
  int value = 0, i = 0;
  while (i < limit && s[i] >= '0' && s[i] <= '9') {
    value = value * 10 + s[i++] - '0';
  }
  *input += i;
  return i < minimum ? -1 : value;
}

static Value pendulum_read_format(Value utc, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  int parts = py_absent(utc);
  Value zone = parts ? zx_null() : pendulum_zone(py_arg(args, n, 2, kw, "tz", utc));
  Value now = parts ? py_require_arg(args, n, 2, kw, "now") : pendulum_current(zone);
  int lang = pd_language(py_arg(args, n, 3, kw, "locale", zx_null()));
  char *text = py_cstr(py_require_arg(args, n, 0, kw, parts ? "time" : "string"), NULL);
  char *fmt = py_cstr(py_require_arg(args, n, 1, kw, "fmt"), NULL);
  const char *s = text, *p = fmt;
  int year = -1, month = -1, day = -1, hour = 0, minute = 0, second = 0, us = 0,
      pm = -1, offset = 0, has_offset = 0;
  while (*p) {
    if (*p == '[') {
      p++;
      while (*p && *p != ']') {
        if (*p++ != *s++) {
          goto invalid;
        }
      }
      if (*p) {
        p++;
      }
      continue;
    }
    int width = pendulum_token(p);
    char token = *p;
    if (!strchr("YMDHhmsSAaZ", token)) {
      if (*s++ != *p++) {
        goto invalid;
      }
      continue;
    }
    p += width;
    if (token == 'M' && width >= 3) {
      int i = 1;
      for (; i <= 12; i++) {
        const char *name = pendulum_name(lang, 1, width == 3, i);
        if (!strncmp(name, s, strlen(name))) {
          month = i;
          s += strlen(name);
          break;
        }
      }
      if (i > 12) {
        goto invalid;
      }
      continue;
    }
    if (token == 'A' || token == 'a') {
      if (!strncmp(s, "AM", 2) || !strncmp(s, "am", 2)) {
        pm = 0;
      } else if (!strncmp(s, "PM", 2) || !strncmp(s, "pm", 2)) {
        pm = 1;
      } else {
        goto invalid;
      }
      s += 2;
      continue;
    }
    if (token == 'Z') {
      has_offset = 1;
      if (*s == 'Z') {
        s++;
        offset = 0;
        continue;
      }
      if (*s != '+' && *s != '-') {
        goto invalid;
      }
      int sign = *s++ == '+' ? 1 : -1, h = pendulum_digits(&s, 2, 2);
      if (*s == ':') {
        s++;
      }
      int m = pendulum_digits(&s, 2, 2);
      if (h < 0 || h > 23 || m < 0 || m > 59) {
        goto invalid;
      }
      offset = sign * (h * 3600 + m * 60);
      continue;
    }
    int value = pendulum_digits(&s,
                                token == 'S' ? width
                                : width == 1 ? 2
                                             : width,
                                width);
    if (value < 0) {
      goto invalid;
    }
    switch (token) {
    case 'Y':
      year = width == 2 ? value + (value <= 68 ? 2000 : 1900) : value;
      break;
    case 'M':
      month = value;
      break;
    case 'D':
      day = value;
      break;
    case 'h':
      if (value > 12) {
        goto invalid;
      }
      hour = value;
      break;
    case 'H':
      hour = value;
      break;
    case 'm':
      minute = value;
      break;
    case 's':
      second = value;
      break;
    case 'S':
      us = value;
      while (width++ < 6) {
        us *= 10;
      }
      break;
    }
  }
  if (*s) {
    goto invalid;
  }
  free(text);
  free(fmt);
  if (day < 0) {
    day = year >= 0 || month >= 0 ? 1 : calendar_field(now, "day", 1);
  }
  if (month < 0) {
    month = year >= 0 ? 1 : calendar_field(now, "month", 1);
  }
  if (year < 0) {
    year = calendar_field(now, "year", 1);
  }
  if (pm >= 0) {
    hour = hour % 12 + 12 * pm;
  }
  if (has_offset) {
    zone = pz_make(zx("timezone"), zx_list(offset));
  }
  if (parts) {
    return zx_props("year", year, "month", month, "day", day, "hour", hour, "minute",
                    minute, "second", second, "microsecond", us, "tz", zone);
  }
  return pendulum_wrap(with_fold(
      make_datetime(year, month, day, hour, minute, second, us, zone), zx(1)));
invalid:
  free(text);
  free(fmt);
  py_throw("ValueError", "String does not match format");
  return zx_null();
}

static Value pendulum_formatter(Value ctx, Value args) {
  return zx_props("format", zxv_bind(pendulum_format, zx_null()), "parse",
                  zxv_bind(pendulum_read_format, zx_null()));
}

static void pendulum_format_install(Value module) {
  pendulum_language = zx("en");
  zx_set(module, "Formatter", zxv_bind(pendulum_formatter, zx_null()));
  zx_set(module, "from_format", zxv_bind(pendulum_read_format, zx_get(module, "UTC")));
  zx_set(module, "locale", zxv_bind(pendulum_locale, zx("load")));
  zx_set(module, "get_locale", zxv_bind(pendulum_locale, zx("get")));
  zx_set(module, "set_locale", zxv_bind(pendulum_locale, zx("set")));
}
