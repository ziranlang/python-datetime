#ifndef PYTHON_DATETIME_ZONEINFO_TZIF_H
#define PYTHON_DATETIME_ZONEINFO_TZIF_H
#include "../time/tzif.h"

static void invalid_zone(void) {
  py_throw("ValueError", "Invalid TZif file");
}
#endif
