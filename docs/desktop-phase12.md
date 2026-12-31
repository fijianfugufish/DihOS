# Phase 12 • Desktop appearance

Graphite keeps its square defaults. The active window picks up a light accent
tint. Opaque buttons get a small shadow when shadows are enabled. Glass is
limited to the dock and popups. High contrast keeps both opaque.

New profiles default to DihOS Blue (`#6878F5`). Existing profiles keep their
saved colours, effects and app overrides. In Settings → Personalisation →
Accent colour, choose the first swatch for DihOS Blue. For a custom colour,
drag the hue strip and colour field or edit hex or RGB. Keep saves the
preview. Revert, Esc or 15 seconds without confirmation restores the old theme.

## Native ARM64 USB checks

1. Compare Terminal, File Explorer and Settings on the desktop with the dock,
   launcher and Settings app list. Check the [two artwork sizes](ui-icons.md)
   and scroll the lists to check that old artwork disappears on reused rows.
2. Check Settings home, narrow buttons, Quick Settings, the power menu and
   dock at two display scales. A 36 px row fits a 32 px action at normal
   scale. Smaller rows preserve padding and fall back to text if needed.
3. Switch focus between two windows. Try the blue swatch, a custom hex
   colour and RGB. Test timeout and Keep, reboot and compare profiles.
4. In Visual effects, lower opacity and enable blur. Place text behind the
   dock and switch popups. Check settled frames for transparency and stable
   window order. Compare blur off and high contrast. The dock uses software
   composition for overlapping damage when blurred. Check drag performance.
   Host tests cannot establish native glass appearance or frame rate.

## Phase 12.1 • Popup glass

Native Phase 12 feedback confirmed dock blur and reported solid popups.
Topmost blurred panels now draw over the finished window stack using the
same clipped CPU filter as the dock. The compositor paints them from back
to front before the dock and cursor. A higher ordinary window stops this
selection so a popup cannot jump above it. The original GPU filter remains
in the tree. Check Apps and Quick Settings over a patterned background at
60% opacity, including after the animation, while moving the cursor, and
when switching panels. Watch for extra CPU cost on large repaints.
