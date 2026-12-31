#pragma once

// Match all terms, in any order, against a page name and its controls.
static inline char settings_fold(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c+'a'-'A') : c;
}

static inline bool settings_term(const char *text,const char *word,unsigned length)
{
    for (;*text;++text) {
        unsigned i=0;
        while (i<length && text[i] && settings_fold(text[i])==settings_fold(word[i])) ++i;
        if (i==length) return true;
    }
    return false;
}

static inline bool settings_match(const char *query,const char *name,const char *terms)
{
    bool any=false;
    while (*query) {
        while (*query==' ' || *query=='\t') ++query;
        const char *start=query;
        while (*query && *query!=' ' && *query!='\t') ++query;
        unsigned length=(unsigned)(query-start);
        if (!length) break;
        if (!settings_term(name,start,length) && !settings_term(terms,start,length)) return false;
        any=true;
    }
    return any;
}

struct SettingsDestination
{
    unsigned page;
    const char *description;
    const char *keywords;
};

// Titles point at static page descriptions or the desktop's fixed catalog.
struct SettingsResult
{
    const char *title;
    unsigned target;
    bool is_app;

    static SettingsResult page(const SettingsDestination &item)
    {
        return {item.description,item.page,false};
    }
    static SettingsResult app(const char *name,unsigned index)
    {
        return {name,index,true};
    }

    template<unsigned N>
    void label(char (&out)[N],bool pinned) const
    {
        unsigned n=0;
        for (const char *p=title; *p && n+1<N; ++p) out[n++]=*p;
        if (is_app && pinned)
            for (const char *p="   (pinned)"; *p && n+1<N; ++p) out[n++]=*p;
        out[n]=0;
    }
};

static const SettingsDestination settings_destinations[]={
    {0,"Appearance and themes","personalization customise customize graphite"},
    {17,"Accent colour","color palette picker hex rgb hue saturation brightness dihos blue"},
    {9,"Wallpaper and contrast","desktop background image picture style fit fill stretch reset graphite high contrast rotate slideshow next"},
    {1,"Window colours","colors background surface title bar border text muted"},
    {2,"Button colours and accent","colors highlight hover pressed disabled selected tap"},
    {3,"Fields and menus","colors colours scrollbar thumb track selection text input danger focus"},
    {4,"Sizes and spacing","dimensions dock width height spacing gap size border scrollbar tooltip delay"},
    {5,"Dock layout and grouping","taskbar task bar edge position alignment icons windows layout names group running auto-hide autohide"},
    {6,"Applications and pins","app overrides styles enforce installed programs pin unpin dock startup start login boot"},
    {7,"Profiles and passwords","user account login sign in lock remove rename theme profiles import export share backup personalisation"},
    {8,"Device information","about system hardware cpu cores ram memory display screen resolution uptime arm64"},
    {11,"Mouse and scrolling","pointer cursor speed sensitivity wheel reverse touchpad trackpad scroll smooth animation reset"},
    {12,"Time and date","clock calendar timezone time zone utc offset 12 24 hour format"},
    {13,"Network status","internet wifi wi-fi wireless ethernet adapter link mac mtu"},
    {16,"Visual effects","animations motion reduce reduced performance blur corners square rounded radius opacity transparency shadows hover speed transition"},
    {14,"Storage and files","drive usb disk free space capacity volume filesystem"}
};

static constexpr unsigned settings_destinations_count=sizeof(settings_destinations)/sizeof(settings_destinations[0]);
static constexpr unsigned home_targets[]={8,13,14,0,6,12};
