// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

#include "common/types.h"

namespace Core::Vr {

struct Vec3 {
    float x{};
    float y{};
    float z{};
};

struct Quat {
    float x{};
    float y{};
    float z{};
    float w{1.0f};
};

struct Pose {
    Vec3 position;
    Quat orientation;
};

Quat Multiply(const Quat& a, const Quat& b);
Quat Conjugate(const Quat& q);
Quat Normalize(const Quat& q);
Vec3 Rotate(const Quat& q, const Vec3& v);
Quat FromYawPitch(float yaw, float pitch);
/// Yaw about +Y, then pitch about +X, then roll about +Z, in radians.
Quat FromYawPitchRoll(float yaw, float pitch, float roll);
/// Keeps only the rotation about the vertical axis.
Quat YawOnly(const Quat& q);

/// Per-eye field of view as tangents of the half angles. "out" is the temple side and "in" the
/// nose side, so one set of values describes both eyes (this is how libSceHmd reports it).
struct Fov {
    float tan_out{1.20743f};
    float tan_in{1.181346f};
    float tan_top{1.262872f};
    float tan_bottom{1.262872f};
};

/// Flat mode's widescreen view. The title draws each eye inside a lens circle; the window shows
/// a rectangle from inside the left eye's circle, centred on straight ahead (which is not the
/// circle's middle), the same amount to the left and right, and up and down: a plain widescreen
/// picture, not the off-centre cut-out of a headset's eye. The title is told the same field of
/// view as without it (telling it another one moved the lens circle into the picture).
struct FlatFrame {
    Fov fov;       ///< What the title is told (for the left eye "out" is its left side).
    float tan_h{}; ///< The rectangle reaches this far left and right of straight ahead,
    float tan_v{}; ///< and this far up and down (tangents).
};
/// The widest such rectangle for a window width_per_height in shape, at most max_degrees across
/// (0: as wide as fits).
FlatFrame MakeFlatFrame(const Fov& told, float max_degrees, float width_per_height);
/// The part of the title's picture (both eyes side by side, 0 to 1 across and down all of it)
/// that fills a window of that shape: straight ahead in its middle, as much as the frame has.
struct PictureCrop {
    float x{}, y{}, w{1.0f}, h{1.0f};
};
PictureCrop FlatCropFor(const FlatFrame& frame, float window_width_per_height);

/// A tracked device sample, expressed in PSVR tracker space: metres, +X right, +Y up and
/// -Z towards the camera the player is facing.
struct DeviceState {
    Pose pose;
    Vec3 linear_velocity;
    Vec3 angular_velocity;
    u64 sequence{}; ///< Host sample counter, 0 when the host never reported this device.
    bool tracked{};
};

/// What a title asks of the controller: its two rumble motors and the colour of its light.
struct PadFeedback {
    u8 small_motor{};
    u8 large_motor{};
    u8 red{};
    u8 green{};
    u8 blue{};

    bool operator==(const PadFeedback&) const = default;
};

/// Everything the host needs to put one emulated HMD frame in front of the user's eyes.
struct PresentedFrame {
    u32 id{};         ///< Matches the marker the presenter stamps into the frame.
    Pose render_pose; ///< Head pose the guest rendered this frame with, in host space.
    Fov fov;          ///< Field of view the eye images were rendered with.
    u32 eye_width{};
    u32 eye_height{};
};

struct Config {
    bool headset_connected{false};
    float ipd{0.063f};
    Fov fov{};
    /// The field of view the title is told of is the headset's own (as the host found it), not
    /// a PlayStation VR's; fov_scale applies to either.
    bool fov_from_headset{false};
    float fov_scale{1.0f};
    /// Where the player's resting head position sits in tracker space. The PS Camera is the
    /// origin, so the player is placed a comfortable distance in front of it.
    Vec3 origin_offset{0.0f, 0.0f, 1.5f};
    /// Refresh rate the emulated headset panel runs at. The game renders 60 fps reprojected
    /// to 120 Hz.
    u32 refresh_rate{120};
    /// Sweeps the head when no host is feeding poses, so stereo output can be checked on a
    /// desktop build.
    bool demo_motion{false};
    /// Where a controller is held when the host cannot see it: relative to the player's head
    /// position, or to the resting head position when it does not follow the head. A gamepad has
    /// no positional tracking outside of the PS Camera, so this is the normal case. The default
    /// is an arm's reach in front of the chest, which is also where titles ask for the controller
    /// to be presented when they calibrate.
    Vec3 pad_offset{0.0f, -0.17f, -0.50f};
    bool pad_follows_head{true};
    /// Flat mode (SHADPS4_FLAT=1): the title gets a headset, but no real one is behind it. The
    /// player sees one eye's picture in the window on the PC and turns the view with the mouse
    /// (SHADPS4_FLAT_CONTROLS=keyboard) or the d-pad; the controller is held in front of the
    /// view and points where it looks, so the guns turn with it.
    bool flat{false};
    bool flat_mouse{false};
    /// Degrees the view turns for 100 pixels of mouse movement (SHADPS4_FLAT_MOUSE).
    float flat_mouse_degrees{8.0f};
    bool flat_invert_y{false};
    /// Degrees a second the view turns while the d-pad is held (SHADPS4_FLAT_LOOK_SPEED).
    float flat_look_speed{90.0f};
    /// The widescreen view (see FlatFrame; SHADPS4_FLAT_WIDE=0: the plain cut-out of the left
    /// eye as before) and how wide it is at most, in degrees across (SHADPS4_FLAT_FOV; 0: as
    /// wide as the lens circle allows).
    bool flat_wide{true};
    float flat_fov{0.0f};
    /// How far below the eyes the hands are held, in metres (SHADPS4_FLAT_HANDS, in cm).
    float flat_hands_below{0.11f};
};

class Runtime {
public:
    static Runtime& Instance();

    /// Decides whether a virtual headset is plugged in for the title being booted.
    void Configure(bool psvr_supported, bool psvr_required);

    bool IsHeadsetConnected() const {
        return config.headset_connected;
    }
    bool IsFlat() const {
        return config.flat;
    }
    /// Flat mode with keyboard and mouse: the window keeps the mouse and turns the view with it.
    bool FlatUsesMouse() const {
        return config.flat && config.flat_mouse;
    }
    /// Flat mode's widescreen view, when it is on (null otherwise).
    const FlatFrame* WideFlatFrame() const {
        return config.flat && config.flat_wide ? &flat_frame : nullptr;
    }
    /// Flat mode: the mouse moved by this many pixels (right and down positive).
    void FlatMouseMoved(float dx, float dy);
    /// Flat mode: a direction of the d-pad was pressed or let go. The d-pad turns the view
    /// while it is held, and the title does not see it.
    enum class FlatLook { Up, Down, Left, Right };
    void FlatDpad(FlatLook direction, bool pressed);
    /// Flat mode: leaning the head to the side, or ducking, while held (to get out of the way
    /// of what the ride swings at the player). Leaning both ways at once is ducking.
    enum class FlatMove { LeanLeft, LeanRight, Duck };
    void FlatBody(FlatMove move, bool pressed);
    /// Flat mode: both hands further out (positive) or closer in, in steps of the mouse wheel.
    void FlatReach(float steps);
    const Config& GetConfig() const {
        return config;
    }

    /// Whether the headset is on the player's head. A host that can tell says so; a title asks
    /// (the headset has a sensor for it) and waits for the player while it is not.
    void SetHeadsetWorn(bool worn) {
        headset_worn.store(worn, std::memory_order_relaxed);
    }
    bool IsHeadsetWorn() const {
        return headset_worn.load(std::memory_order_relaxed);
    }

    // Host side. Poses arrive in host space: the headset's own, whose origin and heading are
    // wherever its system last put them. Where the player actually sits in it, and which way
    // they face, is the "seat" (see RecenterSeat); the title is given poses relative to that.
    void UpdateHead(const DeviceState& host_state);
    /// Declares the head's present position to be the resting one and the direction it looks
    /// in to be straight ahead. A title places its world around where the player sat when it
    /// last took stock (PlayStation VR: at its start, and when the player holds OPTIONS), and
    /// expects them to face the camera that tracks them; a player who has since moved, or who
    /// faces another way than the headset's system assumes, sits in the wrong spot of that
    /// world. Happens by itself for the first pose and when the title first asks for one.
    void RecenterSeat();
    /// RecenterSeat, and the title is told to take stock again, the way the console tells it
    /// when the player asks for the view to be reset.
    void RequestRecenter();
    /// For a host whose poses are counted from the seat already (scripted tests): the seat is
    /// the origin of its space and stays there until RecenterSeat is called.
    void FixSeat();
    void UpdatePad(const DeviceState& host_state);
    /// The host that said where the controller is and how it is turned (UpdatePad) no longer
    /// does: it is placed by what else is known of it again.
    void ReleasePad();
    /// For hosts that only know how the controller is turned (from its motion sensors) and not
    /// where it is. The runtime then places it with Config::pad_offset.
    void UpdatePadOrientation(const Quat& orientation, const Vec3& angular_velocity);
    /// The controller's own motion sensors, for hosts that have nothing better. Readings are in
    /// the controller's frame (+X right, +Y out of the face buttons, +Z towards the player), in
    /// rad/s and m/s² with gravity included, as SDL reports them. The runtime works out how the
    /// controller is turned from them.
    void UpdatePadGyro(const Vec3& angular_velocity);
    void UpdatePadAcceleration(const Vec3& acceleration);
    /// Declares the direction the controller points in right now to be straight ahead.
    void ResetPadYaw();
    /// Whether the controller's motion sensors ever said how it is held.
    bool PadMotionKnown() const {
        std::scoped_lock lock{mutex};
        return pad_attitude_valid;
    }

    /// What a player does with the controller about the view itself, where no application
    /// around the emulator sees to it: the first press of X once the headset shows the game
    /// takes where the head is then for the player's seat (they have settled, controller in
    /// hand); OPTIONS held for a second resets the view, as on a PlayStation VR, and so does
    /// the PS button. The buttons still reach the title.
    enum class PadButton { Cross, Options, Home };
    void EnableViewGestures(bool enabled);
    void NotePadButton(PadButton button, bool pressed);
    /// To be called often: holding a button takes time.
    void PollViewGestures();
    /// For hosts that see where the controller is held (the hands around it) but not how it is
    /// turned; the motion sensors keep providing that.
    void UpdatePadPosition(const Vec3& host_position, const Vec3& linear_velocity);
    /// The host lost sight of the controller: it stays where it was last seen, relative to
    /// the player (or where Config::pad_offset puts it if it never was seen).
    void ClearPadPosition();
    /// Replaces Config::pad_offset, and forgets where the controller was last seen.
    void SetPadOffset(const Vec3& offset);
    /// What the host can tell about the controller's heading (0 = straight ahead, positive to
    /// the left). The attitude worked out from the motion sensors is pulled towards it, which
    /// takes out the drift a gyroscope has about the vertical.
    void UpdatePadYawReference(float yaw);

    // The other direction: what the title wants the real controller to do.
    void SetPadVibration(u8 small_motor, u8 large_motor);
    void SetPadLight(u8 red, u8 green, u8 blue);
    void SetPadFeedbackListener(std::function<void(const PadFeedback&)> listener);
    void UpdateOptics(const Fov& fov, float ipd);
    /// What the host's headset shows of the world, both eyes together (the widest of the two to
    /// every side), as soon as it knows. Kept in the user folder for later starts.
    void NoteHeadsetFov(const Fov& fov);
    /// The field of view the title is told its headset has (sceHmdGetFieldOfView: titles ask
    /// once, when they open the headset). With Config::fov_from_headset that is the host
    /// headset's own, which is waited for a while if the host does not know it yet.
    Fov TitleFov();
    /// The host's display refreshed (see Protocol::Refresh), at `time` nanoseconds of the
    /// steady clock, or just now if that is 0.
    void NoteDisplayRefresh(float rate, u64 time);
    struct DisplayRefresh {
        u64 sequence{}; ///< How many the host has told of, 0 for none.
        std::chrono::steady_clock::time_point time;
        float rate{};
    };
    DisplayRefresh GetDisplayRefresh() const;
    /// How often the emulated headset refreshes: as often as the host's display while the host
    /// tells of its refreshes, as often as Config::refresh_rate says otherwise.
    float HeadsetRefreshRate() const;

    // Guest side, tracker space.
    DeviceState GetHead();
    DeviceState GetPad();

    /// Quest controllers as Move wands: a device sample in host space, seen from the
    /// player's seat, in tracker space. The same arithmetic UpdatePad does, without keeping it.
    DeviceState ToTrackerSpace(const DeviceState& host_state) const;

    /// Converts a tracker-space pose handed back by the guest into host space.
    Pose ToHostSpace(const Pose& tracker_pose) const;

    u32 NextFrameId() {
        return ++frame_counter;
    }
    void SetFrameListener(std::function<void(const PresentedFrame&)> listener);
    void NotifyFramePresented(const PresentedFrame& frame);

private:
    Runtime();

    DeviceState DemoHead() const;
    /// Flat mode: the head where the view looks, after turning it for the time since last.
    DeviceState FlatHeadLocked();
    DeviceState FlatPadLocked() const;
    void RecenterSeatLocked();
    void PlaceHead();
    Vec3 PositionToTracker(const Vec3& host) const;
    Vec3 DirectionToTracker(const Vec3& host) const;

    Config config;
    std::atomic<bool> headset_worn{true};
    std::atomic<bool> view_gestures{};
    std::mutex gesture_mutex;
    bool gesture_seat_taken{};
    bool gesture_options_down{};
    bool gesture_options_fired{};
    std::chrono::steady_clock::time_point gesture_options_since;
    mutable std::mutex mutex;
    DeviceState head;
    // What the host last said of the head, in its own space, and the seat in that space.
    DeviceState host_head;
    // Where the head was a moment ago, and how fast that says it moves.
    Vec3 head_seen_position;
    std::chrono::steady_clock::time_point head_seen_time;
    bool head_seen{};
    Vec3 head_speed;
    Vec3 seat_position;
    Quat seat_yaw;
    bool seat_valid{};
    // The seat before the last reset of the view, for the frames that were drawn from it and
    // are only shown after.
    Vec3 previous_seat_position;
    Quat previous_seat_yaw;
    std::chrono::steady_clock::time_point seat_changed;
    bool title_asked{};
    DeviceState pad;
    bool pad_position_tracked{};
    // Smoothed point the untracked controller hangs off.
    Vec3 pad_anchor;
    bool pad_anchor_valid{};
    std::chrono::steady_clock::time_point pad_anchor_time;
    // Attitude estimated from the controller's motion sensors.
    Quat pad_attitude;
    Vec3 pad_acceleration;
    bool pad_acceleration_valid{};
    bool pad_attitude_valid{};
    std::chrono::steady_clock::time_point pad_motion_time;
    // Where the host last saw the controller, in tracker space.
    Vec3 pad_seen_position;
    Vec3 pad_seen_velocity;
    bool pad_seen{};
    // Where it was last seen relative to the anchor, to stay there once out of sight.
    Vec3 pad_seen_offset;
    bool pad_seen_offset_valid{};
    std::chrono::steady_clock::time_point pad_seen_time;
    // Where the controller is reported to be; follows the above without jumping.
    Vec3 pad_shown_position;
    bool pad_shown_valid{};
    std::chrono::steady_clock::time_point pad_shown_time;
    float pad_yaw_reference{};
    bool pad_yaw_reference_valid{};
    std::chrono::steady_clock::time_point pad_yaw_reference_time;
    DisplayRefresh display_refresh;
    // The host headset's field of view, once known.
    std::condition_variable headset_fov_known;
    Fov headset_fov;
    bool has_headset_fov{};
    PadFeedback pad_feedback;
    std::function<void(const PadFeedback&)> pad_feedback_listener;
    std::function<void(const PresentedFrame&)> frame_listener;
    u32 frame_counter{};
    // Flat mode: which way the view looks (radians; yaw positive to the left, pitch up), and
    // the d-pad directions held.
    float flat_yaw{};
    float flat_pitch{};
    std::array<bool, 4> flat_dpad{};
    std::array<bool, 3> flat_body{};
    // How far the head is leaned (to the right) and lowered, in metres, eased towards what is
    // held; and how far in front of the head the hands are.
    float flat_lean{};
    float flat_duck{};
    Vec3 flat_head_velocity;
    float flat_reach{0.50f};
    FlatFrame flat_frame;
    Vec3 flat_angular_velocity;
    std::chrono::steady_clock::time_point flat_time;
    bool flat_time_valid{};
    u64 flat_sequence{};
};

} // namespace Core::Vr
