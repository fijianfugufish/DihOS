# DihOS UI icon checklist

Draw UI icons on a **16×16 px canvas**, including Settings categories. The current loader skips 24×24 files. Save the BMPs in `U:\OS\System\Images\UI\`. Add files in any order. Reboot to pick up changes.

Use uncompressed 24-bit or 32-bit BMP. Pure magenta (`#FF00FF`) is transparent. Draw at native size. Whole multiples use point sampling. Fractional enlargement blends only the pixels that straddle edges. A missing image or a tight layout keeps the text. All names below share one folder.

Keep 32×32 app artwork in `Images\Desktop\` and 16×16 variants in `Images\Taskbar\` with a `16` suffix. For example, `Desktop\settings.bmp` and `Taskbar\settings16.bmp` are app icons. The separate `UI\settings.bmp` action uses a 16×16 canvas and displays at 32×32 where space allows.

## Find and app fallbacks

- [x] `file16.bmp` — 16×16 px for files
- [x] `folder16.bmp` — 16×16 px for folders
- [ ] `window.bmp` — optional 16×16 px app fallback. The shell uses `windows.bmp` if this is absent.
- [ ] `U:\OS\System\Images\Desktop\window.bmp` — **32×32 px** for desktop shortcuts without app artwork

## Dock

Apps, Controls, window list and notifications. These can replace text when space allows. Names only keeps labels. More and unread counts stay visible.

- [x] `apps.bmp` — 16×16 px
- [x] `controls.bmp` — 16×16 px
- [x] `windows.bmp` — 16×16 px
- [x] `alerts.bmp` — 16×16 px

## Quick Settings

Performance overlay, network status, mouse, open Settings and the profiles and power menu.

- [ ] `performance.bmp` — 16×16 px
- [x] `network.bmp` — 16×16 px
- [x] `mouse.bmp` — 16×16 px
- [x] `settings.bmp` — 16×16 px
- [x] `power.bmp` — 16×16 px

## Settings

Navigation, Save settings, Open Files and Open at startup. Network, mouse and apps reuse the names above.

- [x] `home.bmp` — 16×16 px
- [x] `personalisation.bmp` — 16×16 px
- [x] `profiles.bmp` — 16×16 px
- [x] `clock.bmp` — 16×16 px
- [x] `storage.bmp` — 16×16 px
- [x] `device.bmp` — 16×16 px
- [x] `save.bmp` — 16×16 px
- [ ] `open.bmp` — 16×16 px
- [ ] `startup.bmp` — 16×16 px

## Personalisation

Wallpaper and style, window colours, button colours, fields and menus, dimensions, dock and visual effects.

- [ ] `wallpaper.bmp` — 16×16 px
- [ ] `window_colours.bmp` — 16×16 px
- [ ] `button_colours.bmp` — 16×16 px
- [ ] `fields.bmp` — 16×16 px
- [ ] `dimensions.bmp` — 16×16 px
- [ ] `dock.bmp` — 16×16 px
- [ ] `effects.bmp` — 16×16 px

## Profiles and power

The power menu also reuses profiles. Dismiss covers Cancel and the notification close button.

- [x] `lock.bmp` — 16×16 px
- [x] `new_profile.bmp` — 16×16 px
- [ ] `sign_out.bmp` — 16×16 px
- [x] `restart.bmp` — 16×16 px
- [x] `shutdown.bmp` — 16×16 px
- [ ] `dismiss.bmp` — 16×16 px

## Desktop and dock menus

Align means arrange desktop icons. Trash means move to Recycle Bin. Back and forward navigate pages. Menus also reuse apps, startup, personalisation and open.

- [x] `new_folder.bmp` — 16×16 px
- [x] `new_file.bmp` — 16×16 px
- [ ] `view.bmp` — 16×16 px
- [ ] `align.bmp` — 16×16 px
- [ ] `refresh.bmp` — 16×16 px
- [ ] `rename.bmp` — 16×16 px
- [ ] `trash.bmp` — 16×16 px
- [ ] `pin.bmp` — 16×16 px
- [ ] `back.bmp` — 16×16 px
- [ ] `forward.bmp` — 16×16 px

## Additional app actions

Available to SACX apps. Delete is separate from moving to the bin. Up means the parent folder.

- [ ] `save_as.bmp` — 16×16 px
- [ ] `copy.bmp` — 16×16 px
- [ ] `cut.bmp` — 16×16 px
- [ ] `paste.bmp` — 16×16 px
- [ ] `undo.bmp` — 16×16 px
- [ ] `redo.bmp` — 16×16 px
- [ ] `search.bmp` — 16×16 px
- [ ] `print.bmp` — 16×16 px
- [ ] `delete.bmp` — 16×16 px
- [ ] `add.bmp` — 16×16 px
- [ ] `up.bmp` — 16×16 px

## SACX usage

Include `sacx_ui_icons.h` from the SDK. The desktop and SDK share [the registry](../sdk/sacx/include/sacx_ui_icons.def). The helper uses existing image calls and returns an app-owned image. Load once per app, keep the label on failure and release the image after its last object is destroyed.

```c
uint32_t image, object;
if (sacx_ui_icon_load(api, SACX_ICON_save_as, &image) == 0) {
    if (api->gfx_obj_add_image_from_img(image, x, y, &object) == 0) {
        api->gfx_image_set_sample_mode(object, SACX_GFX_IMAGE_SAMPLE_SHARP);
        // Retain both handles with the control.
    } else {
        api->img_destroy(image);
    }
}
```

Built-in desktop controls use `UiIconSlot` and `place_ui_icon` on the desktop thread. The shell caches each lookup until reboot. The SACX helper reads the same files into private app images.
