// Macros timed in frames: every time in them is a whole number of pictures of a game.
#pragma once
#include "core/schema.h"

namespace Frames {
double ms(double frames, double fps);
double frames(double ms, double fps);                   // whole; not 0 when there was some time
// Changes what is a time in these actions from one unit to the other. Rounds where each press begins and ends, not
// each delay for itself, so that nothing adds up.
void convert(Actions &a, bool toFrames, double fps);
void convert(Playback &p, bool toFrames, double fps);
Action converted(Action a, bool toFrames, double fps);  // a single one, for example with its standard values
double duration(const Action &a, const Playback &p);    // in the macro's unit
QVector<double> times(const Actions &a, const Playback &p, double *total = nullptr);  // when each begins, in that unit
QString text(double n);                                 // "1 frame", "16 frames"
QString summary(const Action &a, const Playback &p, const Library *lib);
QString rate(double fps);                               // "60", "59.9"
}  // namespace Frames

// What a game's pictures look like over time.
struct FrameRate {
    double fps = 0;        // what to base a macro on; 0: can't be told
    double usual = 0;      // the middle of it
    double low = 0, high = 0;  // 19 of 20 moments are above, below
    int steady = 0;        // in so many percent of the time it's that rate
    bool more = false;     // it may be more: the screen can't show it
    QString from;          // "screen" or "loop"
    bool isSteady() const { return fps > 0 && steady >= 85; }
    QString text() const;  // "60 fps, steady"
    static FrameRate of(const QVector<int> &us, const QString &from);              // from the time between pictures
    static FrameRate best(const FrameRate &screen, const FrameRate &loop, double refresh);
    static double common(double fps, double within);    // one of the rates games are capped at, if it's that close; else 0
    static double below(double fps);                    // the next of those that it always reaches
};
