# Phase 11 — Profiles, sessions and desktop controls

## Startup apps

In Settings → Applications, choose an app and toggle **Open at startup**.
Another option is to right-click a desktop app shortcut and choose **Add
to startup**. Right-click empty space → Startup apps lists removals in
launch order and links to Applications. Removing a shortcut does not
remove the startup entry.

The list starts empty and holds six apps per profile.
The newest valid copy of `OS/System/startup-a.cfg` or
`startup-b.cfg` wins. A failed write leaves the in-memory list unchanged.
Built-ins match by name and packages by full catalog path. The list is
checksummed for corruption only. A package replaced at the same path will
run on the next boot. Only enable trusted packages.

The shell waits 3.5 seconds after the first update, then launches one app
every 500 ms when menus, dialogs and settings previews allow. Hold Shift
during the prompt to skip the queue for this boot. Missing entries stay
in the list for removal. There is no automatic restart loop.

## Native test pass

1. Add Notes and a trusted SACX package. Reboot and check launch order.
   Reboot with Shift held at the prompt. Verify the list remains enabled.
2. Remove one entry from the desktop menu. Check Settings and reboot.
   Try a missing test package and verify the next app still opens.
3. Press Win+D to reveal the desktop. Use arrows through a sparse layout,
   Home and End for the first and last cells, Shift+arrows to extend
   selection, Ctrl+A to select all and Escape to clear.
4. Move selected icons with Ctrl+arrows. Try an occupied cell and a screen
   edge. Reboot to verify saved positions. Shift+F5 refreshes, Enter opens and
   F2 renames a single file or folder.
5. Press Shift+F10 or the Menu key with and without a selection. Use
   Up/Down, Tab, Shift+Tab, Home, End, Right to enter a submenu, Left to
   go back, Enter or Space to activate, and Escape to dismiss.
6. Open an editor and check that navigation and selection stay in the app.

## Profiles, lock and power

Win+X opens the [full-screen power menu](desktop-phase13.md). Press Esc
or Win+X again to return. Quick Settings → Profiles & power opens an
anchored popup that also dismisses when clicking outside. Both support
the mouse, arrow keys and Enter, and the displayed letter shortcuts.

Open **Settings → Profiles → Manage profiles and passwords** or press
Win+X, then M. Profile management accepts mouse clicks and keys. At boot
use the keyboard. Select 1–4 or use arrows and Enter. A single protected
profile goes straight to the password prompt. There is no timed sign-in.

- P sets or changes your password. Enter the current password to change
  it. Use 12–64 printable ASCII characters in the DIHOS keyboard layout.
- R renames the signed-in profile without changing its settings path.
- N creates a password-protected profile. Up to four profiles can be active.
- Select another profile and press Delete to remove it. Enter its password
  if set, then type its exact name. Escape cancels. The original profile
  and the signed-in profile cannot be removed. Files and old preferences
  stay on the USB. Newly created profiles get fresh identifiers.

Win+L uses the sign-in password. If the original profile has no password,
the first lock prompts for one that persists after restart. Existing
profiles remain passwordless until a password is set. Three failed
attempts trigger a 15-second delay for that profile.
Check that Win+V, screenshots, Alt+Tab, notifications and mouse input
cannot expose the underlying desktop. Confirm the previous frame redraws
after unlock. Test with a separate, disposable password. There is no
password recovery flow yet.

Passwords protect interactive sign-in. The FAT32 disk is unencrypted and
anyone with write access can change account records. Files, programs,
artwork and Recycle Bin are shared. Desktop appearance, icon layout and
shortcuts, window bounds, startup, launcher entries and default apps use
stable profile-specific prefixes. Default retains its original paths.
The first saved account change migrates legacy profiles to
`0:/OS/System/accounts.cfg` without overwriting the old profile files.
Earlier kernels do not enforce these credentials.

### Switching users and signing out

Win+X then U opens Switch user. Select another profile and choose
Switch user or press Enter. Manage profiles offers the same action.
Review the destination name, save any work and confirm Restart to switch.
Use Escape to cancel. DIHOS restarts and highlights the destination at
the boot picker. Press Enter and enter its password if required.
Switching closes the previous session. Locking keeps it open.

The temporary file `OS/System/next-user.cfg` carries only a selection
hint with the account ID and profile list generation. The boot picker
discards stale choices. Sign-out returns to the picker even for a single
passwordless account. No switch path changes the running profile in place.
Terminal history, preferences and startup scripts use the same account
prefix as desktop settings. Shared files and the system log remain
accessible on the USB.

### Native session exit check

1. Create two test accounts with distinct wallpapers, shortcuts, dock
   layouts, Terminal commands and startup apps. Remove a test package
   from its installed location and confirm the next startup entry runs.
2. With a private test window, clipboard entry and notification open,
   lock with Win+L. Try Win+V, Alt+Tab, Win+X and Print Screen. Unlock
   and confirm only the original desktop resumes.
3. Start a disposable draft, begin switching and cancel. Verify the
   draft remains. Save work, switch and boot the selected account.
   Check the password prompt, window layout, startup order, notifications,
   clipboard history and Terminal history. Repeat in reverse.
4. Sign out and reboot. Confirm the picker requires input and the prior
   selection hint was consumed. Check a normal restart and shutdown separately.

### Visual direction

The user creates all icons. The [LibreSprite palette](DihOS%20Palette.gpl)
belongs to that artwork. Leave missing icons out. Keep the existing desktop
style across screens until the coordinated Phase 12 redesign.

At boot, check the keyboard picker and password field with the default
desktop theme. Once signed in, change the accent, corners and shadows.
Open Manage profiles and lock with Win+L. Check the desktop pointer,
selection, hover and pressed states, and confirm no open apps show through.

Save work before testing power. R requests restart, S signs out by
restarting and P requests shutdown. Esc cancels. After half a second,
click the confirmation row or press F12 to confirm. Test cancellation
first. Opening the menu should never invoke firmware or pause the desktop.
Unsaved Notes and open file dialogs block power. Terminal drafts, scripts,
jobs and running apps trigger an extra warning. Individual third-party
documents have no dirty-state protocol. Cancel to save work. The kernel
flushes pending Terminal history and the log and requests
USB SYNCHRONIZE CACHE before using native SMC firmware calls. A rejected
flush cancels power. Test on the target with no writes in flight. No
suspend/resume, live account switching or general app shutdown protocol yet.
Firmware IDs follow [Arm PSCI](https://documentation-service.arm.com/static/5f905b78f86e16515cdc1fca).

The exclusive password and profile screens wait for any outstanding GPU frame
and display flip. After drawing the full CPU image, the compositor returns
scanout to the firmware buffer. Verify that the next desktop render after
Escape or unlock resumes GPU presentation with no stale overlay.

## USB and startup performance

Check terminal.txt for boot timings, emoji font load and WebCore read and
ELF setup lines. WebCore logs total elapsed, cumulative file read time,
longest call, and device-wide reads and sectors during loading in hex.
Measure a cold launch and repeat after closing the browser. Check a large
file copy for identical bytes after reboot and verify input during reads.
The xHCI bulk wait uses counter deadlines and short polling before backing
off. Normal transfers clean the submitted descriptor plus the link on wrap.
FAT reads combine adjacent clusters up to 64 KiB on the test drive.

The 256,391,076-byte plain SFNT font on the test USB has 311,868 bytes
of cmap and CBLC indexes. Startup skips the panic glyph preload. The
first emoji request loads indexes and the requested bitmap. Check the
same emoji twice. Collections and sbix still use the full-file fallback.
