struct Terminal::ScriptGui
{
    struct Window
    {
        uint32_t id;
        kwindow_handle handle;
        kgfx_obj_handle content;
        uint32_t width, height, screen;
        const dihos_gui_style *default_style;
        bool fullscreen, closing, close_pending;
        uint32_t events[32], head, count;
    };
    struct Widget
    {
        ScriptGui *owner;
        Window *window;
        uint32_t id, kind, width, height;
        bool selected, enabled;
        kbutton_style button_style;
        ktextbox_style entry_style;
        kbutton_handle button;
        ktextbox_handle entry;
        kgfx_obj_handle object;
        kimg image;
        char group[32];
        char caption[256], display[260];
    };

    struct Screen
    {
        Window *window;
        uint32_t id, count;
        uint32_t widgets[DIHOS_GUI_WIDGET_LIMIT];

        bool Contains(uint32_t widget) const
        {
            for (uint32_t i = 0; i < count; ++i)
                if (widgets[i] == widget) return true;
            return false;
        }
    };
    struct NamedStyle
    {
        uint32_t id;
        dihos_gui_style style;
    };

    Window windows[4];
    Widget widgets[DIHOS_GUI_WIDGET_LIMIT];
    Screen screens[16];
    NamedStyle styles[16];
    const dihos_gui_style *default_style;

    const dihos_gui_style *FindStyle(uint32_t id) const
    {
        for (const auto &entry : styles)
            if (entry.id && entry.id == id) return &entry.style;
        return nullptr;
    }

    int DefineStyle(uint32_t id, const dihos_gui_style &style)
    {
        for (auto &entry : styles)
        {
            if (entry.id) continue;
            entry.id = id;
            entry.style = style;
            return 1;
        }
        return -1;
    }

    static kcolor Color(uint32_t rgb_value)
    {
        return rgb(rgb_value >> 16u, (rgb_value >> 8u) & 255u, rgb_value & 255u);
    }

    static void SetVisible(Widget &widget, bool visible)
    {
        if (auto *object = kgfx_obj_ref(widget.object)) object->visible = visible;
        if (widget.button.idx >= 0)
        {
            if (auto *root = kgfx_obj_ref(kbutton_root(widget.button))) root->visible = visible;
            kbutton_set_enabled(widget.button, visible && widget.enabled);
        }
        if (widget.entry.idx >= 0)
        {
            if (auto *root = kgfx_obj_ref(ktextbox_root(widget.entry))) root->visible = visible;
            ktextbox_set_enabled(widget.entry, visible && widget.enabled);
        }
    }

    bool Visible(const Widget &widget) const
    {
        if (widget.window->closing) return false;
        if (!widget.window->screen) return true;
        for (const auto &screen : screens)
            if (screen.window == widget.window && screen.id == widget.window->screen)
                return screen.Contains(widget.id);
        return false;
    }

    int Show(uint32_t id)
    {
        for (const auto &screen : screens)
        {
            if (!screen.window || screen.id != id || screen.window->closing) continue;
            auto &win = *screen.window;
            win.screen = id;
            for (auto &widget : widgets)
                if (widget.window == &win) SetVisible(widget, screen.Contains(widget.id));
            // Drop events from controls that no longer belong to this view.
            const uint32_t cap = sizeof(win.events) / sizeof(*win.events);
            uint32_t kept = 0;
            for (uint32_t i = 0; i < win.count; ++i)
            {
                const uint32_t event = win.events[(win.head + i) % cap];
                const uint32_t id = event & DIHOS_GUI_EVENT_ID_MASK;
                if (!id || screen.Contains(id))
                    win.events[(win.head + kept++) % cap] = event;
            }
            win.count = kept;
            return 1;
        }
        return -1;
    }

    int DefineScreen(Window &win, uint32_t id, const dihos_script_gui_request &req)
    {
        if (req.widget_count > DIHOS_GUI_WIDGET_LIMIT) return -1;
        for (uint32_t i = 0; i < req.widget_count; ++i)
        {
            bool found = false;
            for (const auto &widget : widgets)
                if (widget.window == &win && widget.id == req.widgets[i]) { found = true; break; }
            if (!found) return -1;
        }
        for (auto &screen : screens)
        {
            if (screen.window) continue;
            screen.window = &win;
            screen.id = id;
            screen.count = req.widget_count;
            if (screen.count) memcpy(screen.widgets, req.widgets, screen.count * sizeof(*screen.widgets));
            return 1;
        }
        return -1;
    }

    static void SyncBounds(Window &win)
    {
        const auto *root = kgfx_obj_ref(kwindow_root(win.handle));
        auto *content = kgfx_obj_ref(win.content);
        if (!root || !content) return;
        const uint32_t border = content->u.rect.x;
        const uint32_t top = content->u.rect.y;
        content->u.rect.w = win.width = root->u.rect.w > 2u * border ? root->u.rect.w - 2u * border : 0u;
        content->u.rect.h = win.height = root->u.rect.h > top + border ? root->u.rect.h - top - border : 0u;
    }

    static int StyleWindow(Window &win, const dihos_script_gui_request &req)
    {
        const auto color = Color(req.color);
        switch (req.state)
        {
        case DIHOS_GUI_STYLE_BG:
            kgfx_obj_set_fill(win.content, color);
            kgfx_obj_set_fill(kwindow_root(win.handle), color);
            break;
        case DIHOS_GUI_STYLE_FG:
            kgfx_obj_set_fill(kwindow_title_text(win.handle), color);
            break;
        case DIHOS_GUI_STYLE_BORDER:
            if (auto *root = kgfx_obj_ref(kwindow_root(win.handle))) root->outline = color;
            break;
        case DIHOS_GUI_STYLE_TITLEBAR:
            kgfx_obj_set_fill(kwindow_titlebar(win.handle), color);
            break;
        default: return -1;
        }
        return 1;
    }

    static int StyleWidget(Widget &widget, const dihos_script_gui_request &req)
    {
        const auto color = Color(req.color);
        const uint32_t property = req.state;
        if (widget.entry.idx >= 0)
        {
            auto &s = widget.entry_style;
            switch (property)
            {
            case DIHOS_GUI_STYLE_BG: s.fill = color; break;
            case DIHOS_GUI_STYLE_FG: s.text_color = color; break;
            case DIHOS_GUI_STYLE_BORDER: s.outline = s.focus_outline = color; break;
            case DIHOS_GUI_STYLE_HOVER: s.hover_fill = color; break;
            case DIHOS_GUI_STYLE_FOCUS: s.focus_fill = color; break;
            default: return -1;
            }
            ktextbox_set_style(widget.entry, &s);
        }
        else if (widget.button.idx >= 0)
        {
            auto &s = widget.button_style;
            switch (property)
            {
            case DIHOS_GUI_STYLE_BG: s.fill = color; break;
            case DIHOS_GUI_STYLE_FG: kgfx_obj_set_fill(widget.object, color); return 1;
            case DIHOS_GUI_STYLE_BORDER: s.outline = color; break;
            case DIHOS_GUI_STYLE_HOVER: s.hover_fill = color; break;
            case DIHOS_GUI_STYLE_PRESSED: s.pressed_fill = color; break;
            default: return -1;
            }
            kbutton_set_style(widget.button, &s);
        }
        else if ((widget.kind == DIHOS_GUI_LABEL && property == DIHOS_GUI_STYLE_FG) ||
                 ((widget.kind == DIHOS_GUI_RECT || widget.kind == DIHOS_GUI_CIRCLE) &&
                  property == DIHOS_GUI_STYLE_BG))
            kgfx_obj_set_fill(widget.object, color);
        else return -1;
        return 1;
    }

    template <class Control>
    static void ApplyStyle(Control &control, const dihos_gui_style &style,
                           int (*set)(Control &, const dihos_script_gui_request &))
    {
        dihos_script_gui_request property{};
        for (uint32_t i = 0; i < DIHOS_GUI_STYLE_COUNT; ++i)
        {
            if (!(style.mask & (1u << i))) continue;
            property.state = i;
            property.color = style.colors[i];
            // A shared palette can include colors that only some control types use.
            set(control, property);
        }
    }

    void ApplyWindowDefault(Window &win, const dihos_gui_style &style)
    {
        win.default_style = &style;
        ApplyStyle(win, style, StyleWindow);
        for (auto &widget : widgets)
            if (widget.window == &win) ApplyStyle(widget, style, StyleWidget);
    }

    static bool IsChoice(const Widget &widget)
    {
        return widget.kind == DIHOS_GUI_RADIO || widget.kind == DIHOS_GUI_CHECK;
    }

    static void RefreshCaption(Widget &widget)
    {
        auto *text = kgfx_obj_ref(widget.object);
        if (!text) return;
        ksb out;
        ksb_init(&out, widget.display, sizeof(widget.display));
        if (widget.kind == DIHOS_GUI_RADIO) ksb_puts(&out, widget.selected ? "(*) " : "( ) ");
        if (widget.kind == DIHOS_GUI_CHECK) ksb_puts(&out, widget.selected ? "[x] " : "[ ] ");
        ksb_puts(&out, widget.caption);
        kgfx_text_set(widget.object, widget.display);
        if (widget.button.idx >= 0)
        {
            const uint32_t width = ktext_measure_line_px(text->u.text.font, widget.display, text->u.text.scale, 0);
            const uint32_t height = ktext_line_height(text->u.text.font, text->u.text.scale, 0);
            text->u.text.x = widget.width > width ? (widget.width - width) / 2u : 0u;
            text->u.text.y = widget.height > height ? (widget.height - height) / 2u : 0u;
        }
    }

    static void Select(Widget &widget, bool value)
    {
        if (widget.kind == DIHOS_GUI_RADIO && value)
            for (auto &other : widget.owner->widgets)
                if (&other != &widget && other.window == widget.window &&
                    other.kind == DIHOS_GUI_RADIO && other.selected && !strcmp(other.group, widget.group))
                {
                    other.selected = false;
                    RefreshCaption(other);
                }
        widget.selected = value;
        RefreshCaption(widget);
    }

    static void Queue(Window &window, uint32_t event)
    {
        const uint32_t capacity = sizeof(window.events) / sizeof(*window.events);
        if (window.count == capacity) return;
        window.events[(window.head + window.count) % capacity] = event;
        ++window.count;
    }

    static void SyncFullscreen(Window &win)
    {
        const bool fullscreen = kwindow_fullscreen(win.handle) != 0;
        if (fullscreen == win.fullscreen) return;
        win.fullscreen = fullscreen;
        Queue(win, fullscreen ? DIHOS_GUI_EVENT_FULLSCREEN : DIHOS_GUI_EVENT_RESTORE);
    }

    static void Click(kbutton_handle, void *user)
    {
        auto &widget = *static_cast<Widget *>(user);
        if (widget.kind == DIHOS_GUI_RADIO)
        {
            if (widget.selected) return;
            Select(widget, true);
            Queue(*widget.window, DIHOS_GUI_EVENT_SELECT | widget.id);
        }
        else if (widget.kind == DIHOS_GUI_CHECK)
        {
            Select(widget, !widget.selected);
            Queue(*widget.window, DIHOS_GUI_EVENT_CHANGE | widget.id);
        }
        else Queue(*widget.window, widget.id);
    }

    static void Submit(ktextbox_handle, const char *, void *user)
    {
        const auto &widget = *static_cast<Widget *>(user);
        Queue(*widget.window, DIHOS_GUI_EVENT_SUBMIT | widget.id);
    }

    static uint64_t ImageBytes(const kimg &image)
    {
        return (uint64_t)image.w * image.h * sizeof(*image.px);
    }

    static void Destroy(Widget &widget)
    {
        if (widget.object.idx >= 0) kgfx_obj_destroy(widget.object);
        if (widget.button.idx >= 0) kbutton_destroy(widget.button);
        if (widget.entry.idx >= 0) ktextbox_destroy(widget.entry);
        if (widget.image.px) pmem_free_pages(widget.image.px, (ImageBytes(widget.image) + 4095u) / 4096u);
        widget.window = nullptr;
    }

    void Close(Window &window)
    {
        for (auto &widget : widgets)
            if (widget.window == &window) Destroy(widget);
        for (auto &screen : screens)
            if (screen.window == &window) screen.window = nullptr;
        kgfx_obj_destroy(window.content);
        kwindow_destroy(window.handle);
        window.id = 0;
    }

    int Operate(Widget &widget, uint32_t op, const dihos_script_gui_request &req)
    {
        switch (op)
        {
        case DIHOS_GUI_SET:
            if (strlen(req.text) >= sizeof(widget.caption)) return -1;
            if (widget.entry.idx >= 0) ktextbox_set_text(widget.entry, req.text);
            else if (widget.kind == DIHOS_GUI_LABEL || widget.button.idx >= 0)
            {
                strcpy(widget.caption, req.text);
                RefreshCaption(widget);
            }
            else return -1;
            return 1;
        case DIHOS_GUI_VALUE:
        {
            const char *value = widget.entry.idx >= 0 ? ktextbox_text(widget.entry) :
                IsChoice(widget) ? (widget.selected ? "1" : "0") :
                widget.kind == DIHOS_GUI_LABEL || widget.kind == DIHOS_GUI_BUTTON ? widget.caption : nullptr;
            if (!value || strlen(value) >= req.output_cap) return -1;
            strcpy(req.output, value);
            return 1;
        }
        case DIHOS_GUI_ENABLE:
            if (widget.entry.idx < 0 && widget.button.idx < 0) return -1;
            widget.enabled = req.state != 0u;
            SetVisible(widget, Visible(widget));
            return 1;
        case DIHOS_GUI_STYLE:
            return StyleWidget(widget, req);
        case DIHOS_GUI_SELECT:
            if (!IsChoice(widget)) return -1;
            Select(widget, req.state != 0u);
            return 1;
        case DIHOS_GUI_PAINT:
            if (widget.kind != DIHOS_GUI_RECT && widget.kind != DIHOS_GUI_CIRCLE &&
                widget.kind != DIHOS_GUI_LABEL) return -1;
            kgfx_obj_set_fill(widget.object, rgb(req.color >> 16u, (req.color >> 8u) & 255u, req.color & 255u));
            return 1;
        case DIHOS_GUI_REMOVE:
        {
            auto &window = *widget.window;
            const uint32_t capacity = sizeof(window.events) / sizeof(*window.events);
            uint32_t kept = 0;
            for (uint32_t i = 0; i < window.count; ++i)
            {
                const uint32_t event = window.events[(window.head + i) % capacity];
                if ((event & DIHOS_GUI_EVENT_ID_MASK) == widget.id) continue;
                window.events[(window.head + kept++) % capacity] = event;
            }
            window.count = kept;
            Destroy(widget);
            return 1;
        }
        default:
            return -1;
        }
    }

    int CreateWidget(Window &win, uint32_t op, const dihos_script_gui_request &req,
                     const kfont *font, uint32_t id)
    {
        if (req.left > 4096u || req.top > 4096u || req.width > 4096u || req.height > 4096u) return -1;
        const uint32_t x = kwindow_ui_scale_u32(req.left), y = kwindow_ui_scale_u32(req.top);
        uint32_t w = kwindow_ui_scale_u32(req.width), h = kwindow_ui_scale_u32(req.height);
        if (op == DIHOS_GUI_CIRCLE) h = w = 2u * w + 1u;
        if (x >= win.width || y >= win.height || w > win.width - x || h > win.height - y) return -1;
        if (req.text && op != DIHOS_GUI_IMAGE && strlen(req.text) >= sizeof(Widget::caption)) return -1;
        for (auto &widget : widgets)
        {
            if (widget.window) continue;
            widget = {};
            widget.owner = this;
            widget.window = &win;
            widget.kind = op;
            widget.id = id;
            widget.enabled = true;
            widget.width = w;
            widget.height = h;
            widget.button.idx = widget.entry.idx = widget.object.idx = -1;
            const uint32_t scale = kwindow_ui_text_scale(1u);
            const auto color = rgb(req.color >> 16u, (req.color >> 8u) & 255u, req.color & 255u);
            auto parent = win.content;
            switch (op)
            {
            case DIHOS_GUI_ENTRY:
            {
                if (!w || h < ktext_line_height(font, scale, 0)) break;
                widget.entry_style = ktextbox_style_default();
                widget.entry_style.text_scale = scale;
                widget.entry = ktextbox_add_rect(x, y, w, h, 7, font, &widget.entry_style, Submit, &widget);
                if (widget.entry.idx < 0) break;
                ktextbox_set_max_len(widget.entry, sizeof(widget.caption) - 1u);
                ktextbox_set_text(widget.entry, req.text);
                const auto root = ktextbox_root(widget.entry);
                kgfx_obj_set_parent(root, parent);
                kgfx_obj_set_clip_to_parent(root, 1u);
                if (win.default_style) ApplyStyle(widget, *win.default_style, StyleWidget);
                SetVisible(widget, !win.screen);
                return 1;
            }
            case DIHOS_GUI_BUTTON:
            case DIHOS_GUI_RADIO:
            case DIHOS_GUI_CHECK:
                if (!w || !h) break;
                widget.button_style = kbutton_style_default();
                widget.button = kbutton_add_rect(x, y, w, h, 7, &widget.button_style, Click, &widget);
                if (widget.button.idx < 0) break;
                parent = kbutton_root(widget.button);
                kgfx_obj_set_parent(parent, win.content);
                kgfx_obj_set_clip_to_parent(parent, 1u);
                if (req.group) strcpy(widget.group, req.group);
                [[fallthrough]];
            case DIHOS_GUI_LABEL:
                strcpy(widget.caption, req.text);
                widget.object = kgfx_obj_add_text(font, widget.display, op == DIHOS_GUI_LABEL ? x : 0,
                    op == DIHOS_GUI_LABEL ? y : 0, 8, white, 255u, scale, 0, 0, KTEXT_ALIGN_LEFT, 1u);
                RefreshCaption(widget);
                break;
            case DIHOS_GUI_RECT:
                if (w && h) widget.object = kgfx_obj_add_rect(x, y, w, h, 4, color, 1u);
                break;
            case DIHOS_GUI_CIRCLE:
                if (w > 1u) widget.object = kgfx_obj_add_circle(x + w / 2u, y + h / 2u, w / 2u, 4, color, 1u);
                break;
            case DIHOS_GUI_IMAGE:
            {
                uint64_t loaded = 0u;
                for (const auto &other : widgets) if (other.window) loaded += ImageBytes(other.image);
                constexpr uint64_t budget = 32u * 1024u * 1024u;
                if (!w || !h || loaded >= budget || kimg_load(&widget.image, req.text) ||
                    ImageBytes(widget.image) > budget - loaded) break;
                widget.object = kgfx_obj_add_image(widget.image.px, widget.image.w, widget.image.h, x, y, widget.image.w);
                if (auto *image = kgfx_obj_ref(widget.object)) image->z = 4;
                kgfx_image_set_size(widget.object, w, h);
                kgfx_image_set_sample_mode(widget.object, KGFX_IMAGE_SAMPLE_BILINEAR);
                break;
            }
            default:
                break;
            }
            if (widget.object.idx >= 0)
            {
                kgfx_obj_set_parent(widget.object, parent);
                kgfx_obj_set_clip_to_parent(widget.object, 1u);
                if (win.default_style) ApplyStyle(widget, *win.default_style, StyleWidget);
                SetVisible(widget, !win.screen);
                return 1;
            }
            Destroy(widget);
            return -1;
        }
        return -1;
    }
};

void Terminal::EnableScriptGui()
{
    script.gui = [](void *owner, uint32_t op, const dihos_script_gui_request *request, uint32_t *result) {
        return static_cast<Terminal *>(owner)->ScriptGuiOperation(op, request, result);
    };
    script.gui_user = this;
}

bool Terminal::ScriptGuiFocused() const
{
    if (script_gui)
        for (const auto &win : script_gui->windows)
            if (win.id && kwindow_focused(win.handle)) return true;
    return false;
}

void Terminal::UpdateScriptGui()
{
    if (!script_gui) return;
    for (auto &win : script_gui->windows)
    {
        if (!win.id || win.closing) continue;
        ScriptGui::SyncBounds(win);
        if (!kwindow_close_requested(win.handle))
        {
            ScriptGui::SyncFullscreen(win);
            continue;
        }
        // Leave the widget tree intact until the script calls close or exits.
        win.closing = win.close_pending = true;
        win.count = 0;
        for (auto &widget : script_gui->widgets)
            if (widget.window == &win) ScriptGui::SetVisible(widget, false);
        kwindow_close_accept(win.handle);
        kwindow_raise(window);
    }
}

int Terminal::ScriptGuiOperation(uint32_t op, const dihos_script_gui_request *request, uint32_t *result)
{
    const uint32_t pages = (sizeof(ScriptGui) + 4095u) / 4096u;
    if (op == DIHOS_GUI_CLEANUP)
    {
        if (script_gui)
        {
            for (auto &win : script_gui->windows)
                if (win.id) script_gui->Close(win);
            pmem_free_pages(script_gui, pages);
            script_gui = nullptr;
        }
        return 1;
    }
    if (!script_gui)
    {
        if (op != DIHOS_GUI_WINDOW && op != DIHOS_GUI_DEFINE_STYLE) return -1;
        script_gui = static_cast<ScriptGui *>(pmem_alloc_pages(pages));
        if (!script_gui) return -1;
        memset(script_gui, 0, sizeof(*script_gui));
    }
    const auto &req = *request;
    if (op == DIHOS_GUI_DEFINE_STYLE)
    {
        if (script_gui_next_id == DIHOS_GUI_EVENT_ID_MASK || !req.style) return -1;
        const uint32_t id = script_gui_next_id + 1u;
        if (script_gui->DefineStyle(id, *req.style) < 0) return -1;
        *result = script_gui_next_id = id;
        return 1;
    }
    const dihos_gui_style *style = nullptr;
    if (op == DIHOS_GUI_SET_STYLE || op == DIHOS_GUI_DEFAULT_STYLE)
    {
        style = script_gui->FindStyle(req.style_id);
        if (!style) return -1;
        if (!req.handle && op == DIHOS_GUI_DEFAULT_STYLE)
        {
            script_gui->default_style = style;
            return 1;
        }
        if (op == DIHOS_GUI_SET_STYLE)
            for (auto &widget : script_gui->widgets)
                if (widget.window && widget.id == req.handle)
                {
                    ScriptGui::ApplyStyle(widget, *style, ScriptGui::StyleWidget);
                    return 1;
                }
    }
    if (op == DIHOS_GUI_SHOW) return script_gui->Show(req.handle);
    if (op >= DIHOS_GUI_SET && op <= DIHOS_GUI_STYLE)
    {
        for (auto &widget : script_gui->widgets)
            if (widget.window && widget.id == req.handle) return script_gui->Operate(widget, op, req);
        if (op != DIHOS_GUI_STYLE) return -1;
    }
    if (op == DIHOS_GUI_WINDOW)
    {
        if (script_gui_next_id == DIHOS_GUI_EVENT_ID_MASK) return -1;
        if (req.top > 8192u || req.left > 8192u || req.width > 4096u || req.height > 4096u)
            return -1;
        for (auto &win : script_gui->windows)
        {
            if (win.id) continue;
            auto style = kwindow_style_default();
            const uint32_t border = kwindow_ui_scale_u32(style.body_outline_width);
            uint32_t header = kwindow_ui_scale_u32(style.titlebar_height);
            if (header < 24u) header = 24u;
            const auto handle = kwindow_create(req.left, req.top, req.width, req.height, 32, font_ptr, req.text, &style);
            if (handle.idx < 0) return -1;
            const auto root = kwindow_root(handle);
            const auto *body = kgfx_obj_ref(root);
            if (!body || body->kind != KGFX_OBJ_RECT || body->u.rect.w <= 2u * border ||
                body->u.rect.h <= header + border)
            {
                kwindow_destroy(handle);
                return -1;
            }
            const uint32_t width = body->u.rect.w - 2u * border;
            const uint32_t height = body->u.rect.h - header - border;
            const auto content = kgfx_obj_add_rect(border, header, width, height, 3, style.body_fill, 1u);
            if (content.idx < 0 || kwindow_set_close_deferred(handle, 1u))
            {
                if (content.idx >= 0) kgfx_obj_destroy(content);
                kwindow_destroy(handle);
                return -1;
            }
            kgfx_obj_set_parent(content, root);
            kgfx_obj_set_clip_to_parent(content, 1u);
            win = {};
            win.id = ++script_gui_next_id;
            win.handle = handle;
            win.content = content;
            win.width = width;
            win.height = height;
            if (script_gui->default_style)
                script_gui->ApplyWindowDefault(win, *script_gui->default_style);
            *result = win.id;
            kwindow_raise(handle);
            return 1;
        }
        return -1;
    }

    for (auto &win : script_gui->windows)
    {
        if (win.id != req.handle) continue;
        if (op == DIHOS_GUI_CLOSE)
        {
            script_gui->Close(win);
            return 1;
        }
        ScriptGui::SyncBounds(win);
        if (op == DIHOS_GUI_WAIT)
        {
            if (win.close_pending)
            {
                win.close_pending = false;
                *result = 0u;
                return 1;
            }
            if (win.closing) return -1;
            if (!win.count) return 0;
            *result = win.events[win.head];
            win.head = (win.head + 1u) % (sizeof(win.events) / sizeof(*win.events));
            --win.count;
            return 1;
        }
        if (win.closing) return -1;
        if (op == DIHOS_GUI_TITLE)
        {
            kwindow_set_title(win.handle, req.text);
            return 1;
        }
        if (op == DIHOS_GUI_STYLE) return ScriptGui::StyleWindow(win, req);
        if (op == DIHOS_GUI_SET_STYLE)
        {
            ScriptGui::ApplyStyle(win, *style, ScriptGui::StyleWindow);
            return 1;
        }
        if (op == DIHOS_GUI_DEFAULT_STYLE)
        {
            script_gui->ApplyWindowDefault(win, *style);
            return 1;
        }
        if (op == DIHOS_GUI_FULLSCREEN)
        {
            if (kwindow_set_fullscreen(win.handle, req.state)) return -1;
            ScriptGui::SyncBounds(win);
            ScriptGui::SyncFullscreen(win);
            return 1;
        }
        if (script_gui_next_id == DIHOS_GUI_EVENT_ID_MASK) return -1;
        const uint32_t id = script_gui_next_id + 1u;
        const int rc = op == DIHOS_GUI_SCREEN ? script_gui->DefineScreen(win, id, req)
                                              : script_gui->CreateWidget(win, op, req, font_ptr, id);
        if (rc > 0)
        {
            script_gui_next_id = id;
            *result = id;
        }
        return rc;
    }
    return -1;
}
