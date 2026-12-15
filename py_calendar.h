#ifndef ZIRAN_PY_CALENDAR_H
#define ZIRAN_PY_CALENDAR_H

static int is_leap_year(int y) {
  return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

static int days_in_month(int y, int m) {
  static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && is_leap_year(y)) {
    return 29;
  }
  return dim[m - 1];
}

static long long days_before_year(int y) {
  long long yy = (long long)y - 1;
  return yy * 365 + yy / 4 - yy / 100 + yy / 400;
}

static long long days_before_month(int y, int m) {
  static const int dbm[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  return dbm[m - 1] + (m > 2 && is_leap_year(y) ? 1 : 0);
}

static long long ymd_to_ord(int y, int m, int d) {
  return days_before_year(y) + days_before_month(y, m) + d;
}

static int weekday_of(int y, int m, int d) {
  return (int)((ymd_to_ord(y, m, d) + 6) % 7); /* 0 = Monday .. 6 = Sunday */
}

#endif
