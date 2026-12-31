#include "apps/file_explorer_api.h"
#include "picker_paths.hpp"
#include "apps/desktop_shell_api.h"
#include "apps/text_editor_api.h"
#include "terminal/terminal_api.h"

extern "C"
{
#include "filesystem/dihos_path.h"
#include "kwrappers/colors.h"
#include "kwrappers/kbutton.h"
#include "kwrappers/kfile.h"
#include "kwrappers/kgfx.h"
#include "kwrappers/kmouse.h"
#include "kwrappers/ktextbox.h"
#include "kwrappers/kinput.h"
#include "kwrappers/kwindow.h"
#include "kwrappers/string.h"
#include "system/kbusy.h"
#include "hyperv/hyperv_diag.h"
#include "system/dihos_time.h"
}

#include "kwrappers/kui_list.hpp"
#include "kwrappers/kui_dialog.hpp"

namespace
{
    #include "desktop_storage.inc"
    static const char *kFolderIcon = "[D]";
    static const char *kFileIcon = "[F]";
    static const char *kImageViewerRawPath = "0:/OS/System/Programs/Dihcasso/dihcasso.sacx";
    static const char *kLegacyImageViewerRawPath = "0:/OS/System/Programs/Image Viewer/image_viewer.sacx";
    static const char *kImageViewerFriendlyPath = "/OS/System/Programs/Dihcasso/dihcasso.sacx";

    static kcolor rgb(uint8_t r, uint8_t g, uint8_t b)
    {
        kcolor c = {r, g, b};
        return c;
    }

    static uint32_t text_height_px(const kfont *font, uint32_t scale)
    {
        if (!font)
            return 0u;
        return ktext_scale_mul_px(font->h, scale);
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

    static void append_text(char *dst, uint32_t cap, const char *src)
    {
        uint32_t len = 0;

        if (!dst || cap == 0u)
            return;

        while (dst[len] && len + 1u < cap)
            ++len;

        if (!src)
            return;

        while (*src && len + 1u < cap)
            dst[len++] = *src++;

        dst[len] = 0;
    }

    static void append_char(char *dst, uint32_t cap, char ch)
    {
        uint32_t len = 0;

        if (!dst || cap == 0u)
            return;

        while (dst[len] && len + 1u < cap)
            ++len;

        if (len + 1u >= cap)
            return;

        dst[len++] = ch;
        dst[len] = 0;
    }

    static void append_uint(char *dst, uint32_t cap, uint32_t value)
    {
        char scratch[16];
        uint32_t len = 0;

        if (value == 0u)
        {
            append_char(dst, cap, '0');
            return;
        }

        while (value > 0u && len < sizeof(scratch))
        {
            scratch[len++] = (char)('0' + (value % 10u));
            value /= 10u;
        }

        while (len > 0u)
            append_char(dst, cap, scratch[--len]);
    }

    static int strings_equal(const char *a, const char *b)
    {
        if (!a)
            a = "";
        if (!b)
            b = "";
        return strcmp(a, b) == 0;
    }

    static char lower_ascii(char ch)
    {
        if (ch >= 'A' && ch <= 'Z')
            return (char)(ch - 'A' + 'a');
        return ch;
    }

    static int has_sac_extension(const char *name)
    {
        uint32_t len = 0u;

        if (!name)
            return 0;

        len = (uint32_t)strlen(name);
        if (len >= 5u)
        {
            const char *ext = ".sacx";
            const char *tail = name + (len - 5u);
            int match = 1;
            for (uint32_t i = 0u; i < 5u; ++i)
                if (lower_ascii(tail[i]) != ext[i])
                    match = 0;
            if (match)
                return 1;
        }

        if (len < 4u)
            return 0;

        {
            const char *ext = ".sac";
            const char *tail = name + (len - 4u);
            for (uint32_t i = 0u; i < 4u; ++i)
                if (lower_ascii(tail[i]) != ext[i])
                    return 0;
        }

        return 1;
    }

    static int has_sacx_extension(const char *name)
    {
        uint32_t len = 0u;
        const char *ext = ".sacx";

        if (!name)
            return 0;

        len = (uint32_t)strlen(name);
        if (len < 5u)
            return 0;

        name += len - 5u;
        for (uint32_t i = 0u; i < 5u; ++i)
            if (lower_ascii(name[i]) != ext[i])
                return 0;
        return 1;
    }

    static int has_extension_ci(const char *name, const char *ext)
    {
        uint32_t name_len = 0u;
        uint32_t ext_len = 0u;

        if (!name || !ext)
            return 0;

        name_len = (uint32_t)strlen(name);
        ext_len = (uint32_t)strlen(ext);
        if (name_len < ext_len || ext_len == 0u)
            return 0;

        name += name_len - ext_len;
        for (uint32_t i = 0u; i < ext_len; ++i)
            if (lower_ascii(name[i]) != lower_ascii(ext[i]))
                return 0;
        return 1;
    }

    static int has_image_extension(const char *name)
    {
        return has_extension_ci(name, ".bmp") ||
               has_extension_ci(name, ".png") ||
               has_extension_ci(name, ".jpg") ||
               has_extension_ci(name, ".jpeg") ||
               has_extension_ci(name, ".dimg") || has_extension_ci(name, ".dihc") ||
               has_extension_ci(name, ".gif") || has_extension_ci(name, ".webp") || has_extension_ci(name, ".svg");
    }

    class FileExplorer
    {
    public:
        void Init(const kfont *font, uint8_t dialog_host);
        void Update();
        void Activate();
        int OpenDesktop(const char *raw,int directory);
        int RenameDesktop(const char *name);
        bool InBin() const {return !dialog_host_ && desk_bin_root(current_raw_);}
        void RestoreSelection();
        void BinChanged(){if(InBin())bin_changed_=true;}
        int LaunchImage(const char *raw,const char *friendly);
        void Hide();
        int Visible() const;
        int BeginDialog(file_explorer_dialog_mode mode, const char *initial_dir, const char *suggested_name,
                        file_explorer_dialog_callback on_result, void *user);
        int BeginDialogForWindow(file_explorer_dialog_mode mode, kwindow_handle owner,
                                 const char *initial_dir, const char *suggested_name,
                                 file_explorer_dialog_callback on_result, void *user,picker_filter filter=PICK_ANY);
        int PickerDrop(const char *path,int x,int y,bool released,bool directory);
        int DialogActive() const;

    private:
        enum
        {
            MAX_ENTRIES = 1024,
            MAX_VISIBLE_ROWS = 40,
            STATUS_CAP = 256,
            MODAL_TEXT_CAP = 256,
            MODAL_TITLE_CAP = 64,
            MODAL_LABEL_CAP = 24,
            DOUBLE_CLICK_MS = 500,
            SCROLL_LINES_PER_WHEEL = 3
        };

        enum ModalMode
        {
            MODAL_NONE = 0,
            MODAL_CREATE_FOLDER,
            MODAL_CREATE_FILE,
            MODAL_RENAME,
            MODAL_DELETE_CONFIRM,
            MODAL_REPLACE,
            MODAL_OPEN_WITH
        };

        enum BusyMode
        {
            BUSY_NONE = 0,
            BUSY_DELETE,
            BUSY_RELOAD,
            BUSY_LAUNCH_PROGRAM,
            BUSY_OPEN_TEXT
        };

        struct Entry
        {
            char name[256];
            uint8_t is_dir;
            uint32_t size;
        };

        struct LabeledButton
        {
            kbutton_handle button;
            kgfx_obj_handle label;
        };

        struct RowSlot
        {
            FileExplorer *owner;
            kbutton_handle button;
            kgfx_obj_handle icon;
            kgfx_obj_handle name;
            int entry_index;
        };

        void CreateWindow(void);
        void CreateButtons(void);
        void CreateRows(void);
        void CreateModal(void);
        void Layout(void);
        void LayoutButton(LabeledButton &button, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t scale);
        void LayoutRow(RowSlot &row, int32_t y, uint32_t w, uint32_t h);
        void SetButtonText(LabeledButton &button, const char *text);
        void RefreshActionLabels(void);
        void RefreshDialogTitle(void);
        void SyncActionStates(void);
        void SyncRows(void);
        void HandleMouseWheel(void);
        void HandleListKeys();
        void ClampScroll(void);
        void EnsureSelectionVisible(void);
        int VisibleRowCapacity(void) const;
        int MaxScrollTop(void) const;
        int RootVisible(void) const;
        kgfx_obj *RootObject(void);
        void SetStatus(const char *text, kcolor color);
        void SetFsErrorStatus(const char *prefix);
        void ShowDefaultStatus(void);
        void RefreshStatusVisual(void);
        void ResetDoubleClick(void);
        void SelectEntry(int idx);
        void ActivateSelection(void);
        void RefreshDirectory(void);
        int ReloadDirectory(const char *preferred_name);
        int BeginReload(const char *preferred_name, const char *success_text,
                        kcolor success_color, const char *failure_text);
        int BeginProgramLaunch(const char *raw_path, const char *friendly_path,
                               const char *arg_raw_path, const char *arg_friendly_path,
                               uint32_t flags, const char *success_text);
        int BeginTextOpen(const char *raw_path, const char *friendly_path);
        void BeginWindowBusyPump(void);
        void UpdateBusy(void);
        void InsertEntrySorted(const kdirent &entry);
        void FinishBusy(const char *status, kcolor color);
        void SortEntries(void);
        int NavigateTo(const char *input);
        void OpenCreateFolderModal(void);
        void OpenCreateFileModal(void);
        void OpenRenameModal(void);
        void OpenDeleteModal(void);
        void OpenOpenWithModal(void);
        void OpenModal(ModalMode mode, const char *title, const char *body, const char *confirm_text, const char *initial_text);
        void CloseModal(void);
        void CommitModal(void);
        int SelectedIsSacScript(void) const;
        int SelectedIsImage(void) const;
        void RunSelectedScript(void);
        void OpenSelectedInImageViewer(void);
        void OpenSelectedInTextEditor(void);
        void CommitDialogSelection(void);
        void FinishDialog(int accepted, const char *raw_path, const char *friendly_path);
        int ValidateSegmentName(const char *name);
        int BuildSelectedRawPath(char *out, uint32_t cap) const;
        int BuildSelectedFriendlyPath(char *out, uint32_t cap) const;
        int PathExists(const char *raw, uint8_t *is_dir_out) const;
        int DirectoryIsEmpty(const char *raw) const;
        void ApplyCreateFolder(void);
        void ApplyCreateFile(void);
        void ApplyRename(void);
        void ApplyDelete(void);
        void SetObjectVisible(kgfx_obj_handle handle, uint8_t visible);
        void SetButtonVisible(LabeledButton &button, uint8_t visible);
        void SetRowVisible(RowSlot &row, uint8_t visible);
        void SetTextboxVisible(ktextbox_handle handle, uint8_t visible);

        static void PathSubmitThunk(ktextbox_handle textbox, const char *text, void *user);
        static void ModalSubmitThunk(ktextbox_handle textbox, const char *text, void *user);
        static void DialogNameSubmitThunk(ktextbox_handle textbox, const char *text, void *user);
        static void RowClickThunk(kbutton_handle button, void *user);
        static void UpClickThunk(kbutton_handle button, void *user);
        static void RefreshClickThunk(kbutton_handle button, void *user);
        static void NewFolderClickThunk(kbutton_handle button, void *user);
        static void NewFileClickThunk(kbutton_handle button, void *user);
        static void OpenWithClickThunk(kbutton_handle button, void *user);
        static void RenameClickThunk(kbutton_handle button, void *user);
        static void DeleteClickThunk(kbutton_handle button, void *user);
        static void ModalConfirmClickThunk(kbutton_handle button, void *user);
        static void ModalExtraClickThunk(kbutton_handle button, void *user);
        static void ModalCancelClickThunk(kbutton_handle button, void *user);

    private:
        uint8_t initialized_;
        bool bin_changed_;
        uint8_t dialog_host_;
        uint32_t frame_counter_;
        const kfont *font_;
        kwindow_handle window_;
        ktextbox_handle path_box_;
        LabeledButton up_button_;
        LabeledButton refresh_button_;
        LabeledButton new_folder_button_;
        LabeledButton new_file_button_;
        LabeledButton open_with_button_;
        LabeledButton rename_button_;
        LabeledButton delete_button_;
        kgfx_obj_handle list_viewport_;
        KuiList file_list_;
        kgfx_obj_handle status_strip_;
        kgfx_obj_handle status_text_;
        ktextbox_handle dialog_name_box_;
        kgfx_obj_handle dialog_name_label_;
        RowSlot rows_[MAX_VISIBLE_ROWS];
        char drop_path_[DIHOS_PATH_CAP];
        bool drop_cancel_,drop_directory_;
        ktextbox_handle modal_input_;
        kgfx_obj_handle modal_backdrop_;
        kgfx_obj_handle modal_panel_;
        kgfx_obj_handle modal_title_;
        kgfx_obj_handle modal_body_;
        kgfx_obj_handle modal_error_;
        LabeledButton modal_confirm_button_;
        LabeledButton modal_extra_button_;
        LabeledButton modal_cancel_button_;
        ModalMode modal_mode_;
        KuiDialog dialog_;
        char replace_raw_[DIHOS_PATH_CAP],replace_friendly_[DIHOS_PATH_CAP];
        bool Dangerous() const {return modal_mode_==MODAL_DELETE_CONFIRM || modal_mode_==MODAL_REPLACE;}
        void StyleDialog(){
            dialog_.style(KuiDialog::Primary,modal_confirm_button_.button,
                          Dangerous()?modal_delete_style_:modal_confirm_style_);
            dialog_.style(KuiDialog::Alternate,modal_extra_button_.button,action_style_);
            dialog_.style(KuiDialog::Cancel,modal_cancel_button_.button,action_style_);
        }
        Entry entries_[MAX_ENTRIES];
        int entry_count_;
        int selected_index_;
        int scroll_top_;
        int visible_rows_;
        int last_click_index_;
        uint64_t last_click_frame_;
        uint8_t truncated_;
        BusyMode busy_mode_;
        uint8_t busy_phase_;
        KDir busy_dir_;
        char busy_path_[DIHOS_PATH_CAP];
        char busy_friendly_[DIHOS_PATH_CAP];
        char busy_arg_raw_[DIHOS_PATH_CAP];
        char busy_arg_friendly_[DIHOS_PATH_CAP];
        char busy_preferred_[256];
        char busy_success_[STATUS_CAP];
        char busy_failure_[STATUS_CAP];
        kcolor busy_success_color_;
        uint32_t busy_saved_cursor_;
        uint32_t busy_launch_flags_;
        char current_dir_[DIHOS_PATH_CAP];
        char current_raw_[DIHOS_PATH_CAP];
        char status_buffer_[STATUS_CAP];
        char modal_title_buffer_[MODAL_TITLE_CAP];
        char modal_body_buffer_[MODAL_TEXT_CAP];
        char modal_error_buffer_[MODAL_TEXT_CAP];
        char modal_confirm_label_[MODAL_LABEL_CAP];
        kcolor status_color_;
        kbutton_style action_style_;
        kbutton_style row_style_;
        kbutton_style row_selected_style_;
        kbutton_style modal_confirm_style_;
        kbutton_style modal_delete_style_;
        uint8_t layout_dirty_;
        uint8_t actions_dirty_;
        uint8_t rows_dirty_;
        uint8_t storage_writable_;
        int last_root_w_;
        int last_root_h_;
        file_explorer_dialog_mode dialog_mode_;
        picker_filter filter_;
        file_explorer_dialog_callback dialog_callback_;
        void *dialog_user_;
        kwindow_handle dialog_owner_;
        uint8_t dialog_restore_hidden_;
    };

    static FileExplorer g_main_explorer = {};
    static FileExplorer g_dialog_explorer = {};

    void FileExplorer::Init(const kfont *font, uint8_t dialog_host)
    {
        if (initialized_ || !font)
            return;

        dialog_host_ = dialog_host ? 1u : 0u;
        font_ = font;
        frame_counter_ = 0u;
        window_.idx = -1;
        path_box_.idx = -1;
        list_viewport_.idx = -1;
        status_strip_.idx = -1;
        status_text_.idx = -1;
        dialog_name_box_.idx = -1;
        dialog_name_label_.idx = -1;
        modal_input_.idx = -1;
        modal_backdrop_.idx = -1;
        modal_panel_.idx = -1;
        modal_title_.idx = -1;
        modal_body_.idx = -1;
        modal_error_.idx = -1;
        modal_mode_ = MODAL_NONE;
        dialog_mode_ = FILE_EXPLORER_DIALOG_NONE;
        dialog_callback_ = 0;
        dialog_user_ = 0;
        dialog_owner_.idx = -1;
        dialog_restore_hidden_ = 0u;
        selected_index_ = -1;
        scroll_top_ = 0;
        visible_rows_ = 0;
        last_click_index_ = -1;
        last_click_frame_ = 0u;
        entry_count_ = 0;
        truncated_ = 0u;
        busy_mode_ = BUSY_NONE;
        busy_phase_ = 0u;
        busy_path_[0] = 0;
        busy_friendly_[0] = 0;
        busy_arg_raw_[0] = 0;
        busy_arg_friendly_[0] = 0;
        busy_preferred_[0] = 0;
        busy_success_[0] = 0;
        busy_failure_[0] = 0;
        busy_success_color_ = rgb(148, 232, 180);
        busy_saved_cursor_ = KMOUSE_CURSOR_ARROW;
        busy_launch_flags_ = 0u;
        layout_dirty_ = 1u;
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
        last_root_w_ = -1;
        last_root_h_ = -1;
        copy_text(current_dir_, sizeof(current_dir_), "/");
        copy_text(current_raw_, sizeof(current_raw_), "0:/");
        storage_writable_ = kfile_storage_writable() ? 1u : 0u;
        copy_text(status_buffer_, sizeof(status_buffer_), "loading explorer...");
        modal_title_buffer_[0] = 0;
        modal_body_buffer_[0] = 0;
        modal_error_buffer_[0] = 0;
        modal_confirm_label_[0] = 0;
        status_color_ = rgb(222, 228, 238);

        action_style_ = kbutton_style_default();
        action_style_.theme_role = KBUTTON_STANDARD;
        action_style_.theme_app = ui_theme_key("Files");
        action_style_.fill = rgb(44, 56, 78);
        action_style_.hover_fill = rgb(58, 73, 100);
        action_style_.pressed_fill = rgb(82, 105, 144);
        action_style_.outline = rgb(120, 150, 210);
        action_style_.outline_width = 1u;

        row_style_ = kbutton_style_default();
        row_style_.fill = rgb(23, 26, 34);
        row_style_.hover_fill = rgb(35, 43, 58);
        row_style_.pressed_fill = rgb(47, 58, 79);
        row_style_.outline = rgb(55, 66, 89);
        row_style_.outline_width = 1u;

        row_selected_style_ = row_style_;
        row_selected_style_.theme_app = ui_theme_key("Files");
        row_selected_style_.theme_role = KBUTTON_SELECTED;
        row_selected_style_.fill = rgb(50, 80, 126);
        row_selected_style_.hover_fill = rgb(62, 95, 148);
        row_selected_style_.pressed_fill = rgb(74, 112, 170);
        row_selected_style_.outline = rgb(144, 194, 255);

        modal_confirm_style_ = action_style_;
        modal_confirm_style_.theme_role = KBUTTON_CUSTOM;
        modal_confirm_style_.fill = rgb(52, 112, 80);
        modal_confirm_style_.hover_fill = rgb(66, 136, 98);
        modal_confirm_style_.pressed_fill = rgb(38, 89, 62);
        modal_confirm_style_.outline = rgb(140, 225, 175);

        modal_delete_style_ = action_style_;
        modal_delete_style_.theme_role = KBUTTON_CUSTOM;
        modal_delete_style_.fill = rgb(138, 53, 53);
        modal_delete_style_.hover_fill = rgb(166, 67, 67);
        modal_delete_style_.pressed_fill = rgb(112, 41, 41);
        modal_delete_style_.outline = rgb(255, 180, 180);

        for (int i = 0; i < MAX_VISIBLE_ROWS; ++i)
        {
            rows_[i].owner = this;
            rows_[i].button.idx = -1;
            rows_[i].icon.idx = -1;
            rows_[i].name.idx = -1;
            rows_[i].entry_index = -1;
        }

        terminal_boot_progress(dialog_host_ ? "explorer: dialog window starting" : "explorer: main window starting");
        CreateWindow();
        if (window_.idx < 0)
            return;

        terminal_boot_progress("explorer: creating buttons");
        CreateButtons();
        terminal_boot_progress("explorer: creating rows");
        CreateRows();
        terminal_boot_progress("explorer: creating dialog controls");
        CreateModal();
        Layout();

        terminal_boot_progress("explorer: reading root directory");
        if (ReloadDirectory(0) != 0)
            SetFsErrorStatus("unable to read /");
        else
            ShowDefaultStatus();

        terminal_boot_progress("explorer: root directory read finished");
        ktextbox_set_text(path_box_, current_dir_);
        initialized_ = 1u;
        if (dialog_host_)
            kwindow_set_visible(window_, 0u);
    }

    void FileExplorer::CreateWindow(void)
    {
        kwindow_style style = kwindow_style_default();

        style.body_fill = rgb(15, 18, 24);
        style.body_outline = rgb(91, 112, 156);
        style.titlebar_fill = rgb(26, 33, 47);
        style.title_color = rgb(235, 240, 248);
        style.close_button_style.fill = rgb(128, 46, 46);
        style.close_button_style.hover_fill = rgb(154, 58, 58);
        style.close_button_style.pressed_fill = rgb(99, 35, 35);
        style.close_button_style.outline = rgb(255, 225, 225);
        style.fullscreen_button_style.fill = rgb(214, 168, 64);
        style.fullscreen_button_style.hover_fill = rgb(232, 186, 82);
        style.fullscreen_button_style.pressed_fill = rgb(182, 138, 50);
        style.fullscreen_button_style.outline = rgb(254, 246, 222);
        style.title_scale = 2u;

        style.theme_app = ui_theme_key("Files");
        style.remember_bounds = !dialog_host_;
        window_ = kwindow_create(dialog_host_ ? 126 : 80,
                                 dialog_host_ ? 94 : 76,
                                 dialog_host_ ? 560u : 620u,
                                 dialog_host_ ? 404u : 430u,
                                 dialog_host_ ? 24 : 15,
                                 font_,
                                 dialog_host_ ? "File Dialog" : "File Explorer",
                                 &style);
    }

    void FileExplorer::CreateButtons(void)
    {
        ktextbox_style path_style = ktextbox_style_default();
        path_style.inherit_theme = 1;
        path_style.theme_app = ui_theme_key("Files");
        kgfx_obj_handle root = kwindow_root(window_);
        uint32_t text_scale = kwindow_ui_text_scale(1u);

        path_style.fill = rgb(24, 29, 40);
        path_style.hover_fill = rgb(31, 38, 52);
        path_style.focus_fill = rgb(36, 46, 63);
        path_style.outline = rgb(102, 122, 158);
        path_style.focus_outline = rgb(144, 194, 255);
        path_style.text_color = rgb(236, 239, 245);
        path_style.padding_x = (uint16_t)kwindow_ui_scale_u32(6u);
        path_style.padding_y = (uint16_t)kwindow_ui_scale_u32(3u);
        path_style.text_scale = text_scale;

        path_box_ = ktextbox_add_rect(0, 0, 100, 24, 2, font_, &path_style, PathSubmitThunk, this);
        kgfx_obj_set_parent(ktextbox_root(path_box_), root);
        kgfx_obj_set_clip_to_parent(ktextbox_root(path_box_), 1);

        list_viewport_ = kgfx_obj_add_rect(0, 0, 100, 100, 1, rgb(20, 23, 30), 1);
        kgfx_obj_set_parent(list_viewport_, root);
        file_list_.create(list_viewport_);
        kgfx_obj_set_clip_to_parent(list_viewport_, 1);
        kgfx_obj_ref(list_viewport_)->outline = rgb(59, 70, 94);
        kgfx_obj_ref(list_viewport_)->outline_width = 1u;

        status_strip_ = kgfx_obj_add_rect(0, 0, 100, 24, 1, rgb(21, 26, 37), 1);
        kgfx_obj_set_parent(status_strip_, root);
        kgfx_obj_ref(status_strip_)->outline = rgb(80, 98, 132);
        kgfx_obj_ref(status_strip_)->outline_width = 1u;

        status_text_ = kgfx_obj_add_text(font_, status_buffer_, 8, 4, 1, status_color_, 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 1);
        kgfx_obj_set_parent(status_text_, status_strip_);
        kgfx_obj_set_clip_to_parent(status_text_, 1);

        dialog_name_label_ = kgfx_obj_add_text(font_, "File Name", 0, 0, 1, rgb(222, 228, 238), 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 0);
        kgfx_obj_set_parent(dialog_name_label_, root);
        kgfx_obj_set_clip_to_parent(dialog_name_label_, 1);

        dialog_name_box_ = ktextbox_add_rect(0, 0, 120, 24, 2, font_, &path_style, DialogNameSubmitThunk, this);
        kgfx_obj_set_parent(ktextbox_root(dialog_name_box_), root);
        kgfx_obj_set_clip_to_parent(ktextbox_root(dialog_name_box_), 1);

        up_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, UpClickThunk, this);
        refresh_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, RefreshClickThunk, this);
        new_folder_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, NewFolderClickThunk, this);
        new_file_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, NewFileClickThunk, this);
        open_with_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, OpenWithClickThunk, this);
        rename_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, RenameClickThunk, this);
        delete_button_.button = kbutton_add_rect(0, 0, 80, 28, 2, &action_style_, DeleteClickThunk, this);

        up_button_.label = kgfx_obj_add_text(font_, "Up", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        refresh_button_.label = kgfx_obj_add_text(font_, "Refresh", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        new_folder_button_.label = kgfx_obj_add_text(font_, "New Folder", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        new_file_button_.label = kgfx_obj_add_text(font_, "New File", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        open_with_button_.label = kgfx_obj_add_text(font_, "Open With", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        rename_button_.label = kgfx_obj_add_text(font_, "Rename", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        delete_button_.label = kgfx_obj_add_text(font_, "Delete", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);

        LabeledButton *buttons[] = {
            &up_button_,
            &refresh_button_,
            &new_folder_button_,
            &new_file_button_,
            &open_with_button_,
            &rename_button_,
            &delete_button_};

        for (uint32_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i)
        {
            kgfx_obj_set_parent(kbutton_root(buttons[i]->button), root);
            kgfx_obj_set_clip_to_parent(kbutton_root(buttons[i]->button), 1);
            kgfx_obj_set_parent(buttons[i]->label, kbutton_root(buttons[i]->button));
            kgfx_obj_set_clip_to_parent(buttons[i]->label, 1);
        }

        SetObjectVisible(dialog_name_label_, 0u);
        SetTextboxVisible(dialog_name_box_, 0u);
        ktextbox_set_enabled(dialog_name_box_, 0u);
        RefreshActionLabels();
    }

    void FileExplorer::CreateRows(void)
    {
        uint32_t text_scale = kwindow_ui_text_scale(1u);

        for (int i = 0; i < MAX_VISIBLE_ROWS; ++i)
        {
            rows_[i].button = kbutton_add_rect(0, 0, 100, 24, 2, &row_style_, RowClickThunk, &rows_[i]);
            rows_[i].icon = kgfx_obj_add_text(font_, kFolderIcon, 10, 4, 1, rgb(248, 205, 90), 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 1);
            rows_[i].name = kgfx_obj_add_text(font_, "", 36, 4, 1, rgb(236, 239, 245), 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 1);
            rows_[i].entry_index = -1;

            kgfx_obj_set_parent(kbutton_root(rows_[i].button), list_viewport_);
            kgfx_obj_set_clip_to_parent(kbutton_root(rows_[i].button), 1);
            kgfx_obj_set_parent(rows_[i].icon, kbutton_root(rows_[i].button));
            kgfx_obj_set_parent(rows_[i].name, kbutton_root(rows_[i].button));
            kgfx_obj_set_clip_to_parent(rows_[i].icon, 1);
            kgfx_obj_set_clip_to_parent(rows_[i].name, 1);

            SetRowVisible(rows_[i], 0u);
            kbutton_set_enabled(rows_[i].button, 0u);
        }
    }

    void FileExplorer::CreateModal(void)
    {
        ktextbox_style modal_text_style = ktextbox_style_default();
        modal_text_style.inherit_theme = 1;
        modal_text_style.theme_app = ui_theme_key("Files");
        kgfx_obj_handle root = kwindow_root(window_);
        uint32_t text_scale = kwindow_ui_text_scale(1u);

        modal_backdrop_ = kgfx_obj_add_rect(0, 0, 100, 100, 30, rgb(0, 0, 0), 0);
        kgfx_obj_ref(modal_backdrop_)->alpha = 140u;
        kgfx_obj_set_parent(modal_backdrop_, root);
        kgfx_obj_set_clip_to_parent(modal_backdrop_, 1);

        modal_panel_ = kgfx_obj_add_rect(0, 0, 100, 100, 31, rgb(24, 29, 40), 0);
        kgfx_obj_ref(modal_panel_)->outline = rgb(128, 154, 204);
        kgfx_obj_ref(modal_panel_)->outline_width = 2u;
        kgfx_obj_set_parent(modal_panel_, root);
        kgfx_obj_set_clip_to_parent(modal_panel_, 1);

        modal_title_ = kgfx_obj_add_text(font_, modal_title_buffer_, 14, 12, 1, rgb(240, 244, 250), 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 0);
        modal_body_ = kgfx_obj_add_text(font_, modal_body_buffer_, 14, 40, 1, rgb(213, 220, 232), 255, text_scale, 0, 4, KTEXT_ALIGN_LEFT, 0);
        modal_error_ = kgfx_obj_add_text(font_, modal_error_buffer_, 14, 92, 1, rgb(255, 140, 140), 255, text_scale, 0, 0, KTEXT_ALIGN_LEFT, 0);

        kgfx_obj_set_parent(modal_title_, modal_panel_);
        kgfx_obj_set_parent(modal_body_, modal_panel_);
        kgfx_obj_set_parent(modal_error_, modal_panel_);
        kgfx_obj_set_clip_to_parent(modal_title_, 1);
        kgfx_obj_set_clip_to_parent(modal_body_, 1);
        kgfx_obj_set_clip_to_parent(modal_error_, 1);

        modal_text_style.fill = rgb(18, 23, 31);
        modal_text_style.hover_fill = rgb(26, 32, 43);
        modal_text_style.focus_fill = rgb(34, 43, 58);
        modal_text_style.outline = rgb(112, 132, 171);
        modal_text_style.focus_outline = rgb(153, 204, 255);
        modal_text_style.text_color = rgb(240, 244, 248);
        modal_text_style.padding_x = (uint16_t)kwindow_ui_scale_u32(6u);
        modal_text_style.padding_y = (uint16_t)kwindow_ui_scale_u32(3u);
        modal_text_style.text_scale = text_scale;

        modal_input_ = ktextbox_add_rect(0, 0, 160, 24, 32, font_, &modal_text_style, ModalSubmitThunk, this);
        kgfx_obj_set_parent(ktextbox_root(modal_input_), modal_panel_);
        kgfx_obj_set_clip_to_parent(ktextbox_root(modal_input_), 1);

        modal_confirm_button_.button = kbutton_add_rect(0, 0, 84, 28, 32, &modal_confirm_style_, ModalConfirmClickThunk, this);
        modal_extra_button_.button = kbutton_add_rect(0, 0, 84, 28, 32, &action_style_, ModalExtraClickThunk, this);
        modal_cancel_button_.button = kbutton_add_rect(0, 0, 84, 28, 32, &action_style_, ModalCancelClickThunk, this);
        modal_confirm_button_.label = kgfx_obj_add_text(font_, modal_confirm_label_, 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        modal_extra_button_.label = kgfx_obj_add_text(font_, "Edit", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);
        modal_cancel_button_.label = kgfx_obj_add_text(font_, "Cancel", 0, 0, 1, white, 255, text_scale, 0, 0, KTEXT_ALIGN_CENTER, 1);

        kgfx_obj_set_parent(kbutton_root(modal_confirm_button_.button), modal_panel_);
        kgfx_obj_set_parent(kbutton_root(modal_extra_button_.button), modal_panel_);
        kgfx_obj_set_parent(kbutton_root(modal_cancel_button_.button), modal_panel_);
        kgfx_obj_set_clip_to_parent(kbutton_root(modal_confirm_button_.button), 1);
        kgfx_obj_set_clip_to_parent(kbutton_root(modal_extra_button_.button), 1);
        kgfx_obj_set_clip_to_parent(kbutton_root(modal_cancel_button_.button), 1);
        kgfx_obj_set_parent(modal_confirm_button_.label, kbutton_root(modal_confirm_button_.button));
        kgfx_obj_set_parent(modal_extra_button_.label, kbutton_root(modal_extra_button_.button));
        kgfx_obj_set_parent(modal_cancel_button_.label, kbutton_root(modal_cancel_button_.button));
        kgfx_obj_set_clip_to_parent(modal_confirm_button_.label, 1);
        kgfx_obj_set_clip_to_parent(modal_extra_button_.label, 1);
        kgfx_obj_set_clip_to_parent(modal_cancel_button_.label, 1);

        SetObjectVisible(modal_backdrop_, 0u);
        SetObjectVisible(modal_panel_, 0u);
        SetObjectVisible(modal_title_, 0u);
        SetObjectVisible(modal_body_, 0u);
        SetObjectVisible(modal_error_, 0u);
        SetTextboxVisible(modal_input_, 0u);
        SetButtonVisible(modal_confirm_button_, 0u);
        SetButtonVisible(modal_extra_button_, 0u);
        SetButtonVisible(modal_cancel_button_, 0u);
        kbutton_set_enabled(modal_confirm_button_.button, 0u);
        kbutton_set_enabled(modal_extra_button_.button, 0u);
        kbutton_set_enabled(modal_cancel_button_.button, 0u);
        ktextbox_set_enabled(modal_input_, 0u);
    }

    int FileExplorer::RootVisible(void) const
    {
        if (window_.idx < 0)
            return 0;
        return kwindow_visible(window_);
    }

    int FileExplorer::Visible() const
    {
        return RootVisible();
    }

    int FileExplorer::DialogActive() const
    {
        return dialog_mode_ != FILE_EXPLORER_DIALOG_NONE;
    }

    int FileExplorer::BeginDialog(file_explorer_dialog_mode mode, const char *initial_dir, const char *suggested_name,
                                  file_explorer_dialog_callback on_result, void *user)
    {
        kwindow_handle owner = {-1};
        return BeginDialogForWindow(mode, owner, initial_dir, suggested_name, on_result, user);
    }

    int FileExplorer::BeginDialogForWindow(file_explorer_dialog_mode mode, kwindow_handle owner,
                                           const char *initial_dir, const char *suggested_name,
                                           file_explorer_dialog_callback on_result, void *user,picker_filter filter)
    {
        if (!initialized_ || !on_result || !dialog_host_)
            return -1;
        if(owner.idx>=0 && (!kwindow_visible(owner) || kwindow_has_active_modal(owner)))return -1;
        if (mode != FILE_EXPLORER_DIALOG_OPEN_FILE && mode != FILE_EXPLORER_DIALOG_SAVE_FILE)
            return -1;
        if (modal_mode_ != MODAL_NONE || dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return -1;

        filter_=filter;
        dialog_mode_ = mode;
        dialog_callback_ = on_result;
        dialog_user_ = user;
        dialog_owner_ = owner;
        dialog_restore_hidden_ = Visible() ? 0u : 1u;
        layout_dirty_ = 1u;
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;

        // One incremental scan, even when a suggested name is supplied.
        selected_index_=-1;
        if(NavigateTo(initial_dir && *initial_dir?initial_dir:"/") && NavigateTo("/")){
            dialog_mode_=FILE_EXPLORER_DIALOG_NONE;
            filter_=PICK_ANY;
            dialog_callback_=nullptr;dialog_user_=nullptr;dialog_owner_.idx=-1;
            return -1;
        }
        ktextbox_set_text(dialog_name_box_,suggested_name?suggested_name:"");
        copy_text(busy_preferred_,sizeof busy_preferred_,suggested_name?suggested_name:"");

        RefreshActionLabels();
        RefreshDialogTitle();
        ShowDefaultStatus();
        Activate();
        if (dialog_owner_.idx >= 0)
            (void)kwindow_set_modal_child(dialog_owner_, window_);
        return 0;
    }

    int FileExplorer::PickerDrop(const char *path,int x,int y,bool released,bool directory)
    {
        if(!DialogActive() || !Visible() || busy_mode_!=BUSY_NONE || modal_mode_!=MODAL_NONE)return 0;
        auto root=RootObject();
        if(!root)return 0;
        auto &r=root->u.rect;
        if(x<r.x || y<r.y || x-r.x>=(int)r.w || y-r.y>=(int)r.h ||
           !kwindow_point_can_receive_input(window_,x,y))return 0;
        char folder[DIHOS_PATH_CAP];
        const char *name=picker_split(path,folder,sizeof folder);
        if(!name || strlen(name)>=sizeof busy_preferred_ || !picker_accepts(filter_,name,directory)){
            if(released)SetStatus("File type or name not supported",rgb(255,170,120));
            return -1;
        }
        if(!released)return 1;
        uint8_t dir=0;
        if(directory){
            if(NavigateTo(path+2))return -1;
            busy_preferred_[0]=0;
        }else{
            if(!PathExists(path,&dir) || dir || NavigateTo(folder))return -1;
            copy_text(busy_preferred_,sizeof busy_preferred_,name);
            if(dialog_mode_==FILE_EXPLORER_DIALOG_SAVE_FILE)ktextbox_set_text(dialog_name_box_,name);
        }
        kwindow_raise(window_);
        return 1;
    }

    kgfx_obj *FileExplorer::RootObject(void)
    {
        if (window_.idx < 0)
            return 0;
        return kgfx_obj_ref(kwindow_root(window_));
    }

    int FileExplorer::VisibleRowCapacity(void) const
    {
        return visible_rows_;
    }

    int FileExplorer::MaxScrollTop(void) const
    {
        int visible = VisibleRowCapacity();

        if (visible <= 0 || entry_count_ <= visible)
            return 0;
        return entry_count_ - visible;
    }

    void FileExplorer::ClampScroll(void)
    {
        int old_scroll_top = scroll_top_;

        if (scroll_top_ < 0)
            scroll_top_ = 0;
        if (scroll_top_ > MaxScrollTop())
            scroll_top_ = MaxScrollTop();

        if (scroll_top_ != old_scroll_top)
            rows_dirty_ = 1u;
    }

    void FileExplorer::EnsureSelectionVisible(void)
    {
        int visible = VisibleRowCapacity();

        if (selected_index_ < 0 || visible <= 0)
            return;

        if (selected_index_ < scroll_top_)
            scroll_top_ = selected_index_;
        else if (selected_index_ >= scroll_top_ + visible)
            scroll_top_ = selected_index_ - visible + 1;

        ClampScroll();
    }

    void FileExplorer::LayoutButton(LabeledButton &button, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t scale)
    {
        kgfx_obj *root = kgfx_obj_ref(kbutton_root(button.button));
        kgfx_obj *label = kgfx_obj_ref(button.label);
        uint32_t text_h = text_height_px(font_, scale);
        int32_t text_y = 0;

        if (!root || root->kind != KGFX_OBJ_RECT)
            return;

        root->u.rect.x = x;
        root->u.rect.y = y;
        root->u.rect.w = w;
        root->u.rect.h = h;

        if (!label || label->kind != KGFX_OBJ_TEXT)
            return;

        label->u.text.scale = scale;
        label->u.text.x = (int32_t)w / 2;
        text_y = (int32_t)((h > text_h) ? (h - text_h) / 2u : 0u);
        label->u.text.y = text_y;
    }

    void FileExplorer::SetButtonText(LabeledButton &button, const char *text)
    {
        kgfx_obj *label = kgfx_obj_ref(button.label);

        if (!label || label->kind != KGFX_OBJ_TEXT)
            return;

        label->u.text.text = text ? text : "";
    }

    void FileExplorer::RefreshActionLabels(void)
    {
        SetButtonText(up_button_, "Up");
        SetButtonText(refresh_button_, "Refresh");

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_OPEN_FILE)
            SetButtonText(new_folder_button_, "Open");
        else if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
            SetButtonText(new_folder_button_, "Save As");
        else
            SetButtonText(new_folder_button_, "New Folder");

        SetButtonText(new_file_button_,
                      dialog_mode_ == FILE_EXPLORER_DIALOG_NONE ? "New File" : "Cancel");
        SetButtonText(open_with_button_, "Open With");
        SetButtonText(rename_button_, InBin() ? "Restore" : "Rename");
        SetButtonText(delete_button_, "Delete");
    }

    void FileExplorer::RefreshDialogTitle(void)
    {
        const char *title = "File Dialog";

        if (!dialog_host_)
            return;

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_OPEN_FILE)
            title = filter_==PICK_PACKAGE?"Open SACX app":filter_==PICK_WALLPAPER?"Choose wallpaper":
                filter_==PICK_THEME?"Import theme":"Open";
        else if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
            title = filter_==PICK_THEME?"Export theme":"Save As";

        kwindow_set_title(window_, title);
    }

    void FileExplorer::LayoutRow(RowSlot &row, int32_t y, uint32_t w, uint32_t h)
    {
        kgfx_obj *root = kgfx_obj_ref(kbutton_root(row.button));
        kgfx_obj *icon = kgfx_obj_ref(row.icon);
        kgfx_obj *name = kgfx_obj_ref(row.name);
        uint32_t text_scale = kwindow_ui_text_scale(1u);
        uint32_t text_h = text_height_px(font_, text_scale);
        int32_t text_y = (int32_t)((h > text_h) ? (h - text_h) / 2u : 0u);

        if (!root || root->kind != KGFX_OBJ_RECT)
            return;

        root->u.rect.x = 0;
        root->u.rect.y = y;
        root->u.rect.w = w;
        root->u.rect.h = h;

        if (icon && icon->kind == KGFX_OBJ_TEXT)
        {
            icon->u.text.scale = text_scale;
            icon->u.text.x = kwindow_ui_scale_i32(10);
            icon->u.text.y = text_y;
        }

        if (name && name->kind == KGFX_OBJ_TEXT)
        {
            name->u.text.scale = text_scale;
            name->u.text.x = kwindow_ui_scale_i32(42);
            name->u.text.y = text_y;
        }
    }

    void FileExplorer::Layout(void)
    {
        kgfx_obj *root = RootObject();
        int32_t pad = kwindow_ui_scale_i32(12);
        uint32_t text_scale = kwindow_ui_text_scale(1u);
        uint32_t text_h = text_height_px(font_, text_scale);
        uint32_t path_h = text_h + kwindow_ui_scale_u32(12);
        uint32_t action_h = text_h + kwindow_ui_scale_u32(14);
        uint32_t status_h = text_h + kwindow_ui_scale_u32(12);
        uint32_t row_h = text_h + kwindow_ui_scale_u32(10);
        uint32_t titlebar_h = kwindow_ui_scale_u32(42);
        int32_t client_x = 0;
        int32_t path_y = 0;
        int32_t actions_y = 0;
        int32_t list_y = 0;
        int32_t status_y = 0;
        int32_t name_y = 0;
        int32_t list_h = 0;
        uint32_t client_w = 0u;
        uint32_t button_gap = kwindow_ui_scale_u32(8);
        int32_t gap8 = kwindow_ui_scale_i32(8);
        int32_t gap10 = kwindow_ui_scale_i32(10);
        uint32_t button_count = dialog_mode_ == FILE_EXPLORER_DIALOG_NONE && !InBin() ? 7u : 4u;
        uint32_t button_w = 1u;
        uint32_t used_w = 0u;
        uint32_t gap_total = 0u;
        uint32_t visible_rows = 0u;
        uint32_t name_h = path_h;
        uint32_t name_label_w = kwindow_ui_scale_u32(76);

        if (!root || root->kind != KGFX_OBJ_RECT)
            return;
        if (pad < 4)
            pad = 4;
        if (button_gap == 0u)
            button_gap = 1u;
        if (titlebar_h < 24u)
            titlebar_h = 24u;

        last_root_w_ = (int)root->u.rect.w;
        last_root_h_ = (int)root->u.rect.h;

        if (root->u.rect.w < 2u * (uint32_t)pad)
            return;

        client_x = pad;
        client_w = root->u.rect.w - 2u * (uint32_t)pad;
        path_y = (int32_t)titlebar_h + pad;
        actions_y = path_y + (int32_t)path_h + gap8;
        status_y = (int32_t)root->u.rect.h - pad - (int32_t)status_h;
        list_y = actions_y + (int32_t)action_h + gap10;
        if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
        {
            name_y = status_y - gap8 - (int32_t)name_h;
            list_h = name_y - gap8 - list_y;
        }
        else
        {
            list_h = status_y - gap8 - list_y;
        }

        if (list_h < (int32_t)row_h)
            list_h = (int32_t)row_h;

        ktextbox_set_bounds(path_box_, client_x, path_y, client_w, path_h);

        gap_total = button_gap * (button_count - 1u);
        used_w = (client_w > gap_total) ? (client_w - gap_total) : client_w;
        button_w = (button_count > 0u) ? (used_w / button_count) : client_w;
        if (button_w == 0u)
            button_w = 1u;

        LayoutButton(up_button_, client_x, actions_y, button_w, action_h, text_scale);
        LayoutButton(refresh_button_, client_x + (int32_t)(button_w + button_gap) * 1, actions_y, button_w, action_h, text_scale);
        LayoutButton(InBin()?rename_button_:new_folder_button_, client_x + (int32_t)(button_w + button_gap) * 2, actions_y, button_w, action_h, text_scale);
        LayoutButton(InBin()?delete_button_:new_file_button_, client_x + (int32_t)(button_w + button_gap) * 3, actions_y, button_w, action_h, text_scale);
        if (button_count==7u)
        {
            LayoutButton(open_with_button_, client_x + (int32_t)(button_w + button_gap) * 4, actions_y, button_w, action_h, text_scale);
            LayoutButton(rename_button_, client_x + (int32_t)(button_w + button_gap) * 5, actions_y, button_w, action_h, text_scale);
            LayoutButton(delete_button_, client_x + (int32_t)(button_w + button_gap) * 6, actions_y, button_w, action_h, text_scale);
        }

        if (kgfx_obj_ref(list_viewport_) && kgfx_obj_ref(list_viewport_)->kind == KGFX_OBJ_RECT)
        {
            kgfx_obj_ref(list_viewport_)->u.rect.x = client_x;
            kgfx_obj_ref(list_viewport_)->u.rect.y = list_y;
            kgfx_obj_ref(list_viewport_)->u.rect.w = client_w;
            kgfx_obj_ref(list_viewport_)->u.rect.h = (uint32_t)list_h;
        }

        if (kgfx_obj_ref(status_strip_) && kgfx_obj_ref(status_strip_)->kind == KGFX_OBJ_RECT)
        {
            kgfx_obj_ref(status_strip_)->u.rect.x = client_x;
            kgfx_obj_ref(status_strip_)->u.rect.y = status_y;
            kgfx_obj_ref(status_strip_)->u.rect.w = client_w;
            kgfx_obj_ref(status_strip_)->u.rect.h = status_h;
        }

        if (kgfx_obj_ref(status_text_) && kgfx_obj_ref(status_text_)->kind == KGFX_OBJ_TEXT)
        {
            kgfx_obj_ref(status_text_)->u.text.scale = text_scale;
            kgfx_obj_ref(status_text_)->u.text.x = gap8;
            kgfx_obj_ref(status_text_)->u.text.y = (int32_t)((status_h > text_h) ? (status_h - text_h) / 2u : 0u);
        }

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
        {
            if (kgfx_obj_ref(dialog_name_label_) && kgfx_obj_ref(dialog_name_label_)->kind == KGFX_OBJ_TEXT)
            {
                kgfx_obj_ref(dialog_name_label_)->u.text.scale = text_scale;
                kgfx_obj_ref(dialog_name_label_)->u.text.x = client_x;
                kgfx_obj_ref(dialog_name_label_)->u.text.y = name_y + (int32_t)((name_h > text_h) ? (name_h - text_h) / 2u : 0u);
            }

            if (client_w > name_label_w + button_gap)
                ktextbox_set_bounds(dialog_name_box_,
                                    client_x + (int32_t)name_label_w + (int32_t)button_gap,
                                    name_y,
                                    client_w - name_label_w - button_gap,
                                    name_h);
            else
                ktextbox_set_bounds(dialog_name_box_, client_x, name_y, client_w, name_h);
        }

        visible_rows = (uint32_t)(list_h / (int32_t)row_h);
        if (visible_rows == 0u)
            visible_rows = 1u;
        if (visible_rows > MAX_VISIBLE_ROWS)
            visible_rows = MAX_VISIBLE_ROWS;
        visible_rows_ = (int)visible_rows;

        for (uint32_t i = 0; i < MAX_VISIBLE_ROWS; ++i)
            LayoutRow(rows_[i], (int32_t)(i * row_h), client_w, row_h > 2u ? row_h - 2u : row_h);

        if (modal_mode_ != MODAL_NONE)
        {
            uint32_t modal_margin = kwindow_ui_scale_u32(14);
            uint32_t modal_button_w = kwindow_ui_scale_u32(92);
            uint32_t modal_input_y = kwindow_ui_scale_u32(92);
            uint32_t modal_title_y = kwindow_ui_scale_u32(12);
            uint32_t modal_body_y = kwindow_ui_scale_u32(40);
            uint32_t modal_error_choice_y = kwindow_ui_scale_u32(94);
            uint32_t modal_error_input_y = kwindow_ui_scale_u32(128);
            uint32_t modal_w_limit = kwindow_ui_scale_u32(460);
            uint8_t choice_modal = (Dangerous() || modal_mode_ == MODAL_OPEN_WITH) ? 1u : 0u;
            uint8_t three_buttons = (modal_mode_ == MODAL_OPEN_WITH && (SelectedIsSacScript() || SelectedIsImage())) ? 1u : 0u;
            uint32_t modal_w = client_w > modal_w_limit ? modal_w_limit : client_w;
            uint32_t modal_h = choice_modal ? kwindow_ui_scale_u32(162) : kwindow_ui_scale_u32(198);
            int32_t modal_x = ((int32_t)root->u.rect.w - (int32_t)modal_w) / 2;
            int32_t modal_y = ((int32_t)root->u.rect.h - (int32_t)modal_h) / 2;
            if (modal_margin < 6u)
                modal_margin = 6u;
            if (modal_button_w < 54u)
                modal_button_w = 54u;
            if (modal_h < action_h + modal_margin * 2u)
                modal_h = action_h + modal_margin * 2u;

            if (kgfx_obj_ref(modal_backdrop_) && kgfx_obj_ref(modal_backdrop_)->kind == KGFX_OBJ_RECT)
            {
                kgfx_obj_ref(modal_backdrop_)->u.rect.x = 0;
                kgfx_obj_ref(modal_backdrop_)->u.rect.y = 0;
                kgfx_obj_ref(modal_backdrop_)->u.rect.w = root->u.rect.w;
                kgfx_obj_ref(modal_backdrop_)->u.rect.h = root->u.rect.h;
            }

            if (kgfx_obj_ref(modal_panel_) && kgfx_obj_ref(modal_panel_)->kind == KGFX_OBJ_RECT)
            {
                kgfx_obj_ref(modal_panel_)->u.rect.x = modal_x;
                kgfx_obj_ref(modal_panel_)->u.rect.y = modal_y;
                kgfx_obj_ref(modal_panel_)->u.rect.w = modal_w;
                kgfx_obj_ref(modal_panel_)->u.rect.h = modal_h;
            }

            if (kgfx_obj_ref(modal_title_) && kgfx_obj_ref(modal_title_)->kind == KGFX_OBJ_TEXT)
            {
                kgfx_obj_ref(modal_title_)->u.text.scale = text_scale;
                kgfx_obj_ref(modal_title_)->u.text.x = (int32_t)modal_margin;
                kgfx_obj_ref(modal_title_)->u.text.y = (int32_t)modal_title_y;
            }

            if (kgfx_obj_ref(modal_body_) && kgfx_obj_ref(modal_body_)->kind == KGFX_OBJ_TEXT)
            {
                kgfx_obj_ref(modal_body_)->u.text.scale = text_scale;
                kgfx_obj_ref(modal_body_)->u.text.x = (int32_t)modal_margin;
                kgfx_obj_ref(modal_body_)->u.text.y = (int32_t)modal_body_y;
            }

            if (!choice_modal)
                ktextbox_set_bounds(modal_input_, (int32_t)modal_margin, (int32_t)modal_input_y, modal_w - modal_margin * 2u, text_h + kwindow_ui_scale_u32(12));

            if (kgfx_obj_ref(modal_error_) && kgfx_obj_ref(modal_error_)->kind == KGFX_OBJ_TEXT)
            {
                kgfx_obj_ref(modal_error_)->u.text.scale = text_scale;
                kgfx_obj_ref(modal_error_)->u.text.x = (int32_t)modal_margin;
                kgfx_obj_ref(modal_error_)->u.text.y = (int32_t)(choice_modal ? modal_error_choice_y : modal_error_input_y);
            }

            if (three_buttons)
            {
                LayoutButton(modal_confirm_button_, (int32_t)modal_w - (int32_t)modal_margin - (int32_t)modal_button_w * 3 - (int32_t)button_gap * 2, (int32_t)modal_h - (int32_t)modal_margin - (int32_t)action_h, modal_button_w, action_h, text_scale);
                LayoutButton(modal_extra_button_, (int32_t)modal_w - (int32_t)modal_margin - (int32_t)modal_button_w * 2 - (int32_t)button_gap, (int32_t)modal_h - (int32_t)modal_margin - (int32_t)action_h, modal_button_w, action_h, text_scale);
                LayoutButton(modal_cancel_button_, (int32_t)modal_w - (int32_t)modal_margin - (int32_t)modal_button_w, (int32_t)modal_h - (int32_t)modal_margin - (int32_t)action_h, modal_button_w, action_h, text_scale);
            }
            else
            {
                LayoutButton(modal_confirm_button_, (int32_t)modal_w - (int32_t)modal_margin - (int32_t)modal_button_w * 2 - (int32_t)button_gap, (int32_t)modal_h - (int32_t)modal_margin - (int32_t)action_h, modal_button_w, action_h, text_scale);
                LayoutButton(modal_cancel_button_, (int32_t)modal_w - (int32_t)modal_margin - (int32_t)modal_button_w, (int32_t)modal_h - (int32_t)modal_margin - (int32_t)action_h, modal_button_w, action_h, text_scale);
            }
        }

        ClampScroll();
        layout_dirty_ = 0u;
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
    }

    void FileExplorer::SetObjectVisible(kgfx_obj_handle handle, uint8_t visible)
    {
        kgfx_obj *obj = kgfx_obj_ref(handle);
        if (obj)
            obj->visible = visible ? 1u : 0u;
    }

    void FileExplorer::SetButtonVisible(LabeledButton &button, uint8_t visible)
    {
        SetObjectVisible(kbutton_root(button.button), visible);
    }

    void FileExplorer::SetTextboxVisible(ktextbox_handle handle, uint8_t visible)
    {
        SetObjectVisible(ktextbox_root(handle), visible);
    }

    void FileExplorer::SetRowVisible(RowSlot &row, uint8_t visible)
    {
        SetObjectVisible(kbutton_root(row.button), visible);
    }

    void FileExplorer::RefreshStatusVisual(void)
    {
        kgfx_obj *status = kgfx_obj_ref(status_text_);

        if (!status || status->kind != KGFX_OBJ_TEXT)
            return;

        status->fill = status_color_;
        status->u.text.text = status_buffer_;
    }

    void FileExplorer::SetStatus(const char *text, kcolor color)
    {
        if (strings_equal(status_buffer_, text) &&
            status_color_.r == color.r &&
            status_color_.g == color.g &&
            status_color_.b == color.b)
            return;

        copy_text(status_buffer_, sizeof(status_buffer_), text);
        status_color_ = color;
        RefreshStatusVisual();
    }

    void FileExplorer::SetFsErrorStatus(const char *prefix)
    {
        char message[STATUS_CAP];

        message[0] = 0;
        append_text(message, sizeof(message), prefix ? prefix : "filesystem error");
        append_text(message, sizeof(message), " rc=");
        append_uint(message, sizeof(message), (uint32_t)kfile_last_result());
        SetStatus(message, rgb(255, 140, 140));
    }

    int FileExplorer::BuildSelectedRawPath(char *out, uint32_t cap) const
    {
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return -1;
        return dihos_path_join_raw(current_raw_, entries_[selected_index_].name, out, cap);
    }

    int FileExplorer::BuildSelectedFriendlyPath(char *out, uint32_t cap) const
    {
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return -1;
        return dihos_path_join_friendly(current_dir_, entries_[selected_index_].name, out, cap);
    }

    void FileExplorer::ShowDefaultStatus(void)
    {
        char message[STATUS_CAP];

        message[0] = 0;

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_OPEN_FILE)
        {
            if (selected_index_ >= 0 && selected_index_ < entry_count_ && !entries_[selected_index_].is_dir)
            {
                char friendly[DIHOS_PATH_CAP];

                append_text(message, sizeof(message), "open ");
                if (BuildSelectedFriendlyPath(friendly, sizeof(friendly)) == 0)
                    append_text(message, sizeof(message), friendly);
                else
                    append_text(message, sizeof(message), entries_[selected_index_].name);
            }
            else
            {
                append_text(message, sizeof(message), "choose a file in ");
                append_text(message, sizeof(message), current_dir_);
            }

            SetStatus(message, rgb(255, 214, 120));
            return;
        }

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
        {
            const char *name = ktextbox_text(dialog_name_box_);

            if (name && name[0])
            {
                append_text(message, sizeof(message), "save as ");
                append_text(message, sizeof(message), current_dir_);
                if (!strings_equal(current_dir_, "/"))
                    append_text(message, sizeof(message), "/");
                append_text(message, sizeof(message), name);
            }
            else
            {
                append_text(message, sizeof(message), "choose a folder and enter a file name");
            }

            SetStatus(message, rgb(255, 214, 120));
            return;
        }

        if (truncated_)
        {
            append_text(message, sizeof(message), "showing first ");
            append_uint(message, sizeof(message), MAX_ENTRIES);
            append_text(message, sizeof(message), " items in ");
            append_text(message, sizeof(message), current_dir_);
            SetStatus(message, rgb(255, 214, 120));
            return;
        }

        if (selected_index_ >= 0 && selected_index_ < entry_count_)
        {
            char friendly[DIHOS_PATH_CAP];

            if (BuildSelectedFriendlyPath(friendly, sizeof(friendly)) == 0)
                append_text(message, sizeof(message), friendly);
            else
                append_text(message, sizeof(message), entries_[selected_index_].name);

            append_text(message, sizeof(message), entries_[selected_index_].is_dir ? " [dir]" : " [file]");
            if (!entries_[selected_index_].is_dir)
            {
                append_text(message, sizeof(message), " ");
                append_uint(message, sizeof(message), entries_[selected_index_].size);
                append_text(message, sizeof(message), " bytes");
            }

            SetStatus(message, rgb(222, 228, 238));
            return;
        }

        if (!storage_writable_ && dialog_mode_ == FILE_EXPLORER_DIALOG_NONE)
        {
            append_text(message, sizeof(message), current_dir_);
            append_text(message, sizeof(message), " (read-only, ");
            append_uint(message, sizeof(message), (uint32_t)entry_count_);
            append_text(message, sizeof(message), entry_count_ == 1 ? " item)" : " items)");
            SetStatus(message, rgb(255, 214, 120));
            return;
        }

        append_text(message, sizeof(message), current_dir_);
        append_text(message, sizeof(message), " (");
        append_uint(message, sizeof(message), (uint32_t)entry_count_);
        append_text(message, sizeof(message), entry_count_ == 1 ? " item)" : " items)");
        SetStatus(message, rgb(182, 198, 220));
    }

    void FileExplorer::ResetDoubleClick(void)
    {
        last_click_index_ = -1;
        last_click_frame_ = 0u;
    }

    void FileExplorer::SelectEntry(int idx)
    {
        if (idx < 0 || idx >= entry_count_)
        {
            selected_index_ = -1;
            actions_dirty_ = 1u;
            rows_dirty_ = 1u;
            ShowDefaultStatus();
            return;
        }

        selected_index_ = idx;
        EnsureSelectionVisible();
        ResetDoubleClick();
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
        ShowDefaultStatus();
    }

    int FileExplorer::PathExists(const char *raw, uint8_t *is_dir_out) const
    {
        KDir dir;
        KFile file;

        if (is_dir_out)
            *is_dir_out = 0u;

        if (!raw || !raw[0])
            return 0;

        if (kdir_open(&dir, raw) == 0)
        {
            kdir_close(&dir);
            if (is_dir_out)
                *is_dir_out = 1u;
            return 1;
        }

        if (kfile_open(&file, raw, KFILE_READ) == 0)
        {
            kfile_close(&file);
            if (is_dir_out)
                *is_dir_out = 0u;
            return 1;
        }

        return 0;
    }

    int FileExplorer::DirectoryIsEmpty(const char *raw) const
    {
        KDir dir;
        kdirent ent;
        int rc = 0;

        if (kdir_open(&dir, raw) != 0)
            return 0;

        rc = kdir_next(&dir, &ent);
        kdir_close(&dir);
        return rc == 0;
    }

    int FileExplorer::ValidateSegmentName(const char *name)
    {
        if (!name || !name[0])
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "name cannot be empty");
            return -1;
        }

        if (strings_equal(name, ".") || strings_equal(name, ".."))
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "'.' and '..' are not allowed");
            return -1;
        }

        for (uint32_t i = 0; name[i]; ++i)
        {
            if (name[i] == '/' || name[i] == '\\' || name[i] == ':')
            {
                copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "use a single name without /, \\, or :");
                return -1;
            }
        }

        modal_error_buffer_[0] = 0;
        return 0;
    }

    void FileExplorer::SortEntries(void)
    {
        for (int i = 1; i < entry_count_; ++i)
        {
            Entry key = entries_[i];
            int j = i - 1;

            while (j >= 0)
            {
                int should_move = 0;

                if (entries_[j].is_dir != key.is_dir)
                    should_move = entries_[j].is_dir < key.is_dir;
                else if (strcmp(entries_[j].name, key.name) > 0)
                    should_move = 1;

                if (!should_move)
                    break;

                entries_[j + 1] = entries_[j];
                --j;
            }

            entries_[j + 1] = key;
        }
    }

    void FileExplorer::InsertEntrySorted(const kdirent &entry)
    {
        Entry item;
        int insert_at = entry_count_;

        if (entry_count_ >= MAX_ENTRIES)
        {
            truncated_ = 1u;
            return;
        }

        copy_text(item.name, sizeof(item.name), entry.name);
        item.is_dir = entry.is_dir;
        item.size = entry.size;
        for (int i = 0; i < entry_count_; ++i)
        {
            if ((entries_[i].is_dir != item.is_dir && entries_[i].is_dir < item.is_dir) ||
                (entries_[i].is_dir == item.is_dir && strcmp(entries_[i].name, item.name) > 0))
            {
                insert_at = i;
                break;
            }
        }
        for (int i = entry_count_; i > insert_at; --i)
            entries_[i] = entries_[i - 1];
        entries_[insert_at] = item;
        ++entry_count_;
    }

    void FileExplorer::FinishBusy(const char *status, kcolor color)
    {
        busy_mode_ = BUSY_NONE;
        busy_phase_ = 0u;
        (void)kmouse_set_cursor((kmouse_cursor)busy_saved_cursor_);
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
        if (status && status[0])
            SetStatus(status, color);
        else
            ShowDefaultStatus();
    }

    int FileExplorer::BeginReload(const char *preferred_name, const char *success_text,
                                  kcolor success_color, const char *failure_text)
    {
        if (busy_mode_ != BUSY_NONE)
            return -1;
        if (preferred_name && preferred_name[0])
            copy_text(busy_preferred_, sizeof(busy_preferred_), preferred_name);
        else if (selected_index_ >= 0 && selected_index_ < entry_count_)
            copy_text(busy_preferred_, sizeof(busy_preferred_), entries_[selected_index_].name);
        else
            busy_preferred_[0] = 0;
        copy_text(busy_success_, sizeof(busy_success_), success_text);
        copy_text(busy_failure_, sizeof(busy_failure_), failure_text);
        busy_success_color_ = success_color;
        busy_saved_cursor_ = (uint32_t)kmouse_current_cursor();
        busy_mode_ = BUSY_RELOAD;
        busy_phase_ = 0u;
        actions_dirty_ = 1u;
        return 0;
    }

    int FileExplorer::BeginProgramLaunch(const char *raw_path, const char *friendly_path,
                                         const char *arg_raw_path, const char *arg_friendly_path,
                                         uint32_t flags, const char *success_text)
    {
        if (busy_mode_ != BUSY_NONE || !raw_path || !raw_path[0])
            return -1;
        copy_text(busy_path_, sizeof(busy_path_), raw_path);
        copy_text(busy_friendly_, sizeof(busy_friendly_), friendly_path);
        copy_text(busy_arg_raw_, sizeof(busy_arg_raw_), arg_raw_path);
        copy_text(busy_arg_friendly_, sizeof(busy_arg_friendly_), arg_friendly_path);
        copy_text(busy_success_, sizeof(busy_success_), success_text);
        copy_text(busy_failure_, sizeof(busy_failure_), "unable to open app");
        busy_success_color_ = rgb(148, 232, 180);
        busy_saved_cursor_ = (uint32_t)kmouse_current_cursor();
        busy_launch_flags_ = flags;
        busy_mode_ = BUSY_LAUNCH_PROGRAM;
        busy_phase_ = 0u;
        actions_dirty_ = 1u;
        SetStatus("Opening app...", rgb(255, 214, 120));
        return 0;
    }

    int FileExplorer::BeginTextOpen(const char *raw_path, const char *friendly_path)
    {
        if (busy_mode_ != BUSY_NONE || !raw_path || !raw_path[0])
            return -1;
        copy_text(busy_path_, sizeof(busy_path_), raw_path);
        copy_text(busy_friendly_, sizeof(busy_friendly_), friendly_path);
        copy_text(busy_success_, sizeof(busy_success_), "opened in text editor");
        copy_text(busy_failure_, sizeof(busy_failure_), "unable to open file in text editor");
        busy_success_color_ = rgb(148, 232, 180);
        busy_saved_cursor_ = (uint32_t)kmouse_current_cursor();
        busy_mode_ = BUSY_OPEN_TEXT;
        busy_phase_ = 0u;
        actions_dirty_ = 1u;
        SetStatus("Opening text editor...", rgb(255, 214, 120));
        return 0;
    }

    void FileExplorer::BeginWindowBusyPump(void)
    {
        if (window_.idx >= 0)
            kbusy_begin_window(window_);
        else
            kbusy_begin();
    }

    void FileExplorer::UpdateBusy(void)
    {
        if (kwindow_point_can_receive_input(window_, kmouse_x(), kmouse_y()))
            (void)kmouse_set_cursor(KMOUSE_CURSOR_WAIT);
        else if (kmouse_current_cursor() == KMOUSE_CURSOR_WAIT)
            (void)kmouse_set_cursor((kmouse_cursor)busy_saved_cursor_);

        if (busy_mode_ == BUSY_LAUNCH_PROGRAM)
        {
            int rc;
            if (busy_phase_++ == 0u)
                return;
            BeginWindowBusyPump();
            rc = terminal_open_program_with_arg_ex(
                busy_path_, busy_friendly_,
                busy_arg_raw_[0] ? busy_arg_raw_ : 0,
                busy_arg_friendly_[0] ? busy_arg_friendly_ : 0,
                busy_launch_flags_);
            kbusy_end();
            if(!rc && busy_arg_raw_[0])desktop_shell_recent(busy_arg_raw_,0,0);
            FinishBusy(rc == 0 ? busy_success_ : busy_failure_,
                       rc == 0 ? busy_success_color_ : rgb(255, 140, 140));
            return;
        }

        if (busy_mode_ == BUSY_OPEN_TEXT)
        {
            int rc;
            if (busy_phase_++ == 0u)
                return;
            BeginWindowBusyPump();
            rc = text_editor_open_path(busy_path_, busy_friendly_);
            kbusy_end();
            FinishBusy(rc == 0 ? busy_success_ : busy_failure_,
                       rc == 0 ? busy_success_color_ : rgb(255, 140, 140));
            return;
        }

        if (busy_mode_ == BUSY_DELETE)
        {
            if (busy_phase_++ == 0u)
                return;
            BeginWindowBusyPump();
            int rc = kfile_unlink(busy_path_);
            if(!rc)desktop_shell_files_changed(busy_path_);
            kbusy_end();
            if (rc != 0)
            {
                FinishBusy("unable to delete entry", rgb(255, 140, 140));
                return;
            }
            busy_mode_ = BUSY_RELOAD;
            busy_phase_ = 0u;
            return;
        }

        if (busy_mode_ != BUSY_RELOAD)
            return;
        if (busy_phase_ == 0u)
        {
            entry_count_ = 0;
            selected_index_ = -1;
            scroll_top_ = 0;
            truncated_ = 0u;
            rows_dirty_ = 1u;
            if (kdir_open(&busy_dir_, current_raw_) != 0)
            {
                char message[STATUS_CAP];
                message[0] = 0;
                append_text(message, sizeof(message), busy_failure_);
                append_text(message, sizeof(message), " rc=");
                append_uint(message, sizeof(message), (uint32_t)kfile_last_result());
                FinishBusy(message, rgb(255, 140, 140));
                return;
            }
            busy_phase_ = 1u;
            return;
        }

        for (uint32_t count = 0u; count < 12u; ++count)
        {
            kdirent entry;
            int rc = kdir_next(&busy_dir_, &entry);
            if (rc < 0)
            {
                kdir_close(&busy_dir_);
                char message[STATUS_CAP];
                message[0] = 0;
                append_text(message, sizeof(message), busy_failure_);
                append_text(message, sizeof(message), " rc=");
                append_uint(message, sizeof(message), (uint32_t)kfile_last_result());
                FinishBusy(message, rgb(255, 140, 140));
                return;
            }
            if (rc == 0 || entry_count_ >= MAX_ENTRIES)
            {
                if (entry_count_ >= MAX_ENTRIES)
                    truncated_ = 1u;
                kdir_close(&busy_dir_);
                if (busy_preferred_[0])
                    for (int i = 0; i < entry_count_; ++i)
                        if (strings_equal(entries_[i].name, busy_preferred_))
                        {
                            selected_index_ = i;
                            break;
                        }
                EnsureSelectionVisible();
                ResetDoubleClick();
                if(!dialog_host_ && !InBin())desktop_shell_recent(current_raw_,1,0);
                FinishBusy(busy_success_, busy_success_color_);
                return;
            }
            if(picker_accepts(filter_,entry.name,entry.is_dir))InsertEntrySorted(entry);
        }
        rows_dirty_ = 1u;
    }

    int FileExplorer::ReloadDirectory(const char *preferred_name)
    {
        KDir dir;
        kdirent ent;
        int rc = 0;
        char selected_name[256];
        uint8_t want_selected_name = 0u;

        if (preferred_name && preferred_name[0])
        {
            copy_text(selected_name, sizeof(selected_name), preferred_name);
            want_selected_name = 1u;
        }
        else if (selected_index_ >= 0 && selected_index_ < entry_count_)
        {
            copy_text(selected_name, sizeof(selected_name), entries_[selected_index_].name);
            want_selected_name = 1u;
        }
        else
        {
            selected_name[0] = 0;
        }

        entry_count_ = 0;
        selected_index_ = -1;
        scroll_top_ = 0;
        truncated_ = 0u;
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;

        if (kdir_open(&dir, current_raw_) != 0)
            return -1;

        for (;;)
        {
            rc = kdir_next(&dir, &ent);
            if (rc <= 0)
                break;
            if(!picker_accepts(filter_,ent.name,ent.is_dir))continue;

            if (entry_count_ >= MAX_ENTRIES)
            {
                truncated_ = 1u;
                break;
            }

            copy_text(entries_[entry_count_].name, sizeof(entries_[entry_count_].name), ent.name);
            entries_[entry_count_].is_dir = ent.is_dir;
            entries_[entry_count_].size = ent.size;
            ++entry_count_;
        }

        kdir_close(&dir);

        if (rc < 0)
            return -1;

        SortEntries();

        if (want_selected_name)
        {
            for (int i = 0; i < entry_count_; ++i)
            {
                if (strings_equal(entries_[i].name, selected_name))
                {
                    selected_index_ = i;
                    break;
                }
            }
        }

        EnsureSelectionVisible();
        ResetDoubleClick();
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
        return 0;
    }

    int FileExplorer::NavigateTo(const char *input)
    {
        char input_copy[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];
        char raw[DIHOS_PATH_CAP];
        uint8_t is_dir = 0u;

        copy_text(input_copy, sizeof(input_copy), input);

        if (dihos_path_resolve_raw(current_dir_, input_copy, friendly, sizeof(friendly), raw, sizeof(raw)) != 0)
        {
            SetStatus("invalid path", rgb(255, 140, 140));
            ktextbox_set_text(path_box_, current_dir_);
            return -1;
        }

        if (!PathExists(raw, &is_dir))
        {
            SetStatus("path not found", rgb(255, 140, 140));
            ktextbox_set_text(path_box_, current_dir_);
            return -1;
        }

        if (!is_dir)
        {
            SetStatus("that path is not a directory", rgb(255, 170, 120));
            ktextbox_set_text(path_box_, current_dir_);
            return -1;
        }

        copy_text(current_dir_, sizeof(current_dir_), friendly);
        copy_text(current_raw_, sizeof(current_raw_), raw);
        layout_dirty_=1u;
        bin_changed_=false;
        if(!dialog_host_)kwindow_set_title(window_,InBin()?"Recycle Bin":"File Explorer");
        ktextbox_set_text(path_box_, current_dir_);

        SetStatus("Opening directory...", rgb(182, 198, 220));
        if (BeginReload(0, "", rgb(182, 198, 220), "unable to open directory") != 0)
        {
            SetStatus("unable to open directory", rgb(255, 140, 140));
            return -1;
        }
        return 0;
    }

    void FileExplorer::RefreshDirectory(void)
    {
        SetStatus("Refreshing...", rgb(182, 198, 220));
        if (BeginReload(0, "directory refreshed", rgb(148, 232, 180),
                        "unable to refresh directory") != 0)
        {
            SetStatus("unable to refresh directory", rgb(255, 140, 140));
            return;
        }
    }

    void FileExplorer::SyncActionStates(void)
    {
        uint8_t modal_active = modal_mode_ != MODAL_NONE;
        uint8_t busy_active = busy_mode_ != BUSY_NONE;
        uint8_t input_blocked = (modal_active || busy_active) ? 1u : 0u;
        uint8_t dialog_active = dialog_mode_ != FILE_EXPLORER_DIALOG_NONE;
        uint8_t save_dialog = dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE;
        uint8_t has_selection = (selected_index_ >= 0 && selected_index_ < entry_count_) ? 1u : 0u;
        uint8_t selected_file = (has_selection && !entries_[selected_index_].is_dir) ? 1u : 0u;
        uint8_t is_root = strings_equal(current_dir_, "/") ? 1u : 0u;

        RefreshActionLabels();
        ktextbox_set_enabled(path_box_, input_blocked ? 0u : 1u);
        kbutton_set_enabled(up_button_.button, (!input_blocked && !is_root) ? 1u : 0u);
        kbutton_set_enabled(refresh_button_.button, input_blocked ? 0u : 1u);
        kbutton_set_enabled(new_folder_button_.button,
                            (!input_blocked && (dialog_active || storage_writable_)) ? 1u : 0u);
        kbutton_set_enabled(new_file_button_.button,
                            (!input_blocked && (dialog_active || storage_writable_)) ? 1u : 0u);
        kbutton_set_enabled(open_with_button_.button, (!dialog_active && !input_blocked && selected_file) ? 1u : 0u);
        kbutton_set_enabled(rename_button_.button, (!dialog_active && !input_blocked && storage_writable_ && has_selection) ? 1u : 0u);
        kbutton_set_enabled(delete_button_.button, (!dialog_active && !input_blocked && storage_writable_ && has_selection) ? 1u : 0u);

        SetButtonVisible(new_folder_button_, !InBin());
        SetButtonVisible(new_file_button_, !InBin());
        SetButtonVisible(open_with_button_, !dialog_active && !InBin());
        SetButtonVisible(rename_button_, dialog_active ? 0u : 1u);
        SetButtonVisible(delete_button_, dialog_active ? 0u : 1u);
        SetObjectVisible(dialog_name_label_, save_dialog ? 1u : 0u);
        SetTextboxVisible(dialog_name_box_, save_dialog ? 1u : 0u);
        ktextbox_set_enabled(dialog_name_box_, (save_dialog && !input_blocked) ? 1u : 0u);

        for (int i = 0; i < MAX_VISIBLE_ROWS; ++i)
        {
            if (rows_[i].entry_index >= 0 && i < visible_rows_)
                kbutton_set_enabled(rows_[i].button, input_blocked ? 0u : 1u);
            else
                kbutton_set_enabled(rows_[i].button, 0u);
        }

        if (modal_active)
        {
            SetObjectVisible(modal_backdrop_, 1u);
            SetObjectVisible(modal_panel_, 1u);
            SetObjectVisible(modal_title_, 1u);
            SetObjectVisible(modal_body_, 1u);
            SetObjectVisible(modal_error_, modal_error_buffer_[0] ? 1u : 0u);
            SetButtonVisible(modal_confirm_button_, 1u);
            SetButtonVisible(modal_extra_button_,
                             (modal_mode_ == MODAL_OPEN_WITH && (SelectedIsSacScript() || SelectedIsImage())) ? 1u : 0u);
            SetButtonVisible(modal_cancel_button_, 1u);
            kbutton_set_enabled(modal_confirm_button_.button, 1u);
            kbutton_set_enabled(modal_extra_button_.button,
                                (modal_mode_ == MODAL_OPEN_WITH && (SelectedIsSacScript() || SelectedIsImage())) ? 1u : 0u);
            kbutton_set_enabled(modal_cancel_button_.button, 1u);

            if (Dangerous() || modal_mode_ == MODAL_OPEN_WITH)
            {
                SetTextboxVisible(modal_input_, 0u);
                ktextbox_set_enabled(modal_input_, 0u);
            }
            else
            {
                SetTextboxVisible(modal_input_, 1u);
                ktextbox_set_enabled(modal_input_, 1u);
            }
        }
        else
        {
            SetObjectVisible(modal_backdrop_, 0u);
            SetObjectVisible(modal_panel_, 0u);
            SetObjectVisible(modal_title_, 0u);
            SetObjectVisible(modal_body_, 0u);
            SetObjectVisible(modal_error_, 0u);
            SetTextboxVisible(modal_input_, 0u);
            SetButtonVisible(modal_confirm_button_, 0u);
            SetButtonVisible(modal_extra_button_, 0u);
            SetButtonVisible(modal_cancel_button_, 0u);
            ktextbox_set_enabled(modal_input_, 0u);
            kbutton_set_enabled(modal_confirm_button_.button, 0u);
            kbutton_set_enabled(modal_extra_button_.button, 0u);
            kbutton_set_enabled(modal_cancel_button_.button, 0u);
        }

        actions_dirty_ = 0u;
    }

    void FileExplorer::SyncRows(void)
    {
        auto view=kgfx_obj_ref(list_viewport_);
        if(!view)return;
        int width=file_list_.layout(0,0,view->u.rect.w,view->u.rect.h,entry_count_,visible_rows_,scroll_top_);
        scroll_top_=(int)file_list_.scroll.first;
        for (int i = 0; i < MAX_VISIBLE_ROWS; ++i)
        {
            if(auto row=kgfx_obj_ref(kbutton_root(rows_[i].button)))row->u.rect.w=width;
            int entry_index = scroll_top_ + i;
            kgfx_obj *icon = kgfx_obj_ref(rows_[i].icon);
            kgfx_obj *name = kgfx_obj_ref(rows_[i].name);

            if (i >= visible_rows_ || entry_index >= entry_count_)
            {
                rows_[i].entry_index = -1;
                SetRowVisible(rows_[i], 0u);
                continue;
            }

            rows_[i].entry_index = entry_index;
            SetRowVisible(rows_[i], 1u);

            if (entries_[entry_index].is_dir)
            {
                if (icon && icon->kind == KGFX_OBJ_TEXT)
                {
                    icon->u.text.text = kFolderIcon;
                    icon->fill = rgb(248, 205, 90);
                }
            }
            else
            {
                if (icon && icon->kind == KGFX_OBJ_TEXT)
                {
                    icon->u.text.text = kFileIcon;
                    icon->fill = rgb(149, 211, 255);
                }
            }

            if (name && name->kind == KGFX_OBJ_TEXT)
                name->u.text.text = entries_[entry_index].name;

            kbutton_set_style(rows_[i].button, (entry_index == selected_index_) ? &row_selected_style_ : &row_style_);
        }

        rows_dirty_ = 0u;
    }

    void FileExplorer::HandleMouseWheel(void)
    {
        auto view=kgfx_obj_ref(list_viewport_),root=RootObject();
        if(!root || !view || modal_mode_!=MODAL_NONE)return;
        if(file_list_.update(window_,root->u.rect.x+view->u.rect.x,
                             root->u.rect.y+view->u.rect.y,SCROLL_LINES_PER_WHEEL)){
            scroll_top_=(int)file_list_.scroll.first;
            rows_dirty_=actions_dirty_=1;
            ResetDoubleClick();
        }
    }

    void FileExplorer::HandleListKeys()
    {
        if(!kwindow_focused(window_) || (kmouse_buttons()&1))return;
        bool path=ktextbox_focused(path_box_),name=ktextbox_focused(dialog_name_box_);
        bool save=dialog_mode_==FILE_EXPLORER_DIALOG_SAVE_FILE;
        bool ctrl=kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL);
        if(kinput_key_pressed(KEY_ESCAPE) && dialog_mode_!=FILE_EXPLORER_DIALOG_NONE){
            kinput_consume_key(KEY_ESCAPE);
            FinishDialog(0,0,0);return;
        }
        if(ctrl && kinput_key_pressed(KEY_L)){
            kinput_consume_key(KEY_L);
            ktextbox_set_focus(path_box_,1);return;
        }
        if(kinput_key_pressed(KEY_TAB)){
            kinput_consume_key(KEY_TAB);
            bool back=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT);
            int fields=save?3:2;
            int target=((path?0:name?2:1)+(back?fields-1:1))%fields;
            ktextbox_set_focus(path_box_,target==0);
            ktextbox_set_focus(dialog_name_box_,target==2);
            if(target==1 && selected_index_<0 && entry_count_)SelectEntry(scroll_top_);
            return;
        }
        if(ctrl || kinput_key_down(KEY_LGUI) || kinput_key_down(KEY_RGUI))return;
        if((kinput_key_down(KEY_LALT)||kinput_key_down(KEY_RALT)) && kinput_key_pressed(KEY_UP)){
            kinput_consume_key(KEY_UP);
            if(!strings_equal(current_dir_,"/"))NavigateTo("..");
            return;
        }
        if(path || name)return;
        const uint8_t keys[]={KEY_UP,KEY_DOWN,KEY_PAGEUP,KEY_PAGEDOWN,KEY_HOME,KEY_END,
                              KEY_ENTER,KEY_KP_ENTER,KEY_F2,KEY_DELETE,KEY_F5};
        for(auto key:keys)if(kinput_key_pressed(key)){
            kinput_consume_key(key);
            if(key==KEY_F5){RefreshDirectory();return;}
            if(!entry_count_)return;
            if(key==KEY_ENTER || key==KEY_KP_ENTER){ActivateSelection();return;}
            if(key==KEY_F2){if(!InBin())OpenRenameModal();return;}
            if(key==KEY_DELETE){OpenDeleteModal();return;}
            int next=selected_index_;
            if(key==KEY_HOME)next=0;
            else if(key==KEY_END)next=entry_count_-1;
            else if(next<0)next=scroll_top_;
            else next+=key==KEY_UP?-1:key==KEY_DOWN?1:key==KEY_PAGEUP?-visible_rows_:visible_rows_;
            SelectEntry(next<0?0:next>=entry_count_?entry_count_-1:next);
            return;
        }
    }

    void FileExplorer::ActivateSelection(void)
    {
        if(InBin()){
            SetStatus("Restore the item to open it",rgb(182,198,220));
            return;
        }
        char raw[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];

        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return;

        if (entries_[selected_index_].is_dir)
        {
            if (BuildSelectedFriendlyPath(friendly, sizeof(friendly)) == 0)
                (void)NavigateTo(friendly);
            return;
        }

        if (BuildSelectedRawPath(raw, sizeof(raw)) != 0 ||
            BuildSelectedFriendlyPath(friendly, sizeof(friendly)) != 0)
        {
            SetStatus("unable to resolve selected file", rgb(255, 140, 140));
            return;
        }

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_OPEN_FILE)
        {
            FinishDialog(1, raw, friendly);
            return;
        }

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
        {
            ktextbox_set_text(dialog_name_box_, entries_[selected_index_].name);
            CommitDialogSelection();
            return;
        }

        if(desktop_shell_open_associated(raw,0))return;
        if (SelectedIsSacScript())
        {
            RunSelectedScript();
            return;
        }

        if (SelectedIsImage())
        {
            OpenSelectedInImageViewer();
            return;
        }

        OpenSelectedInTextEditor();
    }

    int FileExplorer::SelectedIsSacScript(void) const
    {
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return 0;
        if (entries_[selected_index_].is_dir)
            return 0;
        return has_sac_extension(entries_[selected_index_].name);
    }

    int FileExplorer::SelectedIsImage(void) const
    {
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return 0;
        if (entries_[selected_index_].is_dir)
            return 0;
        return has_image_extension(entries_[selected_index_].name);
    }

    void FileExplorer::RunSelectedScript(void)
    {
        char raw[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];
        int is_sacx = 0;

        if (BuildSelectedRawPath(raw, sizeof(raw)) != 0 ||
            BuildSelectedFriendlyPath(friendly, sizeof(friendly)) != 0)
        {
            SetStatus("unable to resolve selected app", rgb(255, 140, 140));
            return;
        }

        is_sacx = has_sacx_extension(entries_[selected_index_].name);

        if (BeginProgramLaunch(raw, friendly, 0, 0, TERMINAL_OPEN_FLAG_NONE,
                               is_sacx ? "running SACX app" : "running SAC script") != 0)
        {
            SetStatus("unable to open app terminal", rgb(255, 140, 140));
            return;
        }
    }

    void FileExplorer::OpenSelectedInImageViewer(void)
    {
        char raw[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];

        if (BuildSelectedRawPath(raw, sizeof(raw)) != 0 ||
            BuildSelectedFriendlyPath(friendly, sizeof(friendly)) != 0)
        {
            SetStatus("unable to resolve selected image", rgb(255, 140, 140));
            return;
        }

        if(LaunchImage(raw,friendly)!=0)
            SetStatus("unable to open Dihcasso", rgb(255, 140, 140));
    }

    int FileExplorer::LaunchImage(const char *raw,const char *friendly)
    {
        KFile app_file={};
        const char *app_raw=kImageViewerRawPath,*app_friendly=kImageViewerFriendlyPath;
        if(kfile_open(&app_file,app_raw,KFILE_READ)==0)kfile_close(&app_file);
        else {app_raw=kLegacyImageViewerRawPath;app_friendly="/OS/System/Programs/Image Viewer/image_viewer.sacx";}
        return BeginProgramLaunch(app_raw, app_friendly,
                               raw, friendly, TERMINAL_OPEN_FLAG_NO_WINDOW,
                               "opening Dihcasso");
    }

    int FileExplorer::RenameDesktop(const char *name)
    {
        if(!initialized_ || !name || !*name || busy_mode_!=BUSY_NONE ||
           modal_mode_!=MODAL_NONE || !storage_writable_)return -1;
        copy_text(current_dir_,sizeof current_dir_,"/Desktop");
        copy_text(current_raw_,sizeof current_raw_,"0:/Desktop");
        kwindow_set_title(window_,"File Explorer");
        layout_dirty_=1u;
        bin_changed_=false;
        ktextbox_set_text(path_box_,current_dir_);
        if(ReloadDirectory(name) || selected_index_<0 || selected_index_>=entry_count_ ||
           !strings_equal(entries_[selected_index_].name,name))return -1;
        Activate();
        OpenRenameModal();
        return modal_mode_==MODAL_RENAME?0:-1;
    }

    int FileExplorer::OpenDesktop(const char *raw,int directory)
    {
        if(!initialized_ || !raw || strlen(raw)>=DIHOS_PATH_CAP ||
           raw[0]!='0' || raw[1]!=':' || raw[2]!='/' ||
           busy_mode_!=BUSY_NONE || modal_mode_!=MODAL_NONE)return -1;
        const char *friendly=raw+2;
        if(!directory && desktop_shell_open_associated(raw,0))return 0;
        if(!directory && !has_image_extension(raw) && !has_sac_extension(raw))
            return text_editor_open_path(raw,friendly);
        Activate();
        if(directory)return NavigateTo(friendly);
        if(has_image_extension(raw))return LaunchImage(raw,friendly);
        return BeginProgramLaunch(raw,friendly,0,0,TERMINAL_OPEN_FLAG_NONE,"Opening program");
    }

    void FileExplorer::OpenSelectedInTextEditor(void)
    {
        char raw[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];

        if (BuildSelectedRawPath(raw, sizeof(raw)) != 0 ||
            BuildSelectedFriendlyPath(friendly, sizeof(friendly)) != 0)
        {
            SetStatus("unable to resolve selected file", rgb(255, 140, 140));
            return;
        }

        if (BeginTextOpen(raw, friendly) != 0)
            SetStatus("unable to open file in text editor", rgb(255, 140, 140));
    }

    void FileExplorer::OpenModal(ModalMode mode, const char *title, const char *body, const char *confirm_text, const char *initial_text)
    {
        modal_mode_ = mode;
        file_list_.reset();
        layout_dirty_ = 1u;
        actions_dirty_ = 1u;
        copy_text(modal_title_buffer_, sizeof(modal_title_buffer_), title);
        copy_text(modal_body_buffer_, sizeof(modal_body_buffer_), body);
        copy_text(modal_confirm_label_, sizeof(modal_confirm_label_), confirm_text);
        modal_error_buffer_[0] = 0;
        RefreshStatusVisual();

        if (kgfx_obj_ref(modal_title_) && kgfx_obj_ref(modal_title_)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_title_)->u.text.text = modal_title_buffer_;
        if (kgfx_obj_ref(modal_body_) && kgfx_obj_ref(modal_body_)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_body_)->u.text.text = modal_body_buffer_;
        if (kgfx_obj_ref(modal_error_) && kgfx_obj_ref(modal_error_)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_error_)->u.text.text = modal_error_buffer_;
        if (kgfx_obj_ref(modal_confirm_button_.label) && kgfx_obj_ref(modal_confirm_button_.label)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_confirm_button_.label)->u.text.text = modal_confirm_label_;

        if (Dangerous())
            kbutton_set_style(modal_confirm_button_.button, &modal_delete_style_);
        else
            kbutton_set_style(modal_confirm_button_.button, &modal_confirm_style_);

        if (initial_text)
            ktextbox_set_text(modal_input_, initial_text);
        else
            ktextbox_set_text(modal_input_, "");

        Layout();
        SyncRows();
        SyncActionStates();

        bool input=!Dangerous() && mode!=MODAL_OPEN_WITH;
        dialog_.begin(input,true,mode==MODAL_OPEN_WITH && (SelectedIsSacScript() || SelectedIsImage()),
                      Dangerous() || (mode==MODAL_OPEN_WITH && SelectedIsSacScript()));
        StyleDialog();
        ktextbox_set_focus(modal_input_,input);
    }

    void FileExplorer::CloseModal(void)
    {
        modal_mode_ = MODAL_NONE;
        layout_dirty_ = 1u;
        actions_dirty_ = 1u;
        modal_error_buffer_[0] = 0;
        ktextbox_set_text(modal_input_, "");
        SyncActionStates();
        if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE)
            ktextbox_set_focus(dialog_name_box_, 1u);
        else
            ktextbox_set_focus(path_box_, 1u);
    }

    void FileExplorer::OpenCreateFolderModal(void)
    {
        if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return;
        if (!storage_writable_)
        {
            SetStatus("storage is read-only", rgb(255, 214, 120));
            return;
        }

        OpenModal(MODAL_CREATE_FOLDER,
                  "Create Folder",
                  "Enter a single folder name.",
                  "Create",
                  "");
    }

    void FileExplorer::OpenCreateFileModal(void)
    {
        if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return;
        if (!storage_writable_)
        {
            SetStatus("storage is read-only", rgb(255, 214, 120));
            return;
        }

        OpenModal(MODAL_CREATE_FILE,
                  "Create File",
                  "Enter a file name. Extensions are allowed.",
                  "Create",
                  "");
    }

    void FileExplorer::OpenRenameModal(void)
    {
        if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return;
        if (!storage_writable_)
        {
            SetStatus("storage is read-only", rgb(255, 214, 120));
            return;
        }
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return;

        OpenModal(MODAL_RENAME,
                  "Rename Entry",
                  "Enter the new name for the selected item.",
                  "Rename",
                  entries_[selected_index_].name);
    }

    void FileExplorer::RestoreSelection()
    {
        if(!InBin() || busy_mode_!=BUSY_NONE || modal_mode_!=MODAL_NONE ||
           !storage_writable_ || selected_index_<0 || selected_index_>=entry_count_)return;
        const char *name=entries_[selected_index_].name;
        char path[DIHOS_PATH_CAP];
        if(!desk_path(path,desk_dir(false),name)){
            SetStatus("Invalid desktop name",rgb(255,140,140));
            return;
        }
        if(f_stat(path,nullptr)==FR_OK){
            SetStatus("An item with this name already exists on the desktop",rgb(255,214,120));
            return;
        }
        if(!desk_move_file(true,desk_dir(false),name)){
            SetStatus("Could not restore item",rgb(255,140,140));
            return;
        }
        desktop_shell_files_changed(path);
        BeginReload(nullptr,"Restored to desktop",rgb(148,232,180),"Could not refresh Recycle Bin");
    }

    void FileExplorer::OpenDeleteModal(void)
    {
        char body[MODAL_TEXT_CAP];

        if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return;
        if (!storage_writable_)
        {
            SetStatus("storage is read-only", rgb(255, 214, 120));
            return;
        }
        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return;

        body[0] = 0;
        append_text(body, sizeof(body), "Delete ");
        append_text(body, sizeof(body), entries_[selected_index_].name);
        append_text(body, sizeof(body), "?\nThis cannot be undone.");

        OpenModal(MODAL_DELETE_CONFIRM, InBin()?"Permanently delete":"Delete Entry", body, "Delete", 0);
    }

    void FileExplorer::OpenOpenWithModal(void)
    {
        char body[MODAL_TEXT_CAP];
        kgfx_obj *extra_label = 0;

        if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            return;
        if (selected_index_ < 0 || selected_index_ >= entry_count_ || entries_[selected_index_].is_dir)
            return;

        body[0] = 0;
        char raw[DIHOS_PATH_CAP];
        if(!BuildSelectedRawPath(raw,sizeof raw) && desktop_shell_open_associated(raw,1))return;
        append_text(body, sizeof(body), "Open ");
        append_text(body, sizeof(body), entries_[selected_index_].name);
        append_text(body, sizeof(body), " with:");

        if (SelectedIsSacScript())
            OpenModal(MODAL_OPEN_WITH, "Open With", body, "Run", 0);
        else if (SelectedIsImage())
            OpenModal(MODAL_OPEN_WITH, "Open With", body, "Dihcasso", 0);
        else
            OpenModal(MODAL_OPEN_WITH, "Open With", body, "Text Editor", 0);

        extra_label = kgfx_obj_ref(modal_extra_button_.label);
        if (extra_label && extra_label->kind == KGFX_OBJ_TEXT)
            extra_label->u.text.text = SelectedIsImage() ? "Text" : "Edit";
        SyncActionStates();
    }

    void FileExplorer::ApplyCreateFolder(void)
    {
        char raw[DIHOS_PATH_CAP];
        char name[256];
        uint8_t exists_dir = 0u;

        copy_text(name, sizeof(name), ktextbox_text(modal_input_));

        if (ValidateSegmentName(name) != 0)
            return;

        if (dihos_path_join_raw(current_raw_, name, raw, sizeof(raw)) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "folder path is too long");
            return;
        }

        if (PathExists(raw, &exists_dir))
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "that name already exists");
            return;
        }

        if (kfile_mkdir(raw) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "unable to create folder");
            return;
        }

        CloseModal();
        SetStatus("Refreshing...", rgb(182, 198, 220));
        desktop_shell_files_changed(raw);
        if (BeginReload(name, "folder created", rgb(148, 232, 180),
                        "folder created but refresh failed") != 0)
        {
            SetStatus("folder created but refresh failed", rgb(255, 214, 120));
            return;
        }
    }

    void FileExplorer::ApplyCreateFile(void)
    {
        char raw[DIHOS_PATH_CAP];
        char name[256];
        uint8_t exists_dir = 0u;
        KFile file;

        copy_text(name, sizeof(name), ktextbox_text(modal_input_));

        if (ValidateSegmentName(name) != 0)
            return;

        if (dihos_path_join_raw(current_raw_, name, raw, sizeof(raw)) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "file path is too long");
            return;
        }

        if (PathExists(raw, &exists_dir))
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "that name already exists");
            return;
        }

        if (kfile_open(&file, raw, KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "unable to create file");
            return;
        }

        kfile_close(&file);

        CloseModal();
        SetStatus("Refreshing...", rgb(182, 198, 220));
        desktop_shell_files_changed(raw);
        if (BeginReload(name, "file created", rgb(148, 232, 180),
                        "file created but refresh failed") != 0)
        {
            SetStatus("file created but refresh failed", rgb(255, 214, 120));
            return;
        }
    }

    void FileExplorer::ApplyRename(void)
    {
        char old_raw[DIHOS_PATH_CAP];
        char new_raw[DIHOS_PATH_CAP];
        char new_name[256];
        uint8_t exists_dir = 0u;

        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return;

        copy_text(new_name, sizeof(new_name), ktextbox_text(modal_input_));

        if (ValidateSegmentName(new_name) != 0)
            return;

        if (strings_equal(new_name, entries_[selected_index_].name))
        {
            CloseModal();
            ShowDefaultStatus();
            return;
        }

        if (BuildSelectedRawPath(old_raw, sizeof(old_raw)) != 0 ||
            dihos_path_join_raw(current_raw_, new_name, new_raw, sizeof(new_raw)) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "rename path is too long");
            return;
        }

        if (PathExists(new_raw, &exists_dir))
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "that name already exists");
            return;
        }

        if (kfile_rename(old_raw, new_raw) != 0)
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "unable to rename entry");
            return;
        }

        CloseModal();
        SetStatus("Refreshing...", rgb(182, 198, 220));
        desktop_shell_files_changed(old_raw);
        if (BeginReload(new_name, "entry renamed", rgb(148, 232, 180),
                        "rename worked but refresh failed") != 0)
        {
            SetStatus("rename worked but refresh failed", rgb(255, 214, 120));
            return;
        }
    }

    void FileExplorer::ApplyDelete(void)
    {
        char raw[DIHOS_PATH_CAP];

        if (selected_index_ < 0 || selected_index_ >= entry_count_)
            return;

        if (BuildSelectedRawPath(raw, sizeof(raw)) != 0)
        {
            SetStatus("unable to resolve selected path", rgb(255, 140, 140));
            CloseModal();
            return;
        }

        if (entries_[selected_index_].is_dir && !DirectoryIsEmpty(raw))
        {
            copy_text(modal_error_buffer_, sizeof(modal_error_buffer_), "non-empty folders cannot be deleted in v1");
            return;
        }

        CloseModal();
        copy_text(busy_path_, sizeof(busy_path_), raw);
        busy_preferred_[0] = 0;
        copy_text(busy_success_, sizeof(busy_success_), "entry deleted");
        copy_text(busy_failure_, sizeof(busy_failure_), "delete worked but refresh failed");
        busy_success_color_ = rgb(148, 232, 180);
        busy_saved_cursor_ = (uint32_t)kmouse_current_cursor();
        busy_mode_ = BUSY_DELETE;
        busy_phase_ = 0u;
        actions_dirty_ = 1u;
        SetStatus("Deleting...", rgb(255, 214, 120));
    }

    void FileExplorer::CommitModal(void)
    {
        if (kgfx_obj_ref(modal_error_) && kgfx_obj_ref(modal_error_)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_error_)->u.text.text = modal_error_buffer_;

        switch (modal_mode_)
        {
        case MODAL_CREATE_FOLDER:
            ApplyCreateFolder();
            break;
        case MODAL_CREATE_FILE:
            ApplyCreateFile();
            break;
        case MODAL_RENAME:
            ApplyRename();
            break;
        case MODAL_DELETE_CONFIRM:
            ApplyDelete();
            break;
        case MODAL_REPLACE:
            if(dialog_mode_==FILE_EXPLORER_DIALOG_SAVE_FILE){
                CloseModal();
                FinishDialog(1,replace_raw_,replace_friendly_);
            }
            return;
        case MODAL_OPEN_WITH:
            if (SelectedIsSacScript())
                RunSelectedScript();
            else if (SelectedIsImage())
                OpenSelectedInImageViewer();
            else
                OpenSelectedInTextEditor();
            CloseModal();
            break;
        default:
            break;
        }

        if (modal_mode_ != MODAL_NONE && kgfx_obj_ref(modal_error_) && kgfx_obj_ref(modal_error_)->kind == KGFX_OBJ_TEXT)
            kgfx_obj_ref(modal_error_)->u.text.text = modal_error_buffer_;
    }

    void FileExplorer::CommitDialogSelection(void)
    {
        char raw[DIHOS_PATH_CAP];
        char friendly[DIHOS_PATH_CAP];

        if (dialog_mode_ == FILE_EXPLORER_DIALOG_OPEN_FILE)
        {
            if (selected_index_ < 0 || selected_index_ >= entry_count_)
            {
                SetStatus("select a file to open", rgb(255, 170, 120));
                return;
            }

            if (entries_[selected_index_].is_dir)
            {
                if (BuildSelectedFriendlyPath(friendly, sizeof(friendly)) == 0)
                    (void)NavigateTo(friendly);
                return;
            }

            if (BuildSelectedRawPath(raw, sizeof(raw)) != 0 ||
                BuildSelectedFriendlyPath(friendly, sizeof(friendly)) != 0)
            {
                SetStatus("unable to resolve selected file", rgb(255, 140, 140));
                return;
            }

            FinishDialog(1, raw, friendly);
            return;
        }

        if (dialog_mode_ != FILE_EXPLORER_DIALOG_SAVE_FILE)
            return;

        if(filter_==PICK_THEME && !picker_accepts(filter_,ktextbox_text(dialog_name_box_))){
            SetStatus("Use the .dihostheme extension",rgb(255,170,120));
            return;
        }
        if (ValidateSegmentName(ktextbox_text(dialog_name_box_)) != 0)
        {
            SetStatus(modal_error_buffer_, rgb(255, 140, 140));
            modal_error_buffer_[0] = 0;
            return;
        }

        if (dihos_path_join_raw(current_raw_, ktextbox_text(dialog_name_box_), raw, sizeof(raw)) != 0 ||
            dihos_path_join_friendly(current_dir_, ktextbox_text(dialog_name_box_), friendly, sizeof(friendly)) != 0)
        {
            SetStatus("save path is too long", rgb(255, 170, 120));
            return;
        }

        FILINFO info={};
        auto status=f_stat(raw,&info);
        if(status==FR_OK){
            if(info.fattrib & AM_DIR){
                SetStatus("that name is already a folder",rgb(255,170,120));
                return;
            }
            copy_text(replace_raw_,sizeof replace_raw_,raw);
            copy_text(replace_friendly_,sizeof replace_friendly_,friendly);
            char body[MODAL_TEXT_CAP]="Replace the existing file?\n";
            append_text(body,sizeof body,ktextbox_text(dialog_name_box_));
            OpenModal(MODAL_REPLACE,"Replace file",body,"Replace",nullptr);
            return;
        }
        if(status!=FR_NO_FILE){
            SetStatus("Unable to check destination",rgb(255,170,120));
            return;
        }

        FinishDialog(1, raw, friendly);
    }

    void FileExplorer::FinishDialog(int accepted, const char *raw_path, const char *friendly_path)
    {
        file_explorer_dialog_callback callback = dialog_callback_;
        void *callback_user = dialog_user_;
        kwindow_handle owner = dialog_owner_;
        uint8_t hide_after = dialog_restore_hidden_;
        if(busy_mode_==BUSY_RELOAD){
            if(busy_phase_)kdir_close(&busy_dir_);
            FinishBusy("",rgb(182,198,220));
        }
        if(modal_mode_!=MODAL_NONE)CloseModal();

        filter_=PICK_ANY;
        dialog_mode_ = FILE_EXPLORER_DIALOG_NONE;
        dialog_callback_ = 0;
        dialog_user_ = 0;
        dialog_owner_.idx = -1;
        dialog_restore_hidden_ = 0u;
        layout_dirty_ = 1u;
        actions_dirty_ = 1u;
        rows_dirty_ = 1u;
        ktextbox_set_text(dialog_name_box_, "");
        RefreshActionLabels();
        RefreshDialogTitle();
        ShowDefaultStatus();

        if (owner.idx >= 0)
            (void)kwindow_clear_modal_child(owner);

        if (hide_after)
        {
            kwindow_set_visible(window_, 0u);
        }
        else
        {
            Layout();
            SyncRows();
            SyncActionStates();
            ktextbox_set_focus(path_box_, 1u);
        }

        if (callback)
            callback(accepted, raw_path ? raw_path : "", friendly_path ? friendly_path : "", callback_user);
    }

    void FileExplorer::Update()
    {
        kgfx_obj *root = 0;

        if (!initialized_)
            return;

        if (!RootVisible())
        {
            drop_path_[0]=0;
            file_list_.reset();
            if (dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
            {
                dialog_restore_hidden_ = 1u;
                FinishDialog(0, 0, 0);
            }
            if (path_box_.idx >= 0 && ktextbox_focused(path_box_))
                ktextbox_set_focus(path_box_, 0u);
            if (dialog_name_box_.idx >= 0 && ktextbox_focused(dialog_name_box_))
                ktextbox_set_focus(dialog_name_box_, 0u);
            if (modal_input_.idx >= 0 && ktextbox_focused(modal_input_))
                ktextbox_set_focus(modal_input_, 0u);
            return;
        }

        ++frame_counter_;
        if(bin_changed_ && InBin() && busy_mode_==BUSY_NONE && modal_mode_==MODAL_NONE){
            bin_changed_=false;
            RefreshDirectory();
        }

        root = RootObject();
        if (root && root->kind == KGFX_OBJ_RECT &&
            ((int)root->u.rect.w != last_root_w_ || (int)root->u.rect.h != last_root_h_))
        {
            layout_dirty_ = 1u;
        }

        if (layout_dirty_)
            Layout();
        if(dialog_host_ || InBin() || busy_mode_!=BUSY_NONE || modal_mode_!=MODAL_NONE ||
           dialog_mode_!=FILE_EXPLORER_DIALOG_NONE){
            drop_path_[0]=0;
            drop_cancel_=true;
        }else if(!drop_cancel_){
            // Buttons retain capture through the release frame, until kbutton_update_all.
            if(!drop_path_[0])for(auto &row:rows_){
                int index=row.entry_index;
                if(index<0 || index>=entry_count_ ||
                   !kbutton_pressed(row.button))continue;
                drop_directory_=entries_[index].is_dir;
                if(dihos_path_join_raw(current_raw_,entries_[index].name,drop_path_,sizeof drop_path_))
                    drop_path_[0]=0;
                break;
            }
            if(drop_path_[0]){
                if(kinput_key_pressed(KEY_ESCAPE)){
                    kinput_consume_key(KEY_ESCAPE);
                    drop_cancel_=true;
                }else if(desktop_shell_drop_file(drop_path_,kmouse_x(),kmouse_y(),!(kmouse_buttons()&1),drop_directory_))
                    ResetDoubleClick();
            }
        }
        if(!(kmouse_buttons()&1)){drop_path_[0]=0;drop_cancel_=false;}
        if(DialogActive() && busy_mode_==BUSY_RELOAD && kwindow_focused(window_) && kinput_key_pressed(KEY_ESCAPE)){
            kinput_consume_key(KEY_ESCAPE);
            FinishDialog(0,nullptr,nullptr);
            return;
        }
        if (busy_mode_ != BUSY_NONE)
        {
            if (actions_dirty_)
                SyncActionStates();
            UpdateBusy();
            if (rows_dirty_)
                SyncRows();
            if (actions_dirty_)
                SyncActionStates();
            return;
        }

        if(modal_mode_!=MODAL_NONE && kwindow_focused(window_)){
            auto before=dialog_.focus;
            if(dialog_.field && ktextbox_focused(modal_input_))dialog_.focus=KuiDialog::Field;
            auto choice=dialog_.poll();
            if(before!=dialog_.focus){
                ktextbox_set_focus(modal_input_,dialog_.focus==KuiDialog::Field);
                StyleDialog();
            }
            if(choice==KuiDialog::Cancel)CloseModal();
            else if(choice==KuiDialog::Primary)CommitModal();
            else if(choice==KuiDialog::Alternate)ModalExtraClickThunk(modal_extra_button_.button,this);
        }
        else if(modal_mode_==MODAL_NONE)HandleListKeys();

        HandleMouseWheel();
        if (rows_dirty_)
            SyncRows();
        if (actions_dirty_)
            SyncActionStates();
    }

    void FileExplorer::Activate()
    {
        if (!initialized_ || window_.idx < 0)
            return;

        kwindow_set_visible(window_, 1u);
        (void)kwindow_raise(window_);
        Layout();
        SyncRows();
        SyncActionStates();

        if (modal_mode_ != MODAL_NONE)
            ktextbox_set_focus(modal_input_,dialog_.focus==KuiDialog::Field);
        else if (dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE && dialog_name_box_.idx >= 0)
            ktextbox_set_focus(dialog_name_box_, 1u);
        else if (path_box_.idx >= 0)
            ktextbox_set_focus(path_box_, 1u);
    }

    void FileExplorer::Hide()
    {
        if (!initialized_ || window_.idx < 0)
            return;
        kwindow_set_visible(window_, 0u);
    }

    void FileExplorer::PathSubmitThunk(ktextbox_handle textbox, const char *text, void *user)
    {
        char input[DIHOS_PATH_CAP];
        FileExplorer *self = (FileExplorer *)user;
        (void)textbox;

        if (!self)
            return;

        copy_text(input, sizeof(input), text);
        (void)self->NavigateTo(input);
    }

    void FileExplorer::ModalSubmitThunk(ktextbox_handle textbox, const char *text, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)textbox;
        (void)text;

        if (!self || self->Dangerous() || self->modal_mode_ == MODAL_OPEN_WITH)
            return;

        self->CommitModal();
    }

    void FileExplorer::DialogNameSubmitThunk(ktextbox_handle textbox, const char *text, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)textbox;
        (void)text;

        if (!self || self->dialog_mode_ != FILE_EXPLORER_DIALOG_SAVE_FILE)
            return;

        self->CommitDialogSelection();
    }

    void FileExplorer::RowClickThunk(kbutton_handle button, void *user)
    {
        RowSlot *row = (RowSlot *)user;
        FileExplorer *self = row ? row->owner : 0;
        (void)button;

        if (!self || !row || row->entry_index < 0 || row->entry_index >= self->entry_count_)
            return;

        hyperv_trace("explorer-row",row->entry_index,self->selected_index_,self->busy_mode_,self->modal_mode_);
        if (self->last_click_index_ == row->entry_index &&
            dihos_time_monotonic_ms() - self->last_click_frame_ <= DOUBLE_CLICK_MS)
        {
            self->SelectEntry(row->entry_index);
            self->ResetDoubleClick();
            self->ActivateSelection();
            return;
        }

        self->SelectEntry(row->entry_index);
        if (self->dialog_mode_ == FILE_EXPLORER_DIALOG_SAVE_FILE &&
            !self->entries_[row->entry_index].is_dir)
        {
            ktextbox_set_text(self->dialog_name_box_, self->entries_[row->entry_index].name);
            self->ShowDefaultStatus();
        }

        self->last_click_index_ = row->entry_index;
        self->last_click_frame_ = dihos_time_monotonic_ms();
    }

    void FileExplorer::UpClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            (void)self->NavigateTo("..");
    }

    void FileExplorer::RefreshClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            self->RefreshDirectory();
    }

    void FileExplorer::NewFolderClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
        {
            if (self->dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
                self->CommitDialogSelection();
            else
                self->OpenCreateFolderModal();
        }
    }

    void FileExplorer::NewFileClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
        {
            if (self->dialog_mode_ != FILE_EXPLORER_DIALOG_NONE)
                self->FinishDialog(0, 0, 0);
            else
                self->OpenCreateFileModal();
        }
    }

    void FileExplorer::OpenWithClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            self->OpenOpenWithModal();
    }

    void FileExplorer::RenameClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if(!self)return;
        if(self->InBin())self->RestoreSelection();
        else self->OpenRenameModal();
    }

    void FileExplorer::DeleteClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            self->OpenDeleteModal();
    }

    void FileExplorer::ModalConfirmClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            self->CommitModal();
    }

    void FileExplorer::ModalExtraClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (!self || self->modal_mode_ != MODAL_OPEN_WITH)
            return;

        self->OpenSelectedInTextEditor();
        self->CloseModal();
    }

    void FileExplorer::ModalCancelClickThunk(kbutton_handle button, void *user)
    {
        FileExplorer *self = (FileExplorer *)user;
        (void)button;
        if (self)
            self->CloseModal();
    }
}

extern "C" void file_explorer_init(const kfont *font)
{
    g_main_explorer.Init(font, 0u);
    g_dialog_explorer.Init(font, 1u);
}

extern "C" void file_explorer_update(void)
{
    g_main_explorer.Update();
    g_dialog_explorer.Update();
}

extern "C" void file_explorer_bin_changed(void)
{
    g_main_explorer.BinChanged();
}

extern "C" int file_explorer_rename_desktop(const char *name)
{
    return g_main_explorer.RenameDesktop(name);
}

extern "C" int file_explorer_open_desktop(const char *path,int directory)
{
    return g_main_explorer.OpenDesktop(path,directory);
}

extern "C" void file_explorer_activate(void)
{
    g_main_explorer.Activate();
}

extern "C" void file_explorer_hide(void)
{
    g_main_explorer.Hide();
}

extern "C" int file_explorer_visible(void)
{
    return g_main_explorer.Visible();
}

extern "C" int file_explorer_begin_dialog(file_explorer_dialog_mode mode,
                                          const char *initial_dir,
                                          const char *suggested_name,
                                          file_explorer_dialog_callback on_result,
                                          void *user)
{
    return g_dialog_explorer.BeginDialog(mode, initial_dir, suggested_name, on_result, user);
}

extern "C" int file_explorer_begin_dialog_for_window(file_explorer_dialog_mode mode,
                                                     kwindow_handle owner,
                                                     const char *initial_dir,
                                                     const char *suggested_name,
                                                     file_explorer_dialog_callback on_result,
                                                     void *user)
{
    return g_dialog_explorer.BeginDialogForWindow(mode, owner, initial_dir, suggested_name, on_result, user);
}

extern "C" int file_explorer_dialog_active(void)
{
    return g_dialog_explorer.DialogActive();
}

extern "C" int file_picker_begin(picker_mode mode,kwindow_handle owner,picker_filter filter,
                                 const char *directory,const char *name,picker_callback callback,void *user)
{
    if((mode!=PICK_OPEN && mode!=PICK_SAVE) || (unsigned)filter>PICK_PACKAGE)return -1;
    return g_dialog_explorer.BeginDialogForWindow(mode==PICK_OPEN?FILE_EXPLORER_DIALOG_OPEN_FILE:
        FILE_EXPLORER_DIALOG_SAVE_FILE,owner,directory,name,callback,user,filter);
}

extern "C" int file_picker_active(void){return g_dialog_explorer.DialogActive();}
extern "C" int file_picker_drop(const char *path,int x,int y,int released,int directory){
    return g_dialog_explorer.PickerDrop(path,x,y,released!=0,directory!=0);
}
