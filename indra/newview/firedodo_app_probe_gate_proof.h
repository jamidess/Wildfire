#ifndef FIREDODO_APP_PROBE_GATE_PROOF_H
#define FIREDODO_APP_PROBE_GATE_PROOF_H

#include <cstdint>

namespace firedodo_app_probe_gate
{
struct Sample
{
    std::uint32_t doFrameCalls = 0;
    std::uint32_t entryViewerFrame = 0;
    std::uint32_t nonHeadlessDisplayCalls = 0;
    std::uint32_t startedProbeGateCalls = 0;
    std::uint32_t gateViewerFrame = 0;
    std::uint32_t legacyProbeRejections = 0;
    bool headlessAtEntry = false;
    bool disconnectedAtEntry = false;
    bool startedAtEntry = false;
    bool viewerWindowAtEntry = false;
    bool platformWindowAtEntry = false;
    bool legacyCaptureRequestedAtGate = false;
};

inline thread_local Sample* active = nullptr;
}

#endif
