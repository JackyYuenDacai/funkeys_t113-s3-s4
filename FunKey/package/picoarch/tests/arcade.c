/* Headless test against the patched PicoArch source directory ($src).
 * cc -std=gnu11 -DFUNKEY_S -I"$src" -I"$src/libretro-common/include" \
 *    tests/arcade.c "$src"/{options,overrides,config,util}.c -o /tmp/pico-arcade
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main.h"
#include "overrides.h"
#include "config.h"

#define FREE_PLAY "fbalpha2012_dipswitch_mslug2_Free_play"
#define OTHER "fbalpha2012_dipswitch_mslug_Free_play"

void pa_log(enum retro_log_level level, const char *fmt, ...)
{
    (void)level;
    (void)fmt;
    abort();
}

int main(void)
{
    /* The installed core exposes these three choices in this order. */
    const struct retro_variable vars[] = {
        { FREE_PLAY, "Free play; (Default) Off|Off|On" },
        { OTHER, "Free play; (Default) Off|Off|On" },
        { NULL, NULL }
    };
    set_overrides("fbalpha2012");
    options_init_variables(vars);
    assert(!strcmp(options_get_value(FREE_PLAY), "On"));
    assert(!strcmp(options_get_value(OTHER), "(Default) Off"));
    config_read(FREE_PLAY " = Off\n");
    assert(!strcmp(options_get_value(FREE_PLAY), "Off"));
    options_free();

    set_overrides("unrelated");
    options_init_variables(vars);
    assert(!strcmp(options_get_value(FREE_PLAY), "(Default) Off"));
    options_free();
    return 0;
}
