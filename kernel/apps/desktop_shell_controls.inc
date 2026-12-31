    static constexpr uint32_t kLauncherRows = 7u;
    static constexpr uint32_t kCatalogCapacity = 96u;

    enum class DesktopApp { Terminal, Files, Notes, Tasks, Settings, Package };

    struct DesktopEntry
    {
        DesktopApp app;
        char name[80];
        char path[256];
        uint32_t task;
        uint32_t key;
        bool icon_checked;
        handlers::Metadata metadata;
        kimg icon,dock_icon;
    };

    static char lower_ascii(char value)
    {
        return value >= 'A' && value <= 'Z' ? (char)(value + 'a' - 'A') : value;
    }

    static bool contains_text(const char *text, const char *query)
    {
        if (!*query)
            return true;
        for (; *text; ++text)
        {
            uint32_t i = 0;
            while (query[i] && text[i] && lower_ascii(query[i]) == lower_ascii(text[i]))
                ++i;
            if (!query[i])
                return true;
        }
        return false;
    }

    static bool package_name(const char *name)
    {
        const uint32_t n = (uint32_t)strlen(name);
        return n > 5u && name[n - 5u] == '.' &&
            lower_ascii(name[n - 4u]) == 's' && lower_ascii(name[n - 3u]) == 'a' &&
            lower_ascii(name[n - 2u]) == 'c' && lower_ascii(name[n - 1u]) == 'x';
    }

    struct DesktopControl
    {
        kbutton_handle button;
        kgfx_obj_handle text;
        UiIconSlot art;
        kgfx_obj_handle app_image;
    };

    // On intermediate animation frames only positions change. Keep the
    // bound labels, artwork and result indices until the next row boundary.
    template<unsigned N>
    static void move_list_rows(DesktopControl (&rows)[N],const KuiList &list,int step)
    {
        for(unsigned i=0;i<N;++i)
            if(auto root=kgfx_obj_ref(kbutton_root(rows[i].button))){
                root->u.rect.y=list.row_y(i,step);
            }
    }

    static DesktopControl desktop_control(kgfx_obj_handle parent, const kfont *font,
                                           const kbutton_style &style,
                                           kbutton_on_click_fn click, void *user)
    {
        DesktopControl control = {};
        control.app_image.idx=-1;
        control.button = kbutton_add_rect(0, 0, 1, 1, 2, &style, click, user);
        kgfx_obj_handle root = kbutton_root(control.button);
        kgfx_obj_set_parent(root, parent);
        control.text = kgfx_obj_add_text(font, "", 0, 0, 1, rgb(232, 237, 245),
                                       255, kwindow_ui_text_scale(1u), 0, 0,
                                       KTEXT_ALIGN_CENTER, 1);
        kgfx_obj_set_parent(control.text, root);
        kgfx_obj_set_clip_to_parent(control.text, 1u);
        return control;
    }

    static void layout_desktop_control(const DesktopControl &control, const kfont *font,
                                       int32_t x, int32_t y, uint32_t w, uint32_t h,
                                       const char *label)
    {
        kgfx_obj *root = kgfx_obj_ref(kbutton_root(control.button));
        if (root)
        {
            root->u.rect.x = x;
            root->u.rect.y = y;
            root->u.rect.w = w;
            root->u.rect.h = h;
        }
        kgfx_obj *text = kgfx_obj_ref(control.text);
        if (!text)
            return;
        uint32_t scale = kwindow_ui_text_scale(1u);
        text->u.text.x = (int32_t)(w / 2u);
        uint32_t line = ktext_line_height(font, scale, 0);
        text->u.text.y = h > line ? (int32_t)((h - line) / 2u) : 0;
        text->u.text.scale = scale;
        kgfx_text_set(control.text, label);
    }

    template<unsigned N> struct DesktopTabs {
        DesktopControl buttons[N];
        unsigned selected;
        void create(kgfx_obj_handle root,const kfont *font,kbutton_style style,kbutton_on_click_fn click,void *user){
            for(auto &c:buttons)c=desktop_control(root,font,style,click,user);
        }
        int index(kbutton_handle button) const {
            for(unsigned i=0;i<N;i++)if(button.idx==buttons[i].button.idx)return i;
            return -1;
        }
        unsigned next(bool back) const {return (selected+(back?N-1:1))%N;}
        void layout(const kfont *font,int top,const char *const (&names)[N],unsigned active,
                    kbutton_style normal,kbutton_style highlight,bool visible=true){
            selected=active;
            sacx_theme theme;ui_theme_get(0,&theme);
            auto px=[](int n){return kwindow_ui_scale_i32(n);};
            int width=px(376),gap=px(4);
            for(unsigned i=0;i<N;++i){
                auto &c=buttons[i];
                int x=sacx_ui_tab_edge(width,gap,N,i);
                int end=sacx_ui_tab_edge(width,gap,N,i+1)-(i+1<N?gap:0);
                layout_desktop_control(c,font,px(12)+x,px(top),end-x,px(32),names[i]);
                kbutton_set_style(c.button,i==selected?&highlight:&normal);
                kbutton_bind_label(c.button,c.text,ui_rgb(theme.text));
                if(auto o=kgfx_obj_ref(kbutton_root(c.button)))o->visible=visible;
            }
        }
    };

    // The confirmation replaces the initiating button with distinct
    // controls so a second click on the original location cannot accept it.
    struct DesktopConfirm : KuiConfirmation {
        DesktopControl accept,cancel;
        void create(kgfx_obj_handle root,const kfont *font,kbutton_style style,kbutton_on_click_fn click,void *user){
            accept=desktop_control(root,font,style,click,user);
            cancel=desktop_control(root,font,style,click,user);
        }
        void layout(const kfont *font,int y,const char *action,kbutton_style normal,kbutton_style selected){
            auto px=[](int n){return kwindow_ui_scale_i32(n);};
            sacx_theme theme;ui_theme_get(0,&theme);
            auto place=[&](DesktopControl &c,int x,int w,const char *s,KuiDialog::Choice id){
                if(auto o=kgfx_obj_ref(kbutton_root(c.button)))o->visible=active;
                if(!active)return;
                layout_desktop_control(c,font,px(x),px(y),px(w),px(32),s);
                kbutton_set_style(c.button,dialog.focus==id?&selected:&normal);
                kbutton_bind_label(c.button,c.text,ui_rgb(theme.text));
            };
            place(accept,12,228,action,KuiDialog::Primary);
            place(cancel,246,142,"Cancel",KuiDialog::Cancel);
        }
    };
