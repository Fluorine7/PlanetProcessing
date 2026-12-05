#include "astro.h"
#include <locale.h>
#include <stdlib.h>
#include <string.h>

/* The library owns a static cache. The C++ caller serializes access. */
int pp_libastro_moon(const char *name, double jd, double *x, double *y, double *z, int *visible, int *lit)
{
    Now moment = {0};
    Obj *objects;
    const int count = getBuiltInObjs(&objects);
    moment.n_mjd = jd - MJD0;
    moment.n_epoch = EOD;
    for (int i = 0; i < count; ++i) {
        if (strcmp(objects[i].o_name, name) != 0)
            continue;
        Obj moon = objects[i];
        if (obj_cir(&moment, &moon) < 0)
            return 0;
        *x = moon.pl_x;
        *y = moon.pl_y;
        *z = moon.pl_z;
        *visible = moon.pl_evis;
        *lit = moon.pl_svis;
        return 1;
    }
    return 0;
}

double ascii_strtod(const char *text, char **end)
{
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (locale == NULL)
        return strtod(text, end);
    const double value = _strtod_l(text, end, locale);
    _free_locale(locale);
    return value;
}
