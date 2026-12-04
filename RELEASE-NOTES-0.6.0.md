# RushVR 0.6.0

**Until Dawn: Rush of Blood on a Windows PC**, in VR (a Meta Quest 3 through Virtual Desktop or
another OpenXR headset) **or now flat on your monitor, no headset needed**. Bring your own copy of
the game (US CUSA03683, Europe CUSA02350 or Asia CUSA04006, version 1.00); nothing of it is included.

## What's new in 0.6.0: flat mode

**Play without a headset.** In the start-up window, press **Flat** in the Headset card, choose how
you play, and press Play. The game shows in its window on the PC (press **F11** for full screen) and
no VR software is started. In the game's own start-up question, choose the **DualShock** controller.

**With a controller** (any kind: DualSense, Xbox and others):

| | |
| --- | --- |
| Fire | Right trigger: right gun, left trigger: left gun |
| Reload | Right bumper: right gun, left bumper: left gun |
| Aim | Each stick aims its arm |
| Look around | D-pad (the guns turn with the view) |
| Lean left / right, duck | Hold L3 / R3, both to duck |
| Look straight ahead again | Hold OPTIONS for a second, or press the PS / Xbox button |

**With keyboard and mouse:**

| | |
| --- | --- |
| Look and aim | Mouse: both guns aim at the middle of the screen |
| Fire | Left click: left gun, right click: right gun |
| Reload | R: both guns, Q: left gun, E: right gun |
| Lean left / right, duck | Hold A / D, S or Ctrl to duck |
| Arms together / apart | Mouse wheel down / up (the arms follow it at once) |
| Cross / OPTIONS | Space or Enter / Esc (hold Esc for a second to look straight ahead again) |
| Free the mouse | Alt+Tab (click into the game's window to hand it back) |

The picture is a **centred widescreen view**: straight ahead, where the guns aim, is the middle of
the window. With keyboard and mouse a small patch to the game makes the arms sit exactly where the
wheel puts them, with no creeping or lag.

The mouse sensitivity is a slider in the start-up window (8 by default). The keys can be changed in
`pc-vr\user\input_config\flat-keyboard.ini` (press F8 in the game to read it again). In flat mode the
options only a headset uses are greyed out; they stay as you set them for VR. Switch back with the
**VR** button.

### Also new (VR and flat)

- **Choose how the game's window shows**: windowed, fullscreen or borderless fullscreen, in the
  start-up window's PC window card (F11 still switches while you play).
- **No more flickering black and white blocks at the top left of the game's window.**

### Known in flat mode

- The picture is still cut out of the left eye's VR picture. A picture drawn just for a monitor
  needs more changes inside the game; that comes later.
- Both eyes are still drawn, so flat mode is as demanding for the PC as VR. Lower the resolution
  slider (or press Low) if it stutters.
- The d-pad and the stick clicks (L3 / R3) are used by flat mode, so the game itself doesn't see them.

Everything from 0.5.7 is included: Korean / Asian release support, no more surprise calibration
screens, and all of 0.5.6 (the SteamVR start-up crash fix, the Log tab, the sharper picture, the
headset choice and any VR controllers as Move wands).

## What you need

A Windows 10/11 PC with a Vulkan 1.3 graphics card (an RTX 4080 laptop was used) and the game. For
VR: a headset (a Meta Quest 3 with Virtual Desktop was used; a PS VR2 needs Sony's PC adapter and
SteamVR) and your VR controllers or a PS5 DualSense. For flat mode: a controller, or keyboard and
mouse. Start `RushVR.exe`.

Windows may warn about an unknown publisher (the file is not signed): choose "More info", then
"Run anyway". Your antivirus may also look twice at a program that unpacks other programs; the
source of everything inside is in this repository.

## Known problems

- The game can close by itself now and then (sometimes right after a save); being looked at.
- Small stutters now and then; the player's arms can look dark in the intro.
- Headsets and controllers other than the Quest 3 and its controllers are untested in VR.
- Levels 5 and later are untested.

Full list of changes: [CHANGELOG.md](CHANGELOG.md). Licensed GPL-2.0-or-later, built on
[shadPS4](https://github.com/shadps4-emu/shadPS4); the source of this exe is in this repository.
Not affiliated with Sony Interactive Entertainment.
