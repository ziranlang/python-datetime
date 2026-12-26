#include "../python/py_text.h"

/* CPython 3.13 calendar (PSF license) uses global IntEnum members. Keep one
 * wrapper per member and let Python's integer methods operate on $value. */
static Value calendar_payload(Value v) {
  return !py_absent(v) && zx_truth(zx_get(v, "$calendarMember")) ? zx_get(v, "$value")
                                                                 : v;
}

static Value calendar_constant(Value value, Value args) {
  (void)args;
  return value;
}

static Value calendar_repr(Value v) {
  if (zx_equal(v, zx_null())) {
    return zx("None");
  }
  if (zxv_is_string(v)) {
    return zx_join("'", v, "'");
  }
  if (zx_equal(zxv_typeof(v), "boolean")) {
    return zx_truth(v) ? zx("True") : zx("False");
  }
  if (py_is_real(v)) {
    return py_number_repr(v);
  }
  if (!py_absent(zx_get(v, "__repr__"))) {
    return zxv_method0(v, "__repr__");
  }
  return zxv_to_string(v);
}

static Value calendar_note(Value self, Value args) {
  Value note = zx_get(args, 0);
  if (zx_length(args) != 1 || !zxv_is_string(note)) {
    py_throw("TypeError", "note must be a str");
  }
  Value notes = zx_get(self, "__notes__");
  if (py_absent(notes)) {
    notes = zx_array();
    zx_set(self, "__notes__", notes);
  }
  zxv_append(notes, note);
  return zx_null();
}

static Value calendar_traceback(Value self, Value args) {
  Value tb = zx_get(args, 0);
  if (zx_length(args) != 1 ||
      (!py_absent(tb) && !zx_equal(zx_get(tb, "kind"), "traceback"))) {
    py_throw("TypeError", "__traceback__ must be a traceback or None");
  }
  zx_set(self, "__traceback__", tb);
  return self;
}

static Value calendar_month_error_type, calendar_weekday_error_type;
static Value calendar_day_type, calendar_month_type;

static Value calendar_error_text(Value self, Value args) {
  (void)args;
  if (zx_equal(zx_get(self, "$type"), calendar_weekday_error_type)) {
    return zx_join("bad weekday number ", calendar_repr(zx_get(self, "weekday")),
                   "; must be 0 (Monday) to 6 (Sunday)");
  }
  return zx_join("bad month number ", calendar_repr(zx_get(self, "month")),
                 "; must be 1-12");
}

static Value calendar_type_error(int weekday, Value value) {
  Value type = weekday ? calendar_weekday_error_type : calendar_month_error_type;
  Value self =
      zx_props("$type", type, "kind", zx_get(type, "__name__"), "args",
               py_tuple_from_array(zx_list(value)), "__traceback__", zx_null());
  zx_set(self, weekday ? "weekday" : "month", value);
  zx_set(self, "message", calendar_error_text(self, zx_null()));
  zx_set(self, "__str__", zxv_bind(calendar_error_text, self));
  zx_set(self, "add_note", zxv_bind(calendar_note, self));
  zx_set(self, "with_traceback", zxv_bind(calendar_traceback, self));
  return self;
}

static Value calendar_one_arg(Value args, const char *name, size_t *n) {
  Value kw;
  *n = py_split_args(args, &kw);
  if (*n > 1) {
    py_throw("TypeError", "expected one argument");
  }
  py_validate_keywords(kw, *n, &name, 1);
  return py_require_arg(args, *n, 0, kw, name);
}

static Value calendar_new_error(Value weekday, Value args) {
  size_t n;
  Value value = calendar_one_arg(args, zx_truth(weekday) ? "weekday" : "month", &n);
  Value self = calendar_type_error(zx_truth(weekday), value);
  if (!n) {
    zx_set(self, "args", py_tuple_from_array(zx_array()));
  }
  return self;
}

static Value calendar_lookup(Value ctx, Value input) {
  Value value = calendar_payload(input);
  if (py_is_real(value)) {
    double index = zx_number(value) - zx_number(zx_get(ctx, "first"));
    Value members = zx_get(ctx, "members");
    if (index >= 0 && index < zx_length(members) && index == floor(index)) {
      return zx_get(members, (int)index);
    }
  }
  py_throw_val("ValueError",
               zx_join(calendar_repr(input), " is not a valid ", zx_get(ctx, "name")));
  return zx_null();
}

static Value calendar_enum(Value ctx, Value args) {
  size_t n;
  return calendar_lookup(ctx, calendar_one_arg(args, "value", &n));
}

static Value calendar_from_bytes(Value ctx, Value args) {
  static const char *const names[] = {"bytes", "byteorder", "signed"};
  Value kw;
  size_t n = py_split_args(args, &kw);
  if (n > 2) {
    py_throw("TypeError", "expected at most two positional arguments");
  }
  py_validate_keywords(kw, n, names, 3);
  Value source = py_require_arg(args, n, 0, kw, "bytes");
  Value order = py_arg(args, n, 1, kw, "byteorder", zx("big"));
  int little = zx_equal(order, "little");
  if (!zxv_is_string(order) || zxv_is_string(source)) {
    py_throw("TypeError", "invalid bytes or byteorder");
  }
  if (!little && !zx_equal(order, "big")) {
    py_throw("ValueError", "byteorder must be either 'little' or 'big'");
  }
  Value bytes = py_to_array(source);
  int count = zx_length(bytes);
  int sign = zx_truth(py_arg(args, n, 2, kw, "signed", zx_bool(0)));
  double number = 0;
  for (int i = 0; i < count; i++) {
    Value byte = calendar_payload(zx_get(bytes, little ? count - 1 - i : i));
    if (!py_is_real(byte) || py_is_float(byte)) {
      py_throw("TypeError", "expected integer byte");
    }
    double b = zx_number(byte);
    if (b < 0 || b > 255) {
      py_throw("ValueError", "bytes must be in range(0, 256)");
    }
    if (!i && sign && b >= 128) {
      number = -1;
    }
    number = number * 256 + b;
  }
  return calendar_lookup(ctx, zx(number));
}

static Value calendar_equals(Value value, Value args) {
  Value other = calendar_payload(zx_get(args, 0));
  return zx_bool(py_is_real(other) && zx_number(other) == zx_number(value));
}

static Value calendar_offset(Value context, Value args) {
  Value other = calendar_payload(zx_get(args, 0));
  if (!py_is_real(other)) {
    py_throw("TypeError", "expected numeric calendar offset");
  }
  double value = zx_number(zx_get(context, 0)), delta = zx_number(other);
  int op = (int)zx_number(zx_get(context, 1));
  return zx(op == 0 ? value + delta : op == 1 ? value - delta : delta - value);
}

static Value calendar_members(Value members, Value args) {
  (void)args;
  return py_list_iterator(members);
}

static Value calendar_register_enum(const char *name, const char *const *names,
                                    int first, int count) {
  Value members = zx_array();
  Value ctx = zx_props("name", name, "members", members, "first", first);
  Value type = zxv_bind(calendar_enum, ctx);
  zx_set(type, "__name__", name);
  zx_set(type, "__module__", "calendar");
  zx_set(type, "$enum", "enum");
  zx_set(type, "__iter__", zxv_bind(calendar_members, members));
  zx_set(type, "__len__", zxv_bind(calendar_constant, zx(count)));
  zx_set(type, "from_bytes", zxv_bind(calendar_from_bytes, ctx));
  for (int i = 0; i < count; i++) {
    Value number = zx(i + first);
    Value member = zx_props("$type", type, "$calendarMember", zx_bool(1), "$value",
                            number, "name", names[i], "value", number);
    zx_set(member, "real", number);
    zx_set(member, "imag", 0);
    zx_set(member, "numerator", number);
    zx_set(member, "denominator", 1);
    zx_set(member, "__repr__",
           zxv_bind(calendar_constant, zx_join("calendar.", names[i])));
    zx_set(member, "__str__", zxv_bind(calendar_constant, zxv_to_string(number)));
    zx_set(member, "__bool__", zxv_bind(calendar_constant, zx_bool(i + first != 0)));
    zx_set(member, "__eq__", zxv_bind(calendar_equals, number));
    Value add = zxv_bind(calendar_offset, zx_list(number, 0));
    zx_set(member, "__add__", add);
    zx_set(member, "__radd__", add);
    zx_set(member, "__sub__", zxv_bind(calendar_offset, zx_list(number, 1)));
    zx_set(member, "__rsub__", zxv_bind(calendar_offset, zx_list(number, 2)));
    Value integer = zxv_bind(calendar_constant, number);
    zx_set(member, "__int__", integer);
    zx_set(member, "__index__", integer);
    zx_set(member, "__hash__", integer);
    zx_set(member, "valueOf", integer);
    zx_set(member, "from_bytes", zx_get(type, "from_bytes"));
    zx_set(type, names[i], member);
    zxv_append(members, member);
  }
  return type;
}

static void calendar_types_init(void) {
  static const char *const days[] = {"MONDAY", "TUESDAY",  "WEDNESDAY", "THURSDAY",
                                     "FRIDAY", "SATURDAY", "SUNDAY"};
  static const char *const months[] = {"JANUARY",   "FEBRUARY", "MARCH",    "APRIL",
                                       "MAY",       "JUNE",     "JULY",     "AUGUST",
                                       "SEPTEMBER", "OCTOBER",  "NOVEMBER", "DECEMBER"};
  calendar_day_type = calendar_register_enum("Day", days, 0, 7);
  calendar_month_type = calendar_register_enum("Month", months, 1, 12);
  Value types = zxv_import("ziran/python/exceptions.c", "types");
  for (int i = 0; i < 2; i++) {
    const char *name = i ? "IllegalWeekdayError" : "IllegalMonthError";
    Value type = zxv_bind(calendar_new_error, zx_bool(i));
    if (i) {
      calendar_weekday_error_type = type;
    } else {
      calendar_month_error_type = type;
    }
    zx_set(type, "kind", name);
    zx_set(type, "__name__", name);
    zx_set(type, "__module__", "calendar");
    zx_set(type, "__base__", zx_get(types, "ValueError"));
    if (!i) {
      zx_set(type, "__bases__",
             py_tuple_from_array(
                 zx_list(zx_get(types, "ValueError"), zx_get(types, "IndexError"))));
    }
  }
}
