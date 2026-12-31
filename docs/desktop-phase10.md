# Phase 10 system services

## Screenshot service

| Shortcut | Result |
| --- | --- |
| Print Screen | Copy the full desktop and open Dihcasso |
| Shift+Print Screen | Select a region, copy and open Dihcasso |
| Ctrl+Print Screen | Copy and save a full-screen PNG |
| Ctrl+Shift+Print Screen | Select a region, copy and save a PNG |

For region capture, drag in either direction. Escape or right-click cancels.
The region uses inclusive endpoints and must be at least two pixels on
each axis. The frozen desktop is released before encoding or opening the
editor. The service keeps the original Image Viewer fallback.

Saved images go in `0:/Documents/Screenshots`. The service uses local date
and time when available and uptime in milliseconds otherwise. It tries
up to 100 names with exclusive creation, so repeated saves within a
second leave existing captures alone. An alert opens the image through the
desktop image handler. Win+Space also lists it as a recent file.

PNG encoding and writes are synchronous. The encoder uses uncompressed
DEFLATE blocks. Measure latency and file sizes on the target USB. Verify
the dock, popups and GPU windows appear in the correct order. Try all
four shortcuts, a reverse drag to the screen edge and cancelling with a
mouse button held. Reopen a saved PNG from Win+N and confirm dimensions.
Check the clipboard separately if saving fails.

## Open With and default apps

Right-click a desktop file and choose Open with, use Open With in Files,
or select a file in Win+Space and press Ctrl+Enter. Type to filter by
app name or package filename. Click an app or press Enter to open once.
Enable Always use before choosing an app to save a default. Ctrl+D toggles
that option. Escape cancels. To undo a choice, open the same chooser and
filter for Reset default.

The shared service lives in the desktop shell. Call
`desktop_shell_open_associated(raw_path, choose)` for a document. Pass
zero to check a saved default or one to request the picker. A zero return
means the caller should use its built-in behavior. The service does not
change the existing SAC and SACX run/edit actions. File dialogs selecting a
path for an app bypass association dispatch.

The chooser lists Notes and registered packages. Suggested apps come first
after any saved default. Other packages may ignore the file argument.
The launcher passes both the raw and friendly paths. It can confirm that
the launch was accepted but cannot verify that the app decoded the file.

Up to 24 case-insensitive extensions of 1–15 ASCII letters, digits, plus,
minus or underscore are stored in alternating `handlers-a.cfg` and
`handlers-b.cfg` under `0:/OS/System`. Records store the package path or
Notes. The latest complete, checksum-valid table wins. A failed save leaves
the current in-memory table active. No extension means open once only.

### Optional package metadata

Place a text file beside the package with `.ini` appended to its full
filename. For example, `sketch.sacx.ini` can contain

```ini
name=Sketch
icon=sketch.bmp
types=png,jpg,jpeg
```

Use up to 512 bytes, one key per line, no spaces around equals or commas.
Names and BMP filenames are limited to 63 bytes, the extension list to
127 bytes. The icon must be a filename in the package folder. User icon
overrides still take priority. Metadata loads when a package enters the
catalog. Restart after changing it. Packages without metadata keep their
filename and existing icon lookup. Metadata grants no permissions and
cannot assign a default.

### Embedded ARM64 resources

Pass `-ResourceDir path/to/resources` to `build_sacx_app.ps1` to bundle
the folder contents. The optional packaging step uses Python 3.10+ via
`py` or `-ResourcePython`. Distribute the final .sacx alone. The .base
file is an intermediate. Omitting the option preserves the old workflow.

At the resource root, `app.ini` supports the same fields as the external
metadata above. Use `icon.bmp` or the icon named there. Embedded icons
support uncompressed 24/32-bit BMP up to 256 by 256 pixels, magenta
transparency and 32-bit alpha. Desktop and dock icons use nearest-neighbor
sampling when enlarged. Existing external icon overrides and companion
files take priority. Package permissions are unchanged.

The ARM64 v2 container uses flag bit zero and the two reserved words for
the RES1 offset and length. The original slice is unchanged. The outer CRC
covers all bytes. The desktop checks the directory and selected item CRCs
without mapping the program. Limits are 32 nonempty resources, 63 ASCII
bytes per relative name, 8 MiB combined data and 32 MiB per package.
Names are case insensitive and use forward slashes.

Check `SACX_API_HAS` for `resource_size` and `resource_read`. Size returns
zero for missing names. Read accepts name, offset, destination and capacity.
It returns the byte count or -1. The runtime copies bundled data into RAM
per task until exit. Apps interpret their own defaults, fonts, shaders or
other assets. Keep mutable user preferences outside the package.

Run `tools/test_sacx_resources_arm64.ps1` to build and check the sample.
On hardware, add Resource Demo as a desktop shortcut to inspect its
16-pixel icon, launch it and check Win+N for the message from defaults.ini.
The demo exits after posting.

### Native checks

Check all three chooser entry points, choose once, remember a choice,
reboot, open another file with the same extension and reset the default.
Verify a saved screenshot opens from Alerts. Test a missing app and a
read-only volume. No new artwork or package metadata is needed to test
the chooser. Package permission management, power actions and device
controls remain open.

## Desktop view and visual effects

Right-click empty desktop space and choose View. At 100% UI scale, a
32×32 bitmap renders at 32, 64 or 96 pixels in Compact, Standard or
Spacious. Larger UI scales select the largest whole multiple that fits.
The dock uses the same rule. Slots smaller than the source still downsample.
Check single-pixel strokes on all four edges, especially at 3×.

Try hiding labels, then hiding all icons. Right-click the same location to
restore them. Check that hidden tiles ignore input. Reboot to check that
visibility, spacing and layout persist. Arrange by row or column resets
manual placement. Sorting repositions displayed items once, keeps Recycle
Bin first and uses ASCII case folding. Type groups shortcuts, folders and
documents. Drag a group after sorting to verify manual placement still works.

In Visual effects, try all four combinations of rounded corners and shadows.
Check hover, selection, label shadows and window frames. Button radius zero
keeps highlights square even when windows are rounded. Check that motion and
blur do not change. Older Performance profiles start with both effects
disabled, reduced motion and opaque popups.
