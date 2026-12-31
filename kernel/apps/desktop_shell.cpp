#include "apps/desktop_shell_api.h"
#include <stddef.h>
#include "apps/file_explorer_api.h"
#include "picker_paths.hpp"
#include "apps/sacx_runtime.h"
#include "apps/task_manager_api.h"
#include "apps/text_editor_api.h"
#include "system/kclipboard.h"
#include "shell/dihos_shell.h"
#include "terminal/terminal_api.h"

extern "C"
{
#include "kwrappers/colors.h"
#include "kwrappers/kbutton.h"
#include "kwrappers/ktextbox.h"
#include "memory/pmem.h"
#include "system/cpu_info.h"
#include "system/smp.h"
#include "kwrappers/kfile.h"
#include "kwrappers/kgfx.h"
#include "kwrappers/kimg.h"
#include "kwrappers/kinput.h"
#include "kwrappers/kmouse.h"
#include "kwrappers/kui_scroll.h"
#include "net/knet_link.h"
#include "kwrappers/ktext.h"
#include "kwrappers/kwindow.h"
#include "kwrappers/string.h"
#include "gpu/gpu_compositor.h"
#include "system/dihos_time.h"
#include "system/ui_theme.h"
#include "process/dihos_user_runtime.h"
}

#include "kwrappers/kui_list.hpp"
#include "kwrappers/kui_controls.hpp"
#include "kwrappers/kui_dialog.hpp"
#include "desktop_handlers.h"
#include "desktop_brightness.h"
#include "ui_icons.hpp"
#include "apps/sacx_resources.hpp"

static const kimg *ui_icon_asset(UiIcon id);

namespace session {
    static void power_menu();
    static void lock();
    static void new_profile();
    static void manage();
    static void review_power(bool restart,bool signout);
    static void switch_user();
}

namespace
{
    static const char *kWallpaperPath = "0:/OS/System/Images/bgpaper.jpg";
    static const char *kWallpaperFallbackA = "0:/OS/System/Images/wallpaper.jpg";
    static const char *kWallpaperFallbackB = "0:/OS/System/Images/bgpaper.bmp";

    static constexpr kcolor rgb(uint8_t r, uint8_t g, uint8_t b)
    {
        kcolor c = {r, g, b};
        return c;
    }

    static void copy_text(char *dst, uint32_t cap, const char *src)
    {
        uint32_t i = 0;

        if (!dst || cap == 0u)
            return;

        if (!src)
            src = "";

        while (src[i] && i + 1u < cap)
        {
            dst[i] = src[i];
            ++i;
        }

        dst[i] = 0;
    }

    static uint64_t fps_counter_now(void)
    {
#if defined(__aarch64__)
        uint64_t value;
        __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(value));
        return value;
#else
        return dihos_time_monotonic_ms();
#endif
    }

    static uint64_t fps_counter_frequency(void)
    {
#if defined(__aarch64__)
        uint64_t value;
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
        return value;
#else
        return 1000u;
#endif
    }

    static uint64_t visible_presented_frame_count(void)
    {
        return gpu_compositor_core_ready() ?
            gpu_compositor_presented_frame_count() :
            kgfx_rendered_frame_count();
    }

    static void append_text(char *dst, uint32_t cap, uint32_t *pos, const char *src)
    {
        while (src && *src && *pos + 1u < cap)
            dst[(*pos)++] = *src++;
    }

    static void append_decimal(char *dst, uint32_t cap, uint32_t *pos, uint64_t value)
    {
        char reversed[20];
        uint32_t count = 0u;
        do
        {
            reversed[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        } while (value && count < sizeof(reversed));
        while (count && *pos + 1u < cap)
            dst[(*pos)++] = reversed[--count];
    }

    static void format_perf(char *dst, uint32_t cap, uint64_t fps_tenths,
                            uint64_t cpu_us, uint64_t compose_us, uint64_t present_us)
    {
        uint32_t pos = 0u;
        if (!dst || cap == 0u)
            return;
        append_text(dst, cap, &pos, "FPS ");
        append_decimal(dst, cap, &pos, fps_tenths / 10u);
        append_text(dst, cap, &pos, ".");
        append_decimal(dst, cap, &pos, fps_tenths % 10u);
        append_text(dst, cap, &pos, "  CPU ");
        append_decimal(dst, cap, &pos, cpu_us / 1000u);
        append_text(dst, cap, &pos, ".");
        append_decimal(dst, cap, &pos, (cpu_us % 1000u) / 100u);
        append_text(dst, cap, &pos, "ms  Compose ");
        append_decimal(dst, cap, &pos, compose_us / 1000u);
        append_text(dst, cap, &pos, ".");
        append_decimal(dst, cap, &pos, (compose_us % 1000u) / 100u);
        append_text(dst, cap, &pos, "ms  Present ");
        append_decimal(dst, cap, &pos, present_us / 1000u);
        append_text(dst, cap, &pos, ".");
        append_decimal(dst, cap, &pos, (present_us % 1000u) / 100u);
        append_text(dst, cap, &pos, "ms");
        dst[pos < cap ? pos : cap - 1u] = 0;
    }

    // Keep desktop icon allocations bounded even if an app ships a wallpaper-sized BMP.
    static bool dock_icon_size(const char *path,unsigned exact=0)
    {
        KFile file;
        if (kfile_open(&file,path,KFILE_READ)) return false;
        uint8_t header[26] = {};
        uint32_t read = 0;
        bool ok = !kfile_read(&file,header,sizeof(header),&read) && read == sizeof(header);
        kfile_close(&file);
        auto field = [&](unsigned i) {
            return (uint32_t)header[i] | ((uint32_t)header[i+1]<<8) |
                   ((uint32_t)header[i+2]<<16) | ((uint32_t)header[i+3]<<24);
        };
        int32_t height = (int32_t)field(22);
        if(exact)return ok && header[0]=='B' && header[1]=='M' && field(18)==exact &&
            (height==(int)exact || height==-(int)exact);
        return ok && field(18) && field(18) <= 256 && height && height >= -256 && height <= 256;
    }

    static int load_first_bmp(kimg *out, const char *a, const char *b, const char *c)
    {
        if (out && a && dock_icon_size(a) && kimg_load_bmp_flags(out, a, KIMG_BMP_FLAG_MAGENTA_TRANSPARENT) == 0)
            return 0;
        if (out && b && dock_icon_size(b) && kimg_load_bmp_flags(out, b, KIMG_BMP_FLAG_MAGENTA_TRANSPARENT) == 0)
            return 0;
        if (out && c && dock_icon_size(c) && kimg_load_bmp_flags(out, c, KIMG_BMP_FLAG_MAGENTA_TRANSPARENT) == 0)
            return 0;
        return -1;
    }

    static int try_load_wallpaper(kimg *out, const char *path)
    {
        KFile probe;

        if (!out || !path)
            return -1;

        terminal_print_inline("desktop: wallpaper try ");
        terminal_print(path);

        if (kfile_open(&probe, path, KFILE_READ) == 0)
        {
            terminal_print_inline("desktop: wallpaper file size=");
            terminal_print_inline_hex64(kfile_size(&probe));
            terminal_print("");
            kfile_close(&probe);
        }
        else
        {
            terminal_print_inline("desktop: wallpaper open failed rc=");
            terminal_print_inline_hex32((uint32_t)kfile_last_result());
            terminal_print("");
        }

        terminal_boot_progress("desktop: wallpaper file probe finished; loading image");
        if (kimg_load(out, path) == 0)
        {
            terminal_print_inline("desktop: wallpaper loaded w=");
            terminal_print_inline_hex32(out->w);
            terminal_print_inline(" h=");
            terminal_print_inline_hex32(out->h);
            terminal_print("");
            return 0;
        }

        terminal_warn("desktop: wallpaper path failed");
        return -1;
    }

    #include "desktop_shell_controls.inc"
    #include "desktop_dock_model.h"
    #include "desktop_settings_values.h"
    #include "desktop_accent.h"
    #include "desktop_settings_search.h"
    #include "desktop_history.h"
    #include "desktop_preferences.h"
    #include "desktop_switcher.h"
    #include "desktop_grid.h"
    #include "desktop_startup.h"
    #include "desktop_behaviour.h"
    #include "desktop_recent.h"
    #include "desktop_storage.inc"
    #include "desktop_find.h"
    #include "desktop_alerts.h"
    static AlertLog alerts;
    static RecentItems recent;

    class DesktopShell
    {
    public:
        void Init(const kfont *font);
        void Update();
        void HandleLauncherInput();
        bool OverviewFrame();
        void RefreshDesktop(){desk_.refresh=true;}
        bool OpenAssociated(const char *path,bool choose);
        int DropFile(const char *path,int x,int y,bool released,bool directory);
        void Status(const char *text){if(initialized_)ShowDesktopNumber(text,false);}
        int Offset() const {return appearance_.prefs.offset;}
        void SetFpsVisible(uint8_t visible);
        uint8_t FpsVisible() const { return fps_visible_; }
        kgfx_obj_handle FpsLabel() const { return fps_label_; }
        uint32_t CollectGpuForegroundRoots(kgfx_obj_handle *out_roots,
                                           uint32_t capacity) const;

    private:
        struct DockSlot
        {
            DesktopControl control;
            kgfx_obj_handle image, indicator, badge, number;
            char digits[2];
            kwindow_handle target;
            uint32_t key, icon_key, catalog;
            bool running, minimize;
            char label[96];
        };

        void CreateWallpaper(void);
        enum DeskKind {Bin,Shortcut,Folder,Document};
        struct DeskItem {DeskKind kind;int app;char name[256];};
        struct DeskTile {
            kgfx_obj_handle base,icon,badge,mark,caption,shadow;
            char label[96],glyph[8];
        };
        struct DeskState {
            DeskLayout layout;
            DeskGrid grid;
            DeskItem items[48];
            DeskTile tiles[48];
            int cells[48],count,hover,anchor,last,down_x,down_y,edge,bar,screen_w,screen_h;
            uint32_t ids[48],last_click;
            uint64_t selected,prior;
            bool ready,tracking,drag,overflow,files_open,refresh,ctrl;
            uint8_t buttons;
            kgfx_obj_handle marquee;
            kwindow_handle menu;
            DesktopControl options[9];
            kgfx_obj_handle hints[9],warning;
            sacx_ui_menu_search search;
            sacx_ui_hover tooltip;
            int commands[9],target,mx,my,page,menu_cursor,menu_count,menu_mode,cursor;
            uint64_t power_confirm_after;
            char labels[9][96];
            RecentItem recent_rows[3];
            kimg art[3];
            uint32_t drag_pin,dock_key,dock_app;
            bool suppress_click;
            kwindow_handle dock_window,preview_window;
            kgfx_obj_handle preview,preview_image,preview_title;
            uint32_t preview_pixels[180*108];
            uint64_t preview_version,due;
            char title[96];
        } desk_;
        bool DockInput(const kmouse_state &m,int pressed);
        DesktopControl spacing_,direction_;
        void InitDesk();
        void ScanDesk();
        void DrawDesk();
        void SaveDesk();
        void DeskInput();
        bool DeskKeys();
        DesktopControl startup_button_;
        StartupList startup_,startup_stage_;
        int startup_queue_[StartupList::Limit];
        unsigned startup_next_,startup_count_;
        uint64_t startup_due_;
        void LoadStartup();
        void RunStartup(uint64_t now);
        void ToggleStartup(const char *id);
        int StartupIndex(const char *id) const;
        void DeskMenu(int mode);
        void MenuFocus(int row);
        void PowerMenu();
        DesktopControl profiles_button_;
        void DeskOpen(int index);
        void DeskAction(int command);
        void DeskTransfer(int target);
        void DeskLayoutChange(bool spacing);
        static void DeskClick(kbutton_handle,void *);
        bool RefreshWallpaper();
        bool SwapWallpaper(const char *path,bool preserve);
        void AdvanceWallpaper(bool manual);
        void UpdateDockReveal(uint64_t now);
        DockReveal reveal_;
        uint64_t slide_due_;
        char slide_source_[256],slide_cursor_[256];
        uint8_t slide_period_;
        DesktopControl hide_dock_,rotate_,next_slide_;
        static void WallpaperPicked(int accepted, const char *path, const char *friendly, void *user);
        void CreateTaskbar(void);
        void Layout(void);

        void UpdateFps(void);
        void SetObjectVisible(kgfx_obj_handle handle, uint8_t visible);

        enum Palette {Normal,Search,History,Chooser};
        char choice_path_[256],choice_title_[96],choice_mode_[64];
        bool remember_choice_;
        void FindHandlers();
        void UseHandler(unsigned app);
        bool LaunchHandler(DesktopEntry &app,const char *path);
        Palette palette_;
        DesktopFind find_;
        void ToggleLauncher(bool windows = false,Palette palette=Normal);
        void LauncherPage(bool windows,Palette palette);
        void ChangeTab(unsigned tab);
        void ClearHistory(bool clipboard,bool accept);
        void StartFind();
        void OpenFound(unsigned index);
        void UpdateFind();
        void RefreshLauncher();
        void PlacePanel(kwindow_handle panel, bool start);
        void UpdateSettings();
        void LayoutSettings(bool refill);
        void PreviewFields(bool automatic=false);
        bool FieldsChanged() const;
        char applied_[6][17], observed_[6][17];
        uint64_t preview_at_;
        void RefreshDevice();
        static void SubmitField(ktextbox_handle, const char *, void *);
        static constexpr unsigned home_page=15, effects_page=16, accent_page=17, kPages=18;
        AccentPad accent_pad_;
        kgfx_obj_handle accent_image_;
        void PollAccent();
        void ApplyAccent();
        void ReadAccent();
        DesktopControl reduce_motion_, corners_, shadows_, blur_;
        void PreviewEffects();
        DesktopControl home_cards_[6];
        kgfx_obj_handle home_details_[6];
        KuiProgress home_usage_[2],preview_time_;
        char home_values_[6][96];
        uint64_t home_refresh_;
        ktextbox_handle finder_;
        ktextbox_handle ListBox() const { return page_==home_page ? finder_ : search_; }
        bool HomeResults() const { return page_==home_page && filter_[0]; }
        void LayoutHome(int left,int top,int width,int step,int pad,const sacx_theme &t);
        void RefreshHome();
        void FocusFinder();
        uint32_t saved_first_, saved_cursor_;
        static constexpr unsigned visible_apps = 6;
        DesktopControl app_rows_[visible_apps+1], back_, reverse_, format_, open_files_;
        KuiList settings_list_;
        DesktopControl smooth_, mouse_reset_;
        KuiToggle marks_[11];
        KuiSlider sliders_[6];
        unsigned slider_drag_,choice_field_;
        bool slider_down_;
        sacx_ui_choice choice_;
        DesktopControl options_[5];
        bool DockChoice(kbutton_handle button);
        unsigned DockValue(unsigned field);
        const char *DockLabel(unsigned field);
        static const char *DockOption(unsigned field,unsigned index);
        bool ChoiceKeys();
        bool ChoiceHit();
        void PollSliders();
        ktextbox_handle search_;
        SettingsResult filtered_[kCatalogCapacity+settings_destinations_count];
        uint32_t app_cursor_, pick_page_;
        char filter_[48], range_[64], app_names_[visible_apps+1][100];
        SettingsHistory history_;
        DesktopControl forward_;
        void ShowPage(unsigned page,int travel=0);
        void FilterApps();
        void LayoutApps();
        void PollApps();
        bool AppKeys();
        void ChooseApp(unsigned result);
        void RefreshServices();
        void PreviewSystem();
        unsigned EditCount() const;
        int app_left_, app_top_, app_width_, app_step_, app_height_, app_track_width_;

        DesktopControl sections_[kPages], scope_, preview_;
        DesktopControl *navigation_[32];
        unsigned nav_count_, page_, settings_w_, settings_h_;
        bool app_scope_;
        uint64_t device_refresh_;
        kgfx_obj_handle heading_, subtitle_, feedback_, rail_, rows_[6], chips_[6];
        ktextbox_handle edits_[6];
        char row_text_[6][96], scope_label_[112];
        const char *field_error_;
        void HandlePanelNavigation();
        void ConfirmLayout(bool keep);
        uint32_t BarThickness() const;
        bool AddApp(DesktopApp app, const char *name, const char *path);
        void ScanPrograms(const char *path, uint32_t depth);
        void LoadAddedApps();
        void UpdateRunningApps();
        void UpdateClock();
        static void AddPackagePicked(int accepted, const char *path, const char *friendly, void *user);
        static void ImportProfile(int accepted, const char *path, const char *friendly, void *user);
        static void ExportProfile(int accepted, const char *path, const char *friendly, void *user);
        void ActivateResult(uint32_t result);
        void OpenSettings();
        void OpenStatus(bool notifications);
        void OpenCalendar();
        void UpdateCalendar();
        void HidePopups();
        kbutton_style PopupStyle(bool selected=false) const
        {
            auto style=selected?active_style_:button_style_;
            // The panel already contributes the user's tint. Keep the
            // backdrop visible through rows without fading their labels.
            if(ui_visuals.opacity<100 && !appearance_.contrast){
                style.alpha=selected?144:62;
                style.outline_alpha=selected?255:150;
            }
            return style;
        }
        bool PopupInput();
        bool SwitchInput();
        bool DesktopShortcut();
        void ShowDesktopNumber(const char *prefix,bool number=true);
        kgfx_obj_handle desktop_hud_,desktop_label_;
        kgfx_obj_handle dimmer_;
        DesktopBrightness brightness_;
        unsigned desktop_seen_;
        uint64_t desktop_until_;
        char desktop_text_[64];
        void DrawSwitcher();
        desktop_switcher switcher_;
        kgfx_obj_handle switch_root_,switch_caption_;
        char switch_title_[192];
        uint64_t switch_refresh_;
        struct SwitchCard {
            kgfx_obj_handle frame,image,label;
            kwindow_handle target;
            uint64_t version;
            uint32_t pixels[180*108];
            char title[96];
        } switch_cards_[3];
        struct Overview {
            kgfx_obj_handle root,heading,ghost;
            struct Tile {kgfx_obj_handle frame,label; char text[48];} tiles[14];
            SwitchCard cards[6];
            kwindow_handle items[64],anchor,held;
            unsigned count,selected,assist,desktop;
            int pressed,x,y;
            bool active,down,drag,editing,wait_release;
            char names[KWIN_DESKTOP_LIMIT][19],edit[19],title[128];
            uint64_t refresh;
        } view_;
        bool pending_gui;
        void DrawOverview(const kmouse_state &m);
        void CloseOverview();
        void CloseDesktop();
        void OverviewWindows();
        void UpdateSnapPicker(const kmouse_state &mouse);
        static void SnapClick(kbutton_handle button,void *user);
        kwindow_handle picker_,pick_target_;
        DesktopControl snap_choices_[6];
        uint64_t pick_deadline_;
        kwindow_handle calendar_;
        DesktopControl quick_network_, quick_mouse_, clear_alerts_, app_styles_, session_button_;
        DesktopControl clock_button_, month_back_, month_next_, today_, date_settings_;
        kgfx_obj_handle dates_[42], month_title_;
        char date_text_[42][3], month_text_[48];
        int month_shift_;
        uint8_t popup_buttons_;
        void RefreshAlerts();
        void AlertClick(kbutton_handle button);
        kwindow_handle OpenPanel(const char *title, uint32_t height);
        DesktopControl PanelRow(kwindow_handle window, int32_t y, const char *label,
                                kbutton_on_click_fn action,UiIcon icon=UiIcon::none);
        void ApplyAppearance();
        void LoadAppearance();
        void SaveAppearance();
        struct DesktopAppearance;
        static bool ReadAppearance(const char *path, DesktopAppearance &out);
        static bool WriteAppearance(const char *path, const DesktopAppearance &appearance);
        static void LauncherClick(kbutton_handle button, void *user);
        static void SettingsClick(kbutton_handle button, void *user);
        static void StatusClick(kbutton_handle button, void *user);



    private:
        uint8_t initialized_;
        const kfont *font_;
        uint32_t last_screen_w_;
        uint32_t last_screen_h_;
        kgfx_obj_handle wallpaper_frame_;
        kgfx_obj_handle wallpaper_image_;
        kimg wallpaper_;
        kimg custom_wallpaper_;
        char loaded_wallpaper_path_[256];
        uint8_t wallpaper_loaded_;
        kgfx_obj_handle taskbar_;
        kgfx_obj_handle fps_label_;
        char fps_text_[128];
        uint64_t fps_last_counter_;
        uint64_t fps_last_frame_count_;
        uint8_t fps_visible_;
        static constexpr uint32_t kDockCapacity = 20;
        DockSlot dock_[kDockCapacity];
        uint64_t dock_poll_;
        DesktopControl mode_button_, group_button_, pin_button_, align_button_;
        uint32_t DockPin(uint32_t key) const;
        void LaunchEntry(DesktopEntry &entry);
        void LayoutDock(bool vertical, uint32_t bar);
        void LoadDockIcon(DesktopEntry &entry);
        void PlaceAppIcon(DesktopControl &row,DesktopEntry *entry,const kimg *asset=nullptr);
        static void DockClick(kbutton_handle button, void *user);
        kbutton_style button_style_;
        kbutton_style active_style_;
        DesktopControl launcher_button_;
        DesktopControl windows_button_;
        bool show_windows_;
        kwindow_handle listed_windows_[kCatalogCapacity];
        DesktopControl quick_button_;
        DesktopControl notifications_button_;
        char alert_count_[16];
        kwindow_handle launcher_;
        kwindow_handle settings_;
        kwindow_handle quick_;
        kwindow_handle notifications_;
        DesktopControl launcher_rows_[kLauncherRows+1];
        DesktopTabs<4> launcher_tabs_;
        DesktopTabs<3> alert_tabs_;
        DesktopConfirm clip_clear_,alert_clear_;
        int launcher_footer_y_;
        KuiList launcher_list_;
        DesktopControl add_app_button_;
        DesktopControl import_button_;
        DesktopControl export_button_;
        DesktopControl wallpaper_button_;
        DesktopControl fit_button_;
        char clock_label_[12];
        uint64_t clock_minute_;
        uint64_t next_task_poll_;
        uint32_t settings_focus_;
        uint32_t quick_focus_;
        kgfx_obj_handle launcher_query_label_, launcher_heading_, launcher_footer_;
        char launcher_labels_[kLauncherRows+1][128], launcher_range_[64];
        uint64_t windows_refresh_;
        DesktopEntry catalog_[kCatalogCapacity];
        uint32_t catalog_count_;
        uint32_t results_[kCatalogCapacity];
        uint32_t matches_;
        uint32_t selected_;
        uint32_t first_result_;
        char query_[40];
        char query_label_[76];
        DesktopControl accent_button_;
        DesktopControl contrast_button_;
        DesktopControl reset_button_;
        DesktopControl save_button_;
        DesktopControl edge_button_;
        DesktopControl size_button_;
        DesktopControl keep_button_;
        DesktopControl revert_button_;
        DesktopControl fps_button_;
        DesktopControl settings_button_;
        DesktopControl policy_button_, override_button_;
        uint32_t theme_index_;

        void EnsureCatalog();
        ui_theme_rule *ThemeRule(bool create);
        struct DesktopAppearance
        {
            uint8_t version;
            uint8_t accent;
            uint8_t contrast;
            uint8_t edge;
            uint8_t bar_size;
            uint8_t wallpaper_fit;
            char wallpaper[256];
            ui_theme_rule rules[UI_THEME_RULES];
            uint8_t dock_mode, ungroup, alignment, options;
            uint32_t pins[16];
            ui_personalisation custom;
            DesktopPreferences prefs;
            ui_effects effects;
        };
        DesktopAppearance appearance_;
        DesktopAppearance previous_appearance_;
        uint64_t confirm_deadline_;
        char keep_label_[48];
        static constexpr uint32_t kNoticeCount = 5u;
        unsigned alert_page_,alert_revision_,alert_row_;
        AlertView alert_view_;
        DesktopControl mark_[kNoticeCount];
        DesktopControl notice_rows_[kNoticeCount],dismiss_[kNoticeCount],older_,newer_,read_all_;
        char notice_text_[kNoticeCount][128];
    };

    static DesktopShell g_desktop_shell = {};

    void DesktopShell::Init(const kfont *font)
    {
        if (initialized_)
            return;

        font_ = font;
        last_screen_w_ = 0u;
        last_screen_h_ = 0u;
        wallpaper_frame_.idx = -1;
        wallpaper_image_.idx = -1;
        wallpaper_loaded_ = 0u;
        kimg_zero(&wallpaper_);


        fps_label_.idx = -1;
        copy_text(fps_text_, sizeof(fps_text_), "FPS: --");
        fps_last_counter_ = 0u;
        fps_last_frame_count_ = 0u;
        fps_visible_ = 0u;

        button_style_ = kbutton_style_default();
        button_style_.fill = rgb(28, 33, 45);
        button_style_.hover_fill = rgb(44, 54, 72);
        button_style_.pressed_fill = rgb(58, 74, 98);
        button_style_.outline = rgb(102, 120, 156);
        button_style_.outline_alpha = 255u;
        button_style_.outline_width = 1u;
        button_style_.alpha = 255u;
        button_style_.theme_role = KBUTTON_STANDARD;

        active_style_ = button_style_;
        active_style_.theme_role = KBUTTON_SELECTED;
        active_style_.fill = rgb(44, 74, 120);
        active_style_.hover_fill = rgb(60, 92, 146);
        active_style_.pressed_fill = rgb(76, 110, 168);
        active_style_.outline = rgb(155, 208, 255);

        launcher_.idx = settings_.idx = quick_.idx = notifications_.idx = calendar_.idx = -1;
        picker_.idx=pick_target_.idx=-1;
        desk_.menu.idx=-1;
        switch_root_.idx=-1;
        view_.root.idx=-1;
        desktop_hud_.idx=desktop_label_.idx=-1;
        dimmer_.idx=-1;
        brightness_.percent=100;
        desktop_seen_=kwindow_desktop_current();
        desktop_until_=0;
        appearance_ = {};
        appearance_.version = 14u;
        appearance_.accent = UI_DEFAULT_ACCENT;
        appearance_.effects=ui_effects_default();
        ui_effects_toggle_blur(&appearance_.effects);
        LoadAppearance();
        CreateWallpaper();
        CreateTaskbar();
        clock_minute_ = ~(uint64_t)0;
        copy_text(clock_label_, sizeof(clock_label_), "--:--");
        ApplyAppearance();
        if (font_)
            fps_label_ = kgfx_obj_add_text(font_, fps_text_, 0, 0, 10000,
                                           rgb(255, 255, 255), 255u,
                                           kwindow_ui_text_scale(1u), 0, 0,
                                           KTEXT_ALIGN_RIGHT, 0u);
        SetObjectVisible(fps_label_, fps_visible_);
        Layout();
        dock_poll_ = 0;
        if(font_){InitDesk();LoadStartup();}
        initialized_ = 1u;
    }

    void DesktopShell::CreateWallpaper(void)
    {
        wallpaper_frame_ = kgfx_obj_add_rect(0, 0, 1, 1, -200, rgb(10, 13, 18), 1);
        kgfx_obj_ref(wallpaper_frame_)->outline_width = 0u;
        kgfx_obj_ref(wallpaper_frame_)->alpha = 255u;

        if (try_load_wallpaper(&wallpaper_, kWallpaperPath) != 0 &&
            try_load_wallpaper(&wallpaper_, kWallpaperFallbackA) != 0 &&
            try_load_wallpaper(&wallpaper_, kWallpaperFallbackB) != 0)
        {
            terminal_warn("desktop: wallpaper load failed");
        }
        else
        {
            wallpaper_loaded_ = 1u;
            terminal_success("desktop: wallpaper ready");
            wallpaper_image_ = kgfx_obj_add_image(wallpaper_.px, wallpaper_.w, wallpaper_.h, 0, 0, wallpaper_.w);
            kgfx_obj_set_parent(wallpaper_image_, wallpaper_frame_);
            kgfx_obj_set_clip_to_parent(wallpaper_image_, 1u);
            kgfx_image_set_sample_mode(wallpaper_image_, KGFX_IMAGE_SAMPLE_BILINEAR);
            kgfx_obj_ref(wallpaper_image_)->z = 1;
        }
    }

    void DesktopShell::CreateTaskbar(void)
    {
        taskbar_ = kgfx_obj_add_rect(0, 0, 1, 1, 900000, rgb(16, 20, 29), 1);
        kwindow_register_dock(taskbar_);
        kgfx_obj_ref(taskbar_)->alpha = 228u;
        kgfx_obj_ref(taskbar_)->outline = rgb(90, 106, 137);
        kgfx_obj_ref(taskbar_)->outline_width = 1u;
        launcher_button_ = desktop_control(taskbar_, font_, button_style_, LauncherClick, this);
        windows_button_ = desktop_control(taskbar_, font_, button_style_, LauncherClick, this);
        clock_button_ = desktop_control(taskbar_, font_, button_style_, StatusClick, this);
        quick_button_ = desktop_control(taskbar_, font_, button_style_, StatusClick, this);
        notifications_button_ = desktop_control(taskbar_, font_, button_style_, StatusClick, this);

        EnsureCatalog();
        ScanPrograms("0:/OS/System/Programs/", 1u);
        for (auto &slot : dock_)
        {
            slot.control = desktop_control(taskbar_, font_, button_style_, DockClick, this);
            slot.image.idx = -1;
            slot.indicator = kgfx_obj_add_rect(0,0,1,1,3,active_style_.outline,0);
            kgfx_obj_set_parent(slot.indicator,kbutton_root(slot.control.button));
            kgfx_obj_set_clip_to_parent(slot.indicator,1);
            slot.badge=kgfx_obj_add_rect(0,0,1,1,5,rgb(181,40,72),0);
            kgfx_obj_set_parent(slot.badge,kbutton_root(slot.control.button));
            kgfx_obj_set_clip_to_parent(slot.badge,1);
            slot.number=kgfx_obj_add_text(font_,"",0,0,1,white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_CENTER,1);
            kgfx_obj_set_parent(slot.number,slot.badge);
            kgfx_obj_set_clip_to_parent(slot.number,1);
            SetObjectVisible(kbutton_root(slot.control.button), 0);
        }
    }

    void DesktopShell::SetObjectVisible(kgfx_obj_handle handle, uint8_t visible)
    {
        kgfx_obj *obj = kgfx_obj_ref(handle);
        if (obj)
            obj->visible = visible ? 1u : 0u;
    }



    void DesktopShell::Layout(void)
    {
        const kfb *fb = kgfx_info();
        uint32_t screen_w = 0u;
        uint32_t screen_h = 0u;
        uint32_t bar_h = BarThickness();


        if (!fb)
            return;
        if (bar_h < 24u)
            bar_h = 24u;


        screen_w = fb->width;
        screen_h = fb->height;
        last_screen_w_ = screen_w;
        last_screen_h_ = screen_h;
        const bool vertical = appearance_.edge >= 2u;
        const uint32_t left = appearance_.edge == 2u ? bar_h : 0u;
        const uint32_t right = appearance_.edge == 3u ? bar_h : 0u;
        const uint32_t top = appearance_.edge == 1u ? bar_h : 0u;
        const uint32_t bottom = appearance_.edge == 0u ? bar_h : 0u;
        // Keep maximised and snapped windows stable while the dock overlays them.
        if(appearance_.options&1)kwindow_set_work_area_insets(0,0,0,0);
        else kwindow_set_work_area_insets(left, top, right, bottom);

        if (kgfx_obj_ref(wallpaper_frame_) && kgfx_obj_ref(wallpaper_frame_)->kind == KGFX_OBJ_RECT)
        {
            kgfx_obj_ref(wallpaper_frame_)->u.rect.x = 0;
            kgfx_obj_ref(wallpaper_frame_)->u.rect.y = 0;
            kgfx_obj_ref(wallpaper_frame_)->u.rect.w = screen_w;
            kgfx_obj_ref(wallpaper_frame_)->u.rect.h = screen_h;
        }

        if (wallpaper_loaded_ && wallpaper_image_.idx >= 0)
        {
            kgfx_obj *image = kgfx_obj_ref(wallpaper_image_);
            uint32_t draw_w = screen_w;
            uint32_t draw_h = screen_h;

            if (image && image->kind == KGFX_OBJ_IMAGE && image->u.image.src_w && image->u.image.src_h)
            {
                const uint32_t src_w = image->u.image.src_w;
                const uint32_t src_h = image->u.image.src_h;
                if (appearance_.wallpaper_fit < 2u)
                {
                    const uint64_t scale_w = ((uint64_t)screen_w * 1000ull) / src_w;
                    const uint64_t scale_h = ((uint64_t)screen_h * 1000ull) / src_h;
                    const bool wider = scale_w > scale_h;
                    const uint64_t scale = wider == (appearance_.wallpaper_fit == 0u) ? scale_w : scale_h;
                    draw_w = (uint32_t)(((uint64_t)src_w * scale) / 1000ull);
                    draw_h = (uint32_t)(((uint64_t)src_h * scale) / 1000ull);
                }
                if (draw_w == 0u)
                    draw_w = 1u;
                if (draw_h == 0u)
                    draw_h = 1u;

                image->u.image.w = draw_w;
                image->u.image.h = draw_h;
                image->u.image.x = ((int32_t)screen_w - (int32_t)draw_w) / 2;
                image->u.image.y = ((int32_t)screen_h - (int32_t)draw_h) / 2;
            }
        }

        if (kgfx_obj_ref(taskbar_) && kgfx_obj_ref(taskbar_)->kind == KGFX_OBJ_RECT)
        {
            kgfx_obj_ref(taskbar_)->u.rect.x = right ? (int32_t)(screen_w - bar_h) : 0;
            kgfx_obj_ref(taskbar_)->u.rect.y = bottom ? (int32_t)(screen_h - bar_h) : 0;
            kgfx_obj_ref(taskbar_)->u.rect.w = vertical ? bar_h : screen_w;
            kgfx_obj_ref(taskbar_)->u.rect.h = vertical ? screen_h : bar_h;
        }

        LayoutDock(vertical, bar_h);
        PlacePanel(launcher_, !show_windows_);
        PlacePanel(calendar_, false);
        PlacePanel(quick_, false);
        PlacePanel(notifications_, false);

        if (fps_label_.idx >= 0)
        {
            kgfx_obj *fps = kgfx_obj_ref(fps_label_);
            if (fps && fps->kind == KGFX_OBJ_TEXT)
            {
                fps->u.text.x = (int32_t)screen_w - kwindow_ui_scale_i32(12);
                fps->u.text.y = kwindow_ui_scale_i32(10);
                fps->u.text.scale = kwindow_ui_text_scale(1u);
            }
        }
    }



    void DesktopShell::Update()
    {
        const kfb *fb = kgfx_info();

        if (!initialized_ || !fb)
            return;

        if (fb->width != last_screen_w_ || fb->height != last_screen_h_)
            Layout();

        ui_frame_ms=(uint32_t)dihos_time_monotonic_ms();
        kwindow_flush_bounds();
        if(desk_.ready){
            bool showing=file_explorer_visible()!=0;
            if(desk_.files_open && !showing)desk_.refresh=true;
            desk_.files_open=showing;
            if(!desk_.tracking && !kwindow_visible(desk_.menu) &&
               (desk_.refresh || desk_.edge!=appearance_.edge || desk_.bar!=(int)BarThickness() ||
                desk_.screen_w!=(int)fb->width || desk_.screen_h!=(int)fb->height))ScanDesk();
        }
        UpdateSettings();
        UpdateClock();
        UpdateRunningApps();
        if(alert_revision_!=alerts.revision && !kmouse_buttons())RefreshAlerts();
        const uint64_t now = dihos_time_monotonic_ms();
        if(startup_next_<startup_count_)RunStartup(now);
        UpdateDockReveal(now);
        UpdateFind();
        if(slide_due_ && now>=slide_due_ && !confirm_deadline_ && !kmouse_buttons() &&
           !switcher_.active && !file_explorer_dialog_active() && !kgfx_gpu_ui_busy())
            AdvanceWallpaper(false);
        if(desktop_seen_!=kwindow_desktop_current())ShowDesktopNumber("Desktop ");
        if(desktop_until_ && now>=desktop_until_){
            SetObjectVisible(desktop_hud_,0);
            desktop_until_=0;
        }
        if (now >= dock_poll_)
        {
            dock_poll_ = now + 125;
            LayoutDock(appearance_.edge >= 2, BarThickness());
        }
        UpdateFps();
    }

    void DesktopShell::SetFpsVisible(uint8_t visible)
    {
        if (fps_visible_ == (visible ? 1u : 0u))
            return;
        fps_visible_ = visible ? 1u : 0u;
        fps_last_counter_ = fps_counter_now();
        fps_last_frame_count_ = visible_presented_frame_count();
        copy_text(fps_text_, sizeof(fps_text_), "FPS: --");
        kgfx_text_set(fps_label_, fps_text_);
        SetObjectVisible(fps_label_, fps_visible_);
    }

    uint32_t DesktopShell::CollectGpuForegroundRoots(
        kgfx_obj_handle *out_roots, uint32_t capacity) const
    {
        uint32_t count = 0u;
        if (!out_roots || !capacity)
            return 0u;
        auto preview=kwindow_snap_preview();
        if (auto o=kgfx_obj_ref(preview); o && o->visible)out_roots[count++]=preview;
        if (count<capacity && taskbar_.idx >= 0 && kgfx_obj_ref(taskbar_))
            out_roots[count++] = taskbar_;
        if (count < capacity && fps_label_.idx >= 0 &&
            kgfx_obj_ref(fps_label_) && kgfx_obj_ref(fps_label_)->visible)
            out_roots[count++] = fps_label_;
        if(count<capacity && switcher_.active && kgfx_obj_ref(switch_root_))
            out_roots[count++]=switch_root_;
        if(count<capacity && desktop_until_ && kgfx_obj_ref(desktop_hud_))
            out_roots[count++]=desktop_hud_;
        if(count<capacity && desk_.ready && kgfx_obj_ref(desk_.preview) && kgfx_obj_ref(desk_.preview)->visible)
            out_roots[count++]=desk_.preview;
        if(count<capacity && view_.active && kgfx_obj_ref(view_.root))out_roots[count++]=view_.root;
        if(count<capacity && brightness_.percent<100 && kgfx_obj_ref(dimmer_))
            out_roots[count++]=dimmer_;
        return count;
    }

    void DesktopShell::UpdateFps(void)
    {
        uint64_t now;
        uint64_t frequency;
        uint64_t elapsed;
        uint64_t frames;
        uint64_t tenths;

        if (!fps_visible_ || fps_label_.idx < 0)
            return;
        now = fps_counter_now();
        frequency = fps_counter_frequency();
        elapsed = now - fps_last_counter_;
        if (!frequency || elapsed < frequency)
            return;
        const uint64_t frame_count = visible_presented_frame_count();
        frames = frame_count >= fps_last_frame_count_
            ? frame_count - fps_last_frame_count_ : 0u;
        tenths = (frames * frequency * 10u) / elapsed;
        char text[sizeof(fps_text_)];
        format_perf(text, sizeof(text), tenths,
                    kgfx_last_render_us(), gpu_compositor_last_render_us(),
                    gpu_compositor_last_frame_us());
        if (strcmp(text, fps_text_) != 0)
        {
            copy_text(fps_text_, sizeof(fps_text_), text);
            kgfx_text_set(fps_label_, fps_text_);
        }
        fps_last_counter_ = now;
        fps_last_frame_count_ = frame_count;
    }

    #include "desktop_switcher.inc"
    #include "desktop_overview.inc"
    #include "desktop_overview_draw.inc"
    #include "desktop_alerts.inc"
    #include "desktop_resources.inc"
    #include "desktop_handlers.inc"
    #include "desktop_startup.inc"
    static const kimg *generic_window_icon(bool small);
    #include "desktop_shell_panels.inc"
    #include "desktop_settings.inc"
    #include "desktop_widgets.inc"
    #include "desktop_accent.inc"
    #include "desktop_home.inc"
    #include "desktop_app_list.inc"
    #include "desktop_services.inc"
    #include "desktop_popups.inc"

    #include "desktop_shell_dock.inc"
    #include "desktop_icons.inc"
    #include "desktop_behaviour.inc"
    #include "desktop_find.inc"
}

// Called only when reviewing a session exit. No per-frame task scans.
static const char *session_work_warning(){
    if(terminal_session_busy())return "Terminal script or draft open";
    dihos_job_info jobs[12];
    unsigned n=dihos_shell_jobs_snapshot(jobs,12);
    for(unsigned i=0;i<n;i++){
        unsigned s=jobs[i].state;
        if(s==DIHOS_JOB_COPYING || s==DIHOS_JOB_RUNNING || s==DIHOS_JOB_PAUSED || s==DIHOS_JOB_INPUT)
            return "Terminal jobs still active";
    }
    static sacx_task_info apps[SACX_RUNTIME_TASK_CAPACITY];
    n=sacx_runtime_task_snapshot(apps,SACX_RUNTIME_TASK_CAPACITY);
    for(unsigned i=0;i<n;i++)
        if(apps[i].state==SACX_TASK_READY || apps[i].state==SACX_TASK_SLEEPING)
            return "SACX apps still running";
    static dihos_user_task_info tasks[DIHOS_USER_TASKS];
    n=dihos_user_runtime_snapshot(tasks,DIHOS_USER_TASKS);
    for(unsigned i=0;i<n;i++)
        if(tasks[i].state==DIHOS_USER_READY || tasks[i].state==DIHOS_USER_WAITING ||
           tasks[i].state==DIHOS_USER_LOADING)return "User apps still running";
    return nullptr;
}
#include "ui_icons.inc"
static void session_power_icon(unsigned index,int x,int y,int available)
{
    static const UiIcon icons[]={UiIcon::ic_lock,UiIcon::ic_profiles,UiIcon::ic_new_profile,
        UiIcon::ic_sign_out,UiIcon::ic_restart,UiIcon::ic_shutdown,UiIcon::ic_profiles,UiIcon::ic_dismiss};
    if(index>=sizeof icons/sizeof *icons)return;
    auto image=ui_icon_asset(icons[index]);
    if(!image)return;
    int size=ui_icon_side(kwindow_ui_scale_i32(32),kwindow_ui_scale_i32(4),available,available);
    if(size)kgfx_session_icon(x+(available-size)/2,y+(available-size)/2,size,image->px);
}
#include "desktop_session.inc"

int DesktopShell::DropFile(const char *path,int x,int y,bool released,bool directory)
{
    if(!initialized_ || !path)return 0;
    int result=file_picker_drop(path,x,y,released,directory);
    if(result)return result;
    result=sacx_runtime_drop(path,x,y,released,directory);
    if(result || directory)return result;
    // Only the matching Settings page accepts a preview. Never replace
    // a pending trial or commit anything on behalf of the user.
    if((page_==9 || page_==7) && kwindow_visible(settings_)){
        auto root=kgfx_obj_ref(kwindow_root(settings_));
        if(root && x>=root->u.rect.x && y>=root->u.rect.y &&
           x-root->u.rect.x<(int)root->u.rect.w && y-root->u.rect.y<(int)root->u.rect.h &&
           !kwindow_has_active_modal(settings_) && kwindow_point_can_receive_input(settings_,x,y)){
            if(confirm_deadline_ || !picker_accepts(page_==9?PICK_WALLPAPER:PICK_THEME,path))return -1;
            if(released){
                kwindow_raise(settings_);
                if(page_==9)WallpaperPicked(1,path,path+2,this);
                else ImportProfile(1,path,path+2,this);
            }
            return 1;
        }
    }
    return text_editor_drop(path,x,y,released);
}

extern "C" int desktop_shell_drop_file(const char *path,int x,int y,int released,int directory)
{
    int result=g_desktop_shell.DropFile(path,x,y,released!=0,directory!=0);
    if(!released && result)kmouse_set_cursor(result>0?KMOUSE_CURSOR_LINK:KMOUSE_CURSOR_NO);
    return result;
}

extern "C" int desktop_shell_open_associated(const char *path,int choose)
{
    return g_desktop_shell.OpenAssociated(path,choose!=0);
}

extern "C" int desktop_shell_notify(const char *package,uint32_t task,const char *message)
{
    if(!task || !package || !*package)return -1;
    return alerts.post(ui_theme_key(package),package_basename(package),message,AlertLog::FocusTask,task);
}

extern "C" int desktop_shell_local_date(uint32_t fields[6])
{
    uint64_t now;
    if(!fields || dihos_time_utc(&now))return -1;
    int offset=g_desktop_shell.Offset();
    auto date=calendar_month(now,offset,0);
    if(!date.today)return -1;
    unsigned minutes=(int((now/60)%1440)+1440+offset)%1440;
    fields[0]=date.year;fields[1]=date.month+1;fields[2]=date.today;
    fields[3]=minutes/60;fields[4]=minutes%60;fields[5]=now%60;
    return 0;
}

extern "C" void desktop_shell_capture_result(const char *status,const char *path)
{
    g_desktop_shell.Status(status);
    if(path){
        recent.add(path,false,false);
        alerts.post(ui_theme_key("Files"),"Files",package_basename(path),AlertLog::OpenCapture,0,path);
    }
}

extern "C" void desktop_shell_saved(const char *path)
{
    if(!path || strlen(path)>=256)return;
    char folder[256];
    copy_text(folder,sizeof folder,path);
    unsigned i=strlen(folder);
    while(i && folder[i-1]!='/')--i;
    if(i<3)return;
    folder[i==3?3:i-1]=0;
    char message[80]="Saved ";
    copy_text(message+6,sizeof message-6,path+i);
    alerts.post(ui_theme_key("Notes"),"Notes",message,AlertLog::OpenFolder,0,folder);
}

extern "C" void desktop_shell_recent(const char *path,int directory,int note)
{
    recent.add(path,directory,note);
}

extern "C" void desktop_shell_files_changed(const char *path)
{
    if(path && contains_text(path,"/Desktop"))g_desktop_shell.RefreshDesktop();
}

extern "C" void desktop_shell_init(const kfont *font)
{
    g_desktop_shell.Init(font);
}

extern "C" int desktop_overview_frame(void)
{
    if(!g_desktop_shell.OverviewFrame())return 0;
    // Keep the runtime running without passing overview clicks to applications.
    kmouse_consume_frame();
    for(unsigned i=4;i<224;i++)kinput_consume_key(i);
    return 1;
}

extern "C" void desktop_shell_handle_input(void)
{
    g_desktop_shell.HandleLauncherInput();
}

extern "C" void desktop_shell_update(void)
{
    g_desktop_shell.Update();
}

extern "C" void desktop_shell_set_fps_visible(uint8_t visible)
{
    g_desktop_shell.SetFpsVisible(visible);
}

extern "C" uint8_t desktop_shell_fps_visible(void)
{
    return g_desktop_shell.FpsVisible();
}

extern "C" kgfx_obj_handle desktop_shell_fps_label(void)
{
    return g_desktop_shell.FpsLabel();
}

extern "C" uint32_t desktop_shell_collect_gpu_foreground_roots(
    kgfx_obj_handle *out_roots, uint32_t capacity)
{
    return g_desktop_shell.CollectGpuForegroundRoots(out_roots, capacity);
}
