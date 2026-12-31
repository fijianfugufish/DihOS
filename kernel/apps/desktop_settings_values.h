#pragma once
static const uint16_t setting_min[] = {44, 2, 68, 1, 3, 100};
static const uint16_t setting_max[] = {96, 10, 240, 4, 12, 3000};

static uint16_t *setting_metric(ui_personalisation &c, unsigned i)
{
    switch (i) {
    case 0: return &c.bar;
    case 1: return &c.gap;
    case 2: return &c.width;
    case 3: return &c.border;
    case 4: return &c.scrollbar;
    default: return &c.delay;
    }
}

static bool valid_personalisation(ui_personalisation &c)
{
    for (unsigned i=0;i<6;++i) {
        uint16_t v=*setting_metric(c,i);
        if (v && (v<setting_min[i] || v>setting_max[i])) return false;
    }
    for (auto &p:c.colors) {
        if (p.mask >> UI_THEME_COLORS) return false;
        for (uint32_t color:p.rgb) if (color>0xffffffu) return false;
    }
    return true;
}

static bool parse_setting(const char *s, bool color, unsigned index, uint32_t &value)
{
    if (!s || index>=6) return false;
    value=0;
    if (!*s) return true; // inherit
    if (color && *s=='#') ++s;
    unsigned n=0;
    for (;*s;++s) {
        if (++n > (color ? 6u : 4u)) return false;
        unsigned digit;
        if (*s>='0' && *s<='9') digit=*s-'0';
        else if (color && *s>='a' && *s<='f') digit=*s-'a'+10;
        else if (color && *s>='A' && *s<='F') digit=*s-'A'+10;
        else return false;
        value=value*(color ? 16 : 10)+digit;
    }
    return color ? n==6 : value>=setting_min[index] && value<=setting_max[index];
}

static void setting_hex(char *dst,uint32_t value)
{
    dst[0]='#';
    for (unsigned j=0;j<6;++j) dst[1+j]="0123456789ABCDEF"[(value>>(20-4*j))&15];
    dst[7]=0;
}
