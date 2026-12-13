#pragma once

#include <QString>

// The phone's media volume while projecting.
//
// Sailfish applies the media volume per stream: module-meego-mainvolume keeps
// one volume step per audio route and module-stream-restore-nemo pushes it onto
// every "x-maemo" stream (all apps). Our capture sink records the streams
// AFTER that volume, so a quiet phone meant a quiet car. Android Auto sends
// media at full scale and leaves loudness to the car, so while projecting we
// hold the media volume at its top step and give the user's step back after.
//
// This goes through the main-volume D-Bus API (PulseAudio's own D-Bus server),
// never `pactl set-sink-input-volume`: stream-restore saves a stream volume set
// that way as the phone's media volume, which is how it got stuck at maximum.
class MainVolume
{
public:
    // Raise to the top step, remembering the user's step (also on disk, so a
    // crash mid-session is undone by restoreLeftover() on the next start).
    void boost();
    // Called periodically while projecting: undo phone volume-key presses, as
    // on Android where the phone's keys do not change the car's media level.
    void reassert();
    // Give the user's step back. On another route (a call, the car's
    // Bluetooth gone) that waits, on disk, until the route returns.
    void restore();
    bool boosted() const { return m_boosted; }

    // Put back a step left on disk by boost() (after a crash, or a restore
    // that waited for its route). True when nothing is left to do; otherwise
    // it keeps checking every few seconds.
    static bool restoreLeftover();

    // Log line for the last action ("" when nothing happened).
    QString takeLog() { QString s = m_log; m_log.clear(); return s; }

private:
    bool m_boosted = false;
    uint m_count = 0;    // StepCount of the route we boosted
    uint m_original = 0; // the user's step on it
    uint m_target = 0;   // the step we hold
    QString m_log;
};
