#include "theme.h"
#include "formula.h"
#include <string.h>

const struct palette palettes[] = {
    [WAVE] = {0x08162d,0x132d51,0xf3faff,0xb4d0ef,0x69f4db,0x74ceff,0xffac83,
              0xc7aeff,0xffdd78,0xff7b86,0x31527a,0x061328},
    [ARCADE] = {0x130e32,0x282057,0xfff6eb,0xd0c4ff,0xffda65,0x5ef3ff,0xff9975,
                0xe8abff,0xffde64,0xff8196,0x6754a4,0x0e0825},
    [POCKET] = {0xd0df93,0xbad27f,0x172f25,0x315335,0x203e2b,0x284a2b,0x27462a,
                0x204526,0x28472b,0x192e21,0x618343,0x3f6339}
};

void theme_builtin(struct theme *t,int index)
{
    static const char *const names[]={"Wave","Arcade","Pocket"};
    *t=(struct theme){.style=index,.backdrop=index,.colors=palettes[index],.pixel=index!=WAVE};
    strcpy(t->name,names[index]);
}

#ifndef WB_PC
#include <glib.h>
#define RULE(field,min,max,def) {#field,offsetof(struct animation,field),min,max,def}
static const struct { const char *key; size_t offset; int min,max,def; } rules[]={
    RULE(x,0,1079,510), RULE(y,0,1239,110), RULE(width,1,1080,570), RULE(height,1,1240,148),
    RULE(grid,1,16,1), RULE(size,4,48,20), RULE(count,1,64,20), RULE(trail,1,12,1),
    RULE(fps,1,15,10), RULE(panel_opacity,0,100,100)
};
static const struct {const char *key,*def; size_t offset;} expressions[]={
    {"dx","0",offsetof(struct animation,dx)}, {"dy","5",offsetof(struct animation,dy)},
    {"opacity","100",offsetof(struct animation,opacity)}, {"change","0",offsetof(struct animation,change)}
};
#undef RULE
static const char *const styles[]={"wave","arcade","pocket","flat",NULL};
#define FIELD(key,member) {key,offsetof(struct palette,member)}
static const struct { const char *key; size_t offset; } fields[]={
    FIELD("background",bg), FIELD("tile",tile), FIELD("text",fg), FIELD("secondary",dim),
    FIELD("focus",focus), FIELD("blue",blue), FIELD("orange",orange), FIELD("violet",violet),
    FIELD("gold",gold), FIELD("danger",red), FIELD("border",edge), FIELD("shadow",shadow)
};
#undef FIELD

bool wallpaper_name(const char *s)
{
    const char *ext=strrchr(s,'.');
    return s[0]!='.' && ext && strlen(s)<256 && !strpbrk(s,"/\\\r\n") &&
        g_utf8_validate(s,-1,NULL) && (!g_ascii_strcasecmp(ext,".png") ||
        !g_ascii_strcasecmp(ext,".jpg") || !g_ascii_strcasecmp(ext,".jpeg"));
}

bool theme_parse(struct theme *t,const char *data,size_t len)
{
    g_autoptr(GKeyFile) file=g_key_file_new();
    if(!len || len>8192 || memchr(data,0,len) || !g_utf8_validate(data,len,NULL) ||
       !g_key_file_load_from_data(file,data,len,G_KEY_FILE_NONE,NULL)) return false;
    g_autofree char *base=g_key_file_get_value(file,"theme","style",NULL);
    g_autofree char *name=g_key_file_get_value(file,"theme","name",NULL);
    if(!base || !name || !*name || strlen(name)>=sizeof(t->name) || strpbrk(name,"\r\n")) return false;
    int i=0;
    while(i<3 && strcmp(base,styles[i])) i++;
    if(i==3) return false;
    theme_builtin(t,i);
    strcpy(t->name,name);
    g_autofree char *font=g_key_file_get_value(file,"theme","font",NULL);
    if(font) {
        t->atlas=!strcmp(font,"atlas");
        if(!t->atlas && strcmp(font,"pixel") && strcmp(font,"smooth")) return false;
        t->pixel=!strcmp(font,"pixel");
    }
    if(g_key_file_has_group(file,"animation")) {
        struct animation *a=&t->animation;
        for(size_t k=0;k<G_N_ELEMENTS(rules);k++) {
            g_autoptr(GError) error=NULL;
            const char *key=rules[k].key;
            int n=g_key_file_has_key(file,"animation",key,NULL) ?
                g_key_file_get_integer(file,"animation",key,&error) : rules[k].def;
            if(error || n<rules[k].min || n>rules[k].max) return false;
            memcpy((char *)a+rules[k].offset,&n,sizeof n);
        }
        for(size_t k=0;k<G_N_ELEMENTS(expressions);k++) {
            g_autofree char *code=g_key_file_get_value(file,"animation",expressions[k].key,NULL);
            const char *s=code ? code : expressions[k].def;
            int ignored;
            if(strlen(s)>=sizeof a->dx || !formula(s,&(struct signals){0},&ignored)) return false;
            strcpy((char *)a+expressions[k].offset,s);
        }
        if(a->x+a->width>1080 || a->y+a->height>1240 ||
           a->count*a->trail*a->size*a->size>400000) return false;
    }
    g_autofree char *back=g_key_file_get_value(file,"theme","backdrop",NULL);
    if(back) {
        for(i=0;styles[i] && strcmp(back,styles[i]);i++) {}
        if(!styles[i]) return false;
        t->backdrop=i;
    }
    g_autofree char *wall=g_key_file_get_value(file,"theme","wallpaper",NULL);
    if(wall && *wall) {
        if(!wallpaper_name(wall)) return false;
        strcpy(t->wallpaper,wall);
    }
    for(size_t j=0;j<G_N_ELEMENTS(fields);j++) {
        g_autofree char *hex=g_key_file_get_value(file,"colors",fields[j].key,NULL);
        if(!hex) continue;
        if(strlen(hex)!=7 || hex[0]!='#') return false;
        for(int k=1;k<7;k++) if(!g_ascii_isxdigit(hex[k])) return false;
        unsigned v=g_ascii_strtoull(hex+1,NULL,16);
        memcpy((char *)&t->colors+fields[j].offset,&v,sizeof v);
    }
    return t->colors.fg!=t->colors.tile && t->colors.focus!=t->colors.bg;
}

char *theme_encode(const struct theme *t)
{
    GString *s=g_string_new("# T113Boy v1. Edit this file, then choose Reload in Appearance.\n");
    g_string_append_printf(s,"[theme]\nname=%s\nstyle=%s\nfont=%s\nbackdrop=%s\nwallpaper=%s\n\n[colors]\n",
        t->name,styles[t->style],t->atlas?"atlas":t->pixel?"pixel":"smooth",styles[t->backdrop],t->wallpaper);
    for(size_t j=0;j<G_N_ELEMENTS(fields);j++) {
        unsigned v;
        memcpy(&v,(const char *)&t->colors+fields[j].offset,sizeof v);
        g_string_append_printf(s,"%s=#%06X\n",fields[j].key,v);
    }
    if(t->animation.count) {
        g_string_append(s,"\n[animation]\n");
        for(size_t i=0;i<G_N_ELEMENTS(rules);i++) {
            int n;
            memcpy(&n,(const char *)&t->animation+rules[i].offset,sizeof n);
            g_string_append_printf(s,"%s=%d\n",rules[i].key,n);
        }
        for(size_t i=0;i<G_N_ELEMENTS(expressions);i++)
            g_string_append_printf(s,"%s=%s\n",expressions[i].key,(const char *)&t->animation+expressions[i].offset);
    }
    return g_string_free(s,FALSE);
}
#endif
