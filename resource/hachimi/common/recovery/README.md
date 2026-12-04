# Screen recovery

`recovery.json` lists the controls the runtime may use to leave an
unrecognized page. Recovery is on demand: it runs only after a flow failed to
recognize its expected screen (a required pipeline task timed out, or Career
observed the same unknown page several times, or career entry could not
identify the page covering Home). A healthy run never pays for
an extra capture or match.

## Loop

Each round captures once and then:

1. stops if the caller's expected screen is visible;
2. lets the existing date-change / connection / session-error guard handle
   its dialogs (unchanged);
3. taps the first matching rule, in file order, and waits `settleMs`;
4. if no rule matches, sends `backKey.keyCode` at most `maxPresses` times,
   except in `backKey.deniedScenes`;
5. otherwise stops. For scenes in `restartScenes`, a Home-based task then
   restarts the game through the same bounded StartGame path as recovery
   dialogs. Pending purchases and races are never resubmitted.

A rule is blocked after `maxTapsPerRule` taps in one recovery, so a control
that does not leave the page cannot loop. Career sends one input per trigger,
only when the control is found at the same place on two captures `stableCheckMs`
apart (animated backgrounds such as 3D characters do not block it), then lets the
observer decide again.

Career entry and Normal Career Start react on the current frame: three unknown
frames in a row (entry), or one unknown frame after Start, are enough to look for
a popup. If the opening's own advance marker is visible, the normal skip runs
instead; if nothing can be dismissed, the original waits and budgets apply.

## Scenes

| Scene | Used by | Back key | Restart |
| --- | --- | --- | --- |
| `home` | mail, missions, shop | yes | yes |
| `race` | daily race, team race | no | yes |
| `career-entry` | career entry, before a run starts | yes | no |
| `career` | career training | no | no |

## Templates

Rules reuse the crops that already exist for each control; no copies are
kept here. `template` is relative to `resource/hachimi/`:

| Rule | Template |
| --- | --- |
| `dialog.cancel` | `career/turn/templates/goal_not_reached_cancel.png` |
| `dialog.close` | `pipelines/templates/start_game/rewards_collected_close.png` |
| `popup.skip` | `pipelines/templates/start_game/promo_skip.png` |
| `dialog.back` | `pipelines/templates/start_game/back.png` |
| `nav.back` | `career/skill/templates/career_skill_back.png` |

Only Cancel / Close / Back / Skip controls may be added. Confirmation controls (OK,
Confirm, Use, Purchase) must never become rules.

## Matching

Frames are normalized to 900 × 1600. Each rule is searched at one third
scale inside its ROIs. The best few peaks are refined at full resolution and
then must also pass a brown-lettering color check, so a flat white panel or a
differently colored control is rejected. A round that matches no rule takes
about 70 ms in a Release build.

Coverage is in `tests/GameTasks/ScreenRecoveryTests.cpp`, which uses real
captures at three resolutions, plus the runner and Career tests tagged
`[ScreenRecovery]`.
