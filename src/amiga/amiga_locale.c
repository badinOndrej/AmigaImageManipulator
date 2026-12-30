#include "amiga_app.h"
#include <proto/exec.h>
#include <libraries/locale.h>
#include <proto/locale.h>

/*
 * AmigaOS locale.library V38+ external .catalog support:
 * Loads LOCALE:Catalogs/<language>/AIM.catalog when available; falls back
 * transparently to built-in English strings when absent.
 */

struct LocaleBase *LocaleBase = NULL;
static struct Catalog *g_aim_catalog = NULL;

void amiga_locale_open(void) {
    LocaleBase = (struct LocaleBase *)OpenLibrary((STRPTR)"locale.library", 38);
    if (LocaleBase) {
        g_aim_catalog = OpenCatalogA(NULL, (STRPTR)"AIM.catalog", NULL);
    }
}

void amiga_locale_close(void) {
    if (LocaleBase) {
        if (g_aim_catalog) {
            CloseCatalog(g_aim_catalog);
            g_aim_catalog = NULL;
        }
        CloseLibrary((struct Library *)LocaleBase);
        LocaleBase = NULL;
    }
}

const char *amiga_loc_str(ULONG id, const char *fallback) {
    if (LocaleBase && g_aim_catalog) {
        STRPTR s = GetCatalogStr(g_aim_catalog, id, (STRPTR)fallback);
        if (s) return (const char *)s;
    }
    return fallback;
}
