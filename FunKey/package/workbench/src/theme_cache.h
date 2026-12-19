#ifndef WB_THEME_CACHE_H
#define WB_THEME_CACHE_H
#include "theme_pack.h"
struct theme_source {
    char name[256];
    int64_t bytes, modified, nsec;
};
bool theme_source_stat(struct theme_source *key,const char *dir,const char *name);
bool theme_cache_load(const struct theme_source *key,struct theme *style,
                      struct artwork *art);
bool theme_cache_save(const struct theme_source *key,const struct theme *style,
                      const struct artwork *art);
#endif
