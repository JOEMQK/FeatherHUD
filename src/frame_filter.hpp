#pragma once
#include "hud.hpp"
#include <PresentData/PresentMonTraceConsumer.hpp>

namespace hud {
enum class Classification { Ok, Invalid, Unmarked };

// Count only timestamps with evidence for the requested metric. The consumer
// may attach several displayed frames to a single runtime Present.
template<class Record>
Classification classify(const PresentEvent& e, Mode mode, DWORD pid, uint64_t start, Record record) {
    using enum Classification;
    if (e.ProcessId != pid || e.PresentStartTime < start) return Ok;
    if (e.IsLost) return Invalid;
    if (e.PresentFailed) return Ok;
    if (mode == Mode::Present) {
        if (e.Runtime == Runtime::Other) return Ok;
        return record(e.PresentStartTime) ? Ok : Invalid;
    }
    if (e.FinalState != PresentResult::Presented) return Ok;
    for (auto [type,time] : e.Displayed) {
        if (type == FrameType::Repeated) continue;
        if (mode == Mode::Application) {
            if (type == FrameType::NotSet || type == FrameType::Unspecified) return Unmarked;
            if (type != FrameType::Application) continue;
        }
        if (!time || !record(time)) return Invalid;
    }
    return Ok;
}
}
