#include "storage.h"

#include <xsdk/log.h>
#include <xsdk/xam.h>

#include <stdio.h>

static XsdkSave save;
static bool mounted;

bool ax_asset_read(const char *path, void *bytes, size_t length)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        xsdk_log_write("AirXonix: missing %s. Run extract_assets.py before copying the game.", path);
        return false;
    }
    bool ok = fread(bytes, 1, length, file) == length && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!ok)
        xsdk_log_write("AirXonix: unexpected size or read error in %s", path);
    return ok;
}

bool ax_storage_open(void)
{
    if (mounted)
        return true;
    static const uint16_t display_name[] = {'A', 'i', 'r', 'X', 'o', 'n', 'i', 'x', 0};
    uint32_t user;
    char gamertag[XSDK_XAM_GAMERTAG_BYTES];
    xsdk_xam_signed_in_user(&user, gamertag);
    uint32_t status = xsdk_save_mount(&save, user, "airxsave", "AirXonix", display_name);
    if (status == ERROR_IO_PENDING)
        status = xsdk_save_wait(&save, 5000);
    mounted = status == ERROR_SUCCESS;
    if (!mounted)
        xsdk_log_write("AirXonix: could not mount game saves (%u)", status);
    return mounted;
}

bool ax_storage_read(const char *name, void *bytes, size_t length)
{
    char path[64];
    if (!mounted || snprintf(path, sizeof(path), "airxsave:\\%s", name) >= (int)sizeof(path))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    bool ok = fread(bytes, 1, length, file) == length && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return ok;
}

bool ax_storage_write(const char *name, const void *bytes, size_t length)
{
    char path[64], temporary[64];
    if (!mounted || snprintf(path, sizeof(path), "airxsave:\\%s", name) >= (int)sizeof(path) ||
        snprintf(temporary, sizeof(temporary), "airxsave:\\%s.new", name) >= (int)sizeof(temporary))
        return false;

    FILE *file = fopen(temporary, "wb");
    if (!file)
        return false;
    bool ok = fwrite(bytes, 1, length, file) == length && fflush(file) == 0;
    if (fclose(file) != 0)
        ok = false;
    if (ok && rename(temporary, path) == 0)
        return true;
    remove(temporary);
    return false;
}

bool ax_storage_close(void)
{
    if (!mounted)
        return true;
    uint32_t status = xsdk_save_unmount(&save);
    if (status == ERROR_IO_PENDING)
        status = xsdk_save_wait(&save, 5000);
    mounted = false;
    return status == ERROR_SUCCESS;
}
