#ifndef WB_THEME_PACK_H
#define WB_THEME_PACK_H
#include "theme.h"
#include <stdint.h>
struct artwork {
    struct icon_image icons[ICON_COUNT];
    uint16_t *wall;
};
void artwork_free(struct artwork *art);
uint16_t *decode_wall(unsigned char *data, size_t len);
bool pack_read(int dir,const char *name,struct theme *out,struct artwork *art);
bool pack_write(int fd, const struct theme *theme,const struct artwork *art,const uint16_t *wall);
#endif
