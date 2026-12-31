# Desktop Phase 7 native testing

## Phase 7 baseline

The user confirmed a successful USB boot of the later SAC 2 kernel
(`build/sac2-aa64.elf`, SHA-256
`652C6D08671BF84266164967E74EC584CC0A0126629851ED434F156FB0A0F086`).
It contains snapping and popup filtering. The original December 26 image
was older and was skipped. No baseline FPS or GPU status was reported.

## Phase 7.1 edge fix

The filter offsets could take a quad outside normalized UV bounds at the
screen edges. The UI broker then rejects the submission and the compositor
falls back to software for the session. Clamp the filter geometry before
submission. When restoring the reduced image, limit samples to the centres
of the outermost written texels so bilinear filtering cannot read unused
scratch space. The existing fallback still handles other submission failures.

* ARM64 Windows host checks passed for blur, software effects and window
  behaviour. The new corner test failed before the fix on the first reduction
  draw. It now passes for four cropped odd-sized panels with poisoned scratch
  padding. This uses a bilinear model.
* The ARM64 kernel-only build produced `build/DIHOS-PHASE7-1-AA64.ELF`.
  The USB copy at `U:\OS\aa64\KERNEL.ELF` matched SHA-256
  `0BBBD8DD7179A292951D8181EC71BD2E7A04BE2EA1F6865FE2B53F459C20A65B`.
  All 20 repository MesaRuntime files matched their USB copies. The bootloader
  and runtime were left unchanged.
* The user tested Phase 7.1 on hardware and reported a subtle blur toggle
  and intermittent flashes of background windows while switching popups.
  FPS and GPU status were not recorded.

### Next native run

1. Keep shadows and rounding on, performance mode off and opacity at 70%.
   Run `gpu ui status` before and after opening edge panels. Check for
   `popup-blur=shader` and an increase in `gpu-blur-submissions`. Repeat
   with blur disabled and check for `off` and a stable counter.
2. Compare Notifications over detailed text with blur off and on at the same
   opacity. Try different dock edges, switch panels, close them and move the
   pointer. Check the corners, backdrop, foreground text and stale pixels.
3. Compare idle, drag, resize, animation and popup FPS with the same windows.
   Exercise halves, corners, top maximise, title double-click, drag restore,
   Win+arrows and repeated Win+Down. Check input after resizing Settings,
   Files, Terminal and a SACX window.

## Phase 7.2 signed filter and popup switching

Run `bash tools/check_popup_filter.sh` in ARM64 WSL from the repository.
The existing Mesa compiler reproduced both textured MIR3 files and the MPIP
byte for byte. The popup fragment compiled to 256 bytes of IR3 versus
128 for the existing shader. It takes one sampler and one vec4. Pass offsets
of one source texel for reduction and 0.8 scratch texels for enlargement,
normalized by allocation dimensions. Supply the normalized last valid texel
centre in zw. Use unshifted UVs and disable blending for both filter draws.

The signed filter uses two draws instead of eight, retaining four texture
reads per output pixel per pass. A separate fenced draw preserves sharp popup
content. Averaging before framebuffer quantisation can change the result.
The extra fence can affect timing. The standard textured filter remains
available with an older bundle or if the optional pipeline fails preflight.
Use the updated kernel with the four-pipeline manifest. Older kernels only
admit three pipelines. Normal staging uses `compile_mesart_triangle_tests.sh`
and `stage_mesart_core.ps1`. This deployment reused the existing renderer
and signed the expanded catalogue with `pack_mesart_bundle.ps1`.

Dock popup switches keep the current panel until release, retire its exit
animation when showing the next panel and apply blur immediately. Dock
presses skip window raising. When an upper window has no ready texture,
KGFX paints the stack in desktop order until the retained layers are ready.
Blur and opacity remain separate. At 70% opacity, disabling blur leaves the
background visible with sharp detail.

ARM64 Windows host tests passed for blur geometry and sampling on both paths,
popup transitions, first-frame settings, window behaviour and CPU effects.
ARM64 Ubuntu tests passed for the Adreno register model with the new MPIP,
GPU UI validation and uniform admission. These checks do not execute IR3 on
hardware. The ARM64 kernel build and SanDisk USB deployment passed. The USB
manifest signature and all 13 signed files verified. Native Phase 7.2 boot,
visual quality, switching under load and FPS remain unverified.

* Kernel SHA-256 `82353D967DA8773B82BCC419367123B74EE36A0C0004E539F6300F462255D47A`
* Manifest SHA-256 `65133F1BB790647AF1FF18549D328E096A3AE568E1B651CB1C5895620A033FAB`

## Phase 7.3 opacity, snap picker and Show Desktop

The Phase 7.2 native log confirmed signed filter admission, DPU scanout
and successful UI pixel verification. The status sample showed blur off
with 0xB1 (177) cumulative GPU filter submissions. It cannot establish that
filtering happened while off. Both profiles had 70% opacity. The user
reported apparent blur when off and a solid panel when on.

Profile version 10 remembers two opacity values. Off defaults to 100% and
On to 55%. Both are editable from 40% to 100%. Versions 8 and 9 treat
70% and 95% as old presets, even if chosen manually. Other valid custom
levels stay with their saved mode. Migration occurs in memory until Save.
The GPU submission counter now resets when filtering changes between
enabled and disabled. The signed shader bundle is unchanged.

Hover over maximise for 450 ms to open the six-position picker. Hover over
a choice to preview, click to apply or press Escape to dismiss. Normal
maximise clicks still use the window button. Win+D restores only the windows
it minimised, preserving their z order. It skips the operation during a
modal dialog.

ARM64 Windows checks passed for Settings, effects and migration, windows
and the blur model. They include separate opacity values, six snap bounds,
minimum sizes, hover coordinates, Show Desktop restoration and contrast
under a 55% tint. The AArch64 kernel build and SanDisk readback matched
SHA-256 `19F41B83ADF94937BDCC7ED4562A8701BED1998E8A23847EC9BE9FDA3AA8365B`.

Native Phase 7.3 testing remains open. Compare the two new defaults over
text, then check custom opacity persistence, switching, the picker on each
dock edge, Win+D with one previously minimised app, and FPS. The remaining
Phase 7 work includes live Alt+Tab thumbnails, virtual desktops, saved app
bounds and always-on-top ordering.

## Phase 7.4 window switcher

The old Alt+Tab handler raised the second of two windows on every press.
Hold Alt and tap Tab to traverse the full focus list. Shift reverses direction,
Escape cancels and releasing Alt activates the selection. Separate taps within
800 ms continue the same traversal when focus and list membership agree.
The switcher groups modal children with the owner, excludes shell panels and
can restore minimised windows. It shows up to three previews at once and
refreshes changed retained surfaces about every 120 ms. Windows without a
ready texture, including minimised windows, can show titles only.

The Phase 7.3 USB profile had blur on at 55% opacity. The native log recorded
21 shader submissions but the user saw no effect. Ordinary popup buttons
were opaque. They now use translucent fills when the panel is translucent,
except in high contrast. Label opacity stays independent. A sampled pixel
check in `gpu ui status` distinguishes filter activity from final blending.
The signed shader itself is unchanged.

ARM64 Windows checks passed for three-window traversal, quick taps, reverse,
Escape, stale handles, modal owners, minimised windows, popup exclusion,
effects and simulated blur. The standalone renderer test passed thumbnail
refresh, GPU write exclusion, translucent button coverage and existing
renderer checks. No VM was used. The kernel cross-build and USB SHA-256
readback matched `72B34725CA1BA2F360A759AFB2D56ABC62A5836528E65B7D340BF6AF0EF13D9C`.

Native switcher appearance, popup transparency and timing remain open. Test
with three different windows and check that Escape preserves focus. Open
Quick Settings over contrasting text and check `gpu ui status`. Virtual
desktops, saved app bounds and always-on-top remain in Phase 7.

## Phase 7.5 virtual desktops and live popup effects

The shell starts with one desktop and supports up to eight per session.
Hold Win+Ctrl and press D to create a desktop, Left or Right to cycle,
or 1 through 8 to select an existing desktop. Add Shift to an arrow or
number to move the front window and its modal chain and follow them.
Win+Ctrl+F4 merges the current desktop into its left neighbour, or into
the next desktop when closing the first. The last desktop stays open.
The on-screen indicator shows the selected desktop and total count.
Alt+Tab, the window list and Show Desktop use the current desktop.
Explicitly raising an existing app can switch to its desktop.

Both samples in the supplied Phase 7.4 log had blur disabled. The saved
profile used 100% opacity when off and 55% when on. The blur button now
names the action and saves immediately. Other appearance previews keep
their timeout. An exposed Settings blur button can switch an open panel
in place. Closing panels retire before a changed effect is applied, and
queued textures retain their own blur and radius until repaint.

For native verification, use a detailed background, disable performance
mode and compare the same open panel with both settings. Wait more than
15 seconds, reopen the panel and run `gpu ui status`. Check the fully
open sample even if blur has since been disabled. Try three windows,
move a modal pair to another desktop, cycle with Alt+Tab and merge the
desktops. Saved app bounds and always-on-top remain open.

## Settings design decision for the next redesign

Use a short caption on a navigation card or row only when it helps someone
choose what to open. For example, a Wi-Fi entry could mention known networks.
Inside Wi-Fi, go straight from the heading or breadcrumb to the controls.
Skip page summaries, conversational hints and descriptions of obvious toggles.
Keep useful information beside the relevant item, such as connection status,
the selected app, units, valid ranges and validation errors. Apply the same
rule to Visual effects and other detail pages.

## Phase 7.6 window placement and always-on-top

Win+Ctrl+T toggles always-on-top for the active window and its dialogs.
The Windows list marks pinned windows. Pins last for the window lifetime
and stay on its desktop. Check keyboard focus in a second window while
the pinned window overlaps it. Open a shell panel above both.

Terminal, Settings, Files, Text Editor and Task Manager remember the last
floating size and position per app. Move or resize a window, wait a second,
then reboot and reopen it. Window creation applies minimum sizes and work
area limits. Extra instances cascade. File dialogs, maximised and snapped
layouts do not replace the saved placement. Writes alternate between
`OS/System/windows-a.cfg` and `windows-b.cfg` after a 650 ms delay.
Startup selects the newest complete record with a valid checksum.

The user reported that Phase 7.5 popups remained opaque with a darker
background. Native transparency and blur remain unresolved.
