#ifndef AIRXONIX_STORAGE_H
#define AIRXONIX_STORAGE_H

#include <stdbool.h>
#include <stddef.h>

bool ax_asset_read(const char *path, void *bytes, size_t length);

bool ax_storage_open(void);
bool ax_storage_read(const char *name, void *bytes, size_t length);
bool ax_storage_write(const char *name, const void *bytes, size_t length);
bool ax_storage_close(void);

#endif
