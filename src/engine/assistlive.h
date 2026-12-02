// What Assistance does right now, handed to the hook's thread as a whole. Once it's there only that thread uses it.
#pragma once
#include <atomic>
#include <memory>

#include "assist/keyfilter.h"
#include "assist/pointer.h"

struct AssistLive {
    std::unique_ptr<Assist::KeyFilter> keys;
    std::unique_ptr<Assist::PointerFilter> pointer;
    bool raw = false;                          // the pointer's changes go out as corrections that raw input reports
    std::unique_ptr<Assist::WheelFilter> wheel;
    std::unique_ptr<Assist::Edges> edges;
    std::shared_ptr<Assist::Notes> notes;
    std::shared_ptr<std::atomic<double>> target;   // over a target: 0 to 1, from the crosshair
    bool strain = false;                       // presses are counted
    bool stuck = false;                        // stuck keys are let go
    bool mouse() const { return pointer || wheel || edges || strain; }
};
