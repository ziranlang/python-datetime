#include "zx/runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Expose only TZif data under system zone roots. Never switch the process TZ. */
static ZxValue zone_file(ZxRuntime *r, ZxValue self, const ZxValue *args, size_t n) {
  (void)self;
  static const char *roots[] = {"/usr/share/zoneinfo/", "/usr/lib/zoneinfo/",
                                "/usr/share/lib/zoneinfo/", "/etc/zoneinfo/"};
  size_t len;
  char *key = zx_check_string(r, args, n, 0, &len, "python-datetime.zoneFile");
  FILE *f = NULL;
  if (len && len < 1024 && strlen(key) == len && key[0] != '/' && !strstr(key, "..") &&
      !strchr(key, '\\') && !strchr(key, ':')) {
    for (size_t i = 0; i < sizeof(roots) / sizeof(*roots) && !f; i++) {
      char path[1100];
      snprintf(path, sizeof(path), "%s%s", roots[i], key);
      f = fopen(path, "rb");
    }
  }
  free(key);
  if (!f) {
    return zx_null();
  }
  char data[65536];
  size_t size = fread(data, 1, sizeof(data), f);
  int valid =
      size >= 44 && size < sizeof(data) && !ferror(f) && !memcmp(data, "TZif", 4);
  fclose(f);
  return valid ? zx_byte_string(r, data, size) : zx_null();
}

void zx_zoneinfo_register(ZxRuntime *r, void *platform) {
  (void)platform;
  zx_register_native(r, "python-datetime.zoneFile", zone_file);
}
