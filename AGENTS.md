# DihOS development notes

The user draws all icons. Use their supplied assets or leave the icon out. Keep sign-in, lock and profile management consistent with the current desktop controls, cursor and theme. Reserve visual redesign for a coordinated desktop-wide pass.

App artwork is 32×32. Use the [shared UI icon pack](docs/ui-icons.md) for 16×16 actions and navigation. Keep text fallbacks and use nearest-neighbour integer enlargement. New profiles default to square corners.

For Settings work, including a redesign, use captions sparingly on navigation rows to clarify what opens. Detail pages should go straight from their heading to controls. Keep relevant status, units and errors. See the [Settings design decision](docs/desktop-phase7.md#settings-design-decision-for-the-next-redesign).

For SAC, shell, terminal or Dite changes, read the [SAC 2.0 master plan](docs/sac2/master-plan.md), [decision log](docs/sac2/decisions.md) and [progress tracker](docs/sac2/progress.md) first. Follow the links to the relevant specification. The [terminal guide](docs/terminal.md) describes the existing interface.

Use the current request to determine scope. The roadmap alone does not authorize implementation. Preserve unrelated work. When implementing a milestone, keep the kernel buildable, update documentation and record actual checks and remaining gaps in the tracker. Distinguish host tests, cross-builds and live boot results.
