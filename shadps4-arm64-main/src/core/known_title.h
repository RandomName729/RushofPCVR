// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

namespace Core::Vr {
struct Vec3;
}

/// What is known about the inner workings of particular titles, and what the emulator does with
/// it. Everything here applies to one exact build of one title and does nothing for any other.
///
/// Until Dawn: Rush of Blood (CUSA03683 of the US, CUSA02350 of Europe, CUSA04006 of Asia, in
/// English, Chinese and Korean):
///  - It draws both eyes into one picture, side by side, 2304x1296 on the console and 2688x1512
///    on its Pro model, from a list of sizes in its data and a pool of graphics memory that
///    is larger by 200 MB on the Pro. SHADPS4_ROB_EYE_WIDTH=<pixels> (1152 on the console, up
///    to 2880) writes a larger size of the same shape into the list, and the pool with it.
///
/// Astro Bot Rescue Mission (CUSA12392):
///  - It advances its world by one sixtieth of a second for every frame it draws, however long
///    the frame took: where frames take longer than that, on anything slower than the console
///    it was made for, the whole game runs in slow motion (half speed at 30 frames a second).
///    Its engine keeps the step in three places, written by the one function that sets its
///    frame rate, and reads them wherever time passes. The emulator writes them, frame by
///    frame, with what frames really take: the game then runs by the clock.
///  - Its tracking manager keeps the point it counts head positions from, and the position
///    counted from it, which is what a view that is off shows up in.
namespace Core::KnownTitle {

/// Whether the title is Until Dawn: Rush of Blood, in any of its releases: the US one
/// (CUSA03683), the European one (CUSA02350) or the Asian one in English, Chinese and Korean
/// (CUSA04006); or another that calls itself so (its name has "Rush of Blood" in it, in
/// English or Korean). SHADPS4_ROB_RELEASE=1 takes any title for it. What is done for it is
/// found in the game by what the code says, and nothing is changed unless all of it is found.
bool IsRushOfBlood();

/// The release of Rush of Blood this is, as a name for the log ("US", "Europe", ...).
const char* RushRelease();

/// Whether the game was patched to take the sticks without its dead zone (flat mode with
/// keyboard and mouse, see PatchRushArms): the mouse wheel then starts the sticks at the middle.
bool RushSticksWithoutDeadZone();

/// Called when the title has handed in a frame (sceGnmSubmitDone): sets the title's time step
/// to what its frames take. SHADPS4_TITLE_TIMESTEP=0 leaves the title to its own; a number of
/// frames a second instead of 0 is the slowest rate still made up for (20 unless told).
/// SHADPS4_TITLE_RESOLUTION=<3..6> holds the title to one size for its scene.
/// SHADPS4_VR_PACE=<2..6> gives every frame that many refreshes of the display.
void OnFrameSubmitted();

/// How many refreshes of the display a frame of the title is given at the moment, 0 where
/// nothing is known about that. The title waits for two refreshes of its headset before it
/// goes on to the next frame, and goes on at once when a frame took longer: it is then on a
/// pace of its own that the display knows nothing of. Given three, the emulated headset
/// refreshes one and a half times as slowly as the display, and the title keeps in step with
/// the display again, at a frame for every three refreshes.
u32 FramePace();

/// Called with the head position just handed to the title: what the title makes of it goes to
/// the log every now and then, and whenever the title takes stock of the player's seat anew.
void NoteView(const Vr::Vec3& tracker_head);

/// Called once the title is known and before its memory is set up. A title that is to draw
/// larger pictures than on the console (SHADPS4_TITLE_EYE_WIDTH=<pixels>, the width of the
/// largest, 1440 on the console; Rush of Blood: SHADPS4_ROB_EYE_WIDTH=<pixels>) needs more
/// memory than the console has.
void Prepare();

/// Called when the title's executable is in memory, before any of it runs: the sizes the title
/// draws at, and the memory it sets aside for that, are written into it where they are larger.
void OnGameLoaded(VAddr base, u64 size);

} // namespace Core::KnownTitle
