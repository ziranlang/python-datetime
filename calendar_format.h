/* Keep locale selection per calendar, without changing process-wide LC_TIME. */
static Value cal_names(int months, int short_name, int spanish) {
  static const char *const english[] = {
      "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",   "Saturday", "Sunday",
      "",       "January", "February",  "March",    "April",    "May",      "June",
      "July",   "August",  "September", "October",  "November", "December"};
  static const char *const espanol[] = {
      "lunes", "martes", "miércoles",  "jueves",  "viernes",   "sábado",   "domingo",
      "",      "enero",  "febrero",    "marzo",   "abril",     "mayo",     "junio",
      "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre"};
  Value names = zxv_array();
  for (int i = 0; i < (months ? 13 : 7); i++) {
    int j = i + (months ? 7 : 0);
    const char *s = spanish ? espanol[j] : english[j];
    Value text = py_str_n(s, strlen(s));
    if (short_name && zx_length(text) > 3) {
      text = zxv_units(text, 0, 3);
    }
    zx_set(names, i, text);
  }
  return names;
}

static Value cal_repeat(const char *s, int count) {
  if (count > 1000000) {
    py_throw("OverflowError", "calendar field too large");
  }
  return zxv_repeat(zxv_string(s), count);
}

static Value centered(Value s, int width) {
  if (width <= 0) {
    return s;
  }
  int diff = width - (int)zx_length(s);
  if (diff <= 0) {
    return s;
  }
  int left = diff / 2 + (diff & width & 1);
  return zx_join(cal_repeat(" ", left), s, cal_repeat(" ", diff - left));
}

static Value cal_line(Value text, int lines) {
  int n = zx_length(text);
  while (n > 0 && zxv_char_code(text, n - 1) == 32) {
    n--;
  }
  return zx_join(zxv_units(text, 0, n), cal_repeat("\n", lines));
}

static Value day_cell(Value cal, int day, int wd, int width) {
  Value s = day ? py_digits(day) : zx("");
  if (zx_truth(zx_get(cal, "$html"))) {
    Value css =
        day ? zx_get(zx_get(cal, "cssclasses"), wd) : zx_get(cal, "cssclass_noday");
    return zx_join("<td class=\"", css, "\">", day ? s : zx("&nbsp;"), "</td>");
  }
  if (day > 0 && day < 10) {
    s = zx_join(" ", s);
  }
  return centered(s, width);
}

static Value weekday_cell(Value cal, int wd, int width) {
  if (wd < 0) {
    wd += 7;
  }
  if (wd < 0 || wd > 6) {
    py_throw("IndexError", "weekday out of range");
  }
  Value short_name = zx_get(zx_get(cal, "$abbr"), wd);
  if (zx_truth(zx_get(cal, "$html"))) {
    return zx_join("<th class=\"", zx_get(zx_get(cal, "cssclasses_weekday_head"), wd),
                   "\">", short_name, "</th>");
  }
  if (width >= 9) {
    return centered(zx_get(zx_get(cal, "$days"), wd), width);
  }
  /* TextCalendar centers the Python slice name[:width]. */
  int length = (int)zx_length(short_name);
  int end = width < 0 ? length + width : width;
  return centered(zxv_units(short_name, 0,
                            end < 0        ? 0
                            : end > length ? length
                                           : end),
                  width);
}

static Value week_line(Value cal, Value week, int width) {
  int html = zx_truth(zx_get(cal, "$html")), header = py_absent(week);
  Value pieces = zxv_array();
  for (int i = 0; i < (header ? 7 : zx_length(week)); i++) {
    if (header) {
      zx_set(pieces, i, weekday_cell(cal, (week_base(cal) + i) % 7, width));
    } else {
      Value pair = zx_get(week, i);
      zx_set(pieces, i,
             day_cell(cal, integer_arg(pair, 0), integer_arg(pair, 1), width));
    }
  }
  Value text = zxv_join_items(pieces, zx(html ? "" : " "));
  return html ? zx_join("<tr>", text, "</tr>") : text;
}

static Value month_heading(Value cal, int y, int m, int width, int withyear) {
  if (m < 1 || m > 12) {
    zxv_throw(calendar_type_error(0, zx(m)));
  }
  Value name = zx_get(zx_get(cal, "$months"), m);
  if (withyear) {
    name = zx_join(name, " ", py_digits(y));
  }
  if (zx_truth(zx_get(cal, "$html"))) {
    return zx_join("<tr><th colspan=\"7\" class=\"", zx_get(cal, "cssclass_month_head"),
                   "\">", name, "</th></tr>");
  }
  return centered(name, width);
}

static Value table_start(Value css) {
  return zx_join("<table border=\"0\" cellpadding=\"0\" cellspacing=\"0\" class=\"",
                 css, "\">\n");
}

static Value format_month(Value cal, int y, int m, int width, int lines, int withyear) {
  int html = zx_truth(zx_get(cal, "$html"));
  Value grid = month_grid(y, m, week_base(cal), PAIRS, 0);
  Value parts = zxv_array();
  if (html) {
    zxv_append(parts, table_start(zx_get(cal, "cssclass_month")));
  }
  zxv_append(parts, cal_line(month_heading(cal, y, m, width * 7 + 6, withyear), lines));
  zxv_append(parts, cal_line(week_line(cal, zxv_null(), width), lines));
  for (int i = 0; i < zx_length(grid); i++) {
    zxv_append(parts, cal_line(week_line(cal, zx_get(grid, i), width), lines));
  }
  if (html) {
    zxv_append(parts, zx("</table>\n"));
  }
  return zxv_join_items(parts, zx(""));
}

static Value text_year(Value cal, int y, int width, int lines, int gap, int cols) {
  if (!cols) {
    py_throw("ValueError", "range() arg 3 must not be zero");
  }
  int span = width * 7 + 6;
  double total = (double)span * cols + (double)gap * (cols - 1.0);
  if (total > 1000000) {
    py_throw("OverflowError", "year too wide");
  }
  Value parts =
      zx_list(cal_line(centered(py_digits(y), total > 0 ? (int)total : 0), lines));
  Value header = week_line(cal, zxv_null(), width), spacing = cal_repeat(" ", gap);
  for (int start = 1; cols > 0 && start <= 12; start += cols) {
    Value grids = zxv_array();
    int height = 0;
    for (int m = start; m < start + cols && m <= 12; m++) {
      Value grid = month_grid(y, m, week_base(cal), PAIRS, 0);
      if (zx_length(grid) > height) {
        height = zx_length(grid);
      }
      zxv_append(grids, grid);
    }
    zxv_append(parts, cal_repeat("\n", lines));
    for (int r = -2; r < height; r++) {
      Value cells = zxv_array();
      for (int i = 0; i < zx_length(grids); i++) {
        Value grid = zx_get(grids, i), cell = zx("");
        if (r == -2) {
          cell = month_heading(cal, y, start + i, span, 0);
        } else if (r == -1) {
          cell = header;
        } else if (r < zx_length(grid)) {
          cell = week_line(cal, zx_get(grid, r), width);
        }
        zxv_append(cells, centered(cell, span));
      }
      zxv_append(parts, cal_line(zxv_join_items(cells, spacing), lines));
    }
  }
  return zxv_join_items(parts, zx(""));
}

static Value html_year(Value cal, int y, int cols) {
  if (cols < 1) {
    cols = 1;
  }
  Value parts = zx_list(table_start(zx_get(cal, "cssclass_year")),
                        zx_join("<tr><th colspan=\"", py_digits(cols), "\" class=\"",
                                zx_get(cal, "cssclass_year_head"), "\">", py_digits(y),
                                "</th></tr>"));
  for (int m = 1; m <= 12; m++) {
    if ((m - 1) % cols == 0) {
      zxv_append(parts, zx("<tr>"));
    }
    zxv_append(parts, zx_join("<td>", format_month(cal, y, m, 2, 1, 0), "</td>"));
    if (m % cols == 0 || m == 12) {
      zxv_append(parts, zx("</tr>"));
    }
  }
  zxv_append(parts, zx("</table>"));
  return zxv_join_items(parts, zx(""));
}

static Value html_page(Value year, int y, Value args) {
  Value css = cal_option(args, 2, "css", zx("calendar.css")),
        enc = cal_option(args, 3, "encoding", zxv_null());
  if (py_absent(enc)) {
    enc = zx("utf-8");
  }
  Value link = py_absent(css)
                   ? zx("")
                   : zx_join("<link rel=\"stylesheet\" type=\"text/css\" href=\"", css,
                             "\" />\n");
  Value doc = zx_join(
      "<?xml version=\"1.0\" encoding=\"", enc,
      "\"?>\n<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.0 Strict//EN\" "
      "\"http://www.w3.org/TR/xhtml1/DTD/xhtml1-strict.dtd\">\n<html>\n<head>\n<meta "
      "http-equiv=\"Content-Type\" content=\"text/html; charset=",
      enc, "\" />\n", link, "<title>Calendar for ", py_digits(y),
      "</title>\n</head>\n<body>\n", year, "</body>\n</html>\n");
  return zx_call(zxv_import("../python-codecs/codecs.c", "encode"), doc, enc,
                 "xmlcharrefreplace");
}

enum Format {
  DAY_CELL,
  WEEKDAY_CELL,
  WEEK_LINE,
  HEADER,
  HEADING,
  MONTH_TABLE,
  YEAR_TABLE,
  YEAR_PAGE
};

static Value render_calendar(Value cal, int op, Value args) {
  int html = zx_truth(zx_get(cal, "$html"));
  static const char *const day[] = {"day", "weekday", "width"};
  static const char *const weekday[] = {"day", "width"};
  static const char *const week[] = {"theweek", "width"};
  static const char *const header[] = {"width"};
  static const char *const heading[] = {"theyear", "themonth", "width", "withyear"};
  static const char *const html_month[] = {"theyear", "themonth", "withyear"};
  static const char *const month[] = {"theyear", "themonth", "w", "l"};
  static const char *const year[] = {"theyear", "w", "l", "c", "m"};
  static const char *const page[] = {"theyear", "width", "css", "encoding"};
  switch (op) {
  case DAY_CELL:
    cal_signature(args, day, 3 - html, 3 - html);
    break;
  case WEEKDAY_CELL:
    cal_signature(args, weekday, 2 - html, 2 - html);
    break;
  case WEEK_LINE:
    cal_signature(args, week, 2 - html, 2 - html);
    break;
  case HEADER:
    cal_signature(args, header, 1 - html, 1 - html);
    break;
  case HEADING:
    cal_signature(args, html ? html_month : heading, 3 - html, 4 - html);
    break;
  case MONTH_TABLE:
    cal_signature(args, html ? html_month : month, 2, 4 - html);
    break;
  case YEAR_TABLE:
    cal_signature(args, html ? page : year, 1, html ? 2 : 5);
    break;
  case YEAR_PAGE:
    cal_signature(args, page, 1, 4);
    break;
  }
  if (op == DAY_CELL) {
    return day_cell(cal, cal_int(args, 0, "day", 0), cal_int(args, 1, "weekday", 0),
                    html ? 0 : cal_int(args, 2, "width", 2));
  }
  if (op == WEEKDAY_CELL) {
    return weekday_cell(cal, cal_int(args, 0, "day", 0),
                        html ? 0 : cal_int(args, 1, "width", 2));
  }
  if (op == WEEK_LINE) {
    return week_line(cal, py_to_array(cal_option(args, 0, "theweek", zxv_null())),
                     html ? 0 : cal_int(args, 1, "width", 2));
  }
  if (op == HEADER) {
    return week_line(cal, zxv_null(), html ? 0 : cal_int(args, 0, "width", 2));
  }
  int y = cal_int(args, 0, "theyear", 0);
  if (op == HEADING) {
    return month_heading(
        cal, y, cal_int(args, 1, "themonth", 0),
        html ? 0 : cal_int(args, 2, "width", 0),
        zx_truth(cal_option(args, html ? 2 : 3, "withyear", zx_bool(1))));
  }
  if (html) {
    if (op == MONTH_TABLE) {
      return format_month(cal, y, cal_int(args, 1, "themonth", 0), 2, 1,
                          zx_truth(cal_option(args, 2, "withyear", zx_bool(1))));
    }
    Value year = html_year(cal, y, cal_int(args, 1, "width", 3));
    return op == YEAR_PAGE ? html_page(year, y, args) : year;
  }
  int at = op == MONTH_TABLE ? 2 : 1;
  int w = cal_int(args, at, "w", 2), l = cal_int(args, at + 1, "l", 1);
  if (w < 2) {
    w = 2;
  }
  if (w > 100000) {
    py_throw("OverflowError", "calendar too wide");
  }
  if (l < 1) {
    l = 1;
  }
  if (op == MONTH_TABLE) {
    return format_month(cal, y, cal_int(args, 1, "themonth", 0), w, l, 1);
  }
  int gap = cal_int(args, 3, "c", 6);
  return text_year(cal, y, w, l, gap < 2 ? 2 : gap, cal_int(args, 4, "m", 3));
}

static Value format_method(Value ctx, Value args) {
  Value cal = zx_get(ctx, 0);
  if (zx_truth(zx_get(ctx, 3))) {
    zx_set(cal, "firstweekday", first_weekday);
  }
  Value result = render_calendar(cal, (int)zx_number(zx_get(ctx, 1)), args);
  if (zx_truth(zx_get(ctx, 2))) {
    return zxv_call1(zxv_import("../python/system.c", "write_output"), result);
  }
  return result;
}

static void css_defaults(Value cal) {
  Value classes = zx_list("mon", "tue", "wed", "thu", "fri", "sat", "sun");
  zx_set(cal, "cssclasses", classes);
  zx_set(cal, "cssclasses_weekday_head", classes);
  zx_set(cal, "cssclass_month", "month");
  zx_set(cal, "cssclass_month_head", "month");
  zx_set(cal, "cssclass_year", "year");
  zx_set(cal, "cssclass_year_head", "year");
  zx_set(cal, "cssclass_noday", "noday");
}

static void bind_formats(Value cal, int html, int spanish) {
  static const char *const methods[] = {
      "formatday",       "formatweekday", "formatweek", "formatweekheader",
      "formatmonthname", "formatmonth",   "formatyear", "formatyearpage"};
  zx_set(cal, "$html", zx_bool(html));
  zx_set(cal, "$days", cal_names(0, 0, spanish));
  zx_set(cal, "$abbr", cal_names(0, 1, spanish));
  zx_set(cal, "$months", cal_names(1, 0, spanish));
  for (int i = 0; i < (html ? 8 : 7); i++) {
    zx_set(cal, methods[i], zxv_bind(format_method, zx_list(cal, i, 0, 0)));
  }
  if (html) {
    css_defaults(cal);
  } else {
    zx_set(cal, "prweek", zxv_bind(format_method, zx_list(cal, WEEK_LINE, 1, 0)));
    zx_set(cal, "prmonth", zxv_bind(format_method, zx_list(cal, MONTH_TABLE, 1, 0)));
    zx_set(cal, "pryear", zxv_bind(format_method, zx_list(cal, YEAR_TABLE, 1, 0)));
  }
}
