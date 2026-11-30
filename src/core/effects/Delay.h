#pragma once

// Stereo delay, one pedal with every voicing: Digital, Analog, Tape, Reverse, Ping Pong,
// Modulated and Dual. Time is free (ms) or locked to the TAP tempo with a subdivision.
//
// Dual: two delays with their own time (TIME / DIVISAO and TIME 2 / DIVISAO 2), sharing
// REPEATS, TONE, MOD and MIX. They run side by side (parallel) or one into the other
// (series). Stereo: "Ping-pong" makes every repeat change side (delay 1 starts on the left,
// delay 2 on the right), "L / R" keeps delay 1 on the left and delay 2 on the right.

#include "effects/Effect.h"

namespace gsp::fx
{

class Delay final : public Effect
{
public:
    enum Mode { Digital = 0, Analog, Tape, Reverse, PingPong, Modulated, Dual };
    enum Config { Parallel = 0, Series };
    enum DualStereo { LeftRight = 0, DualPingPong };
    static const std::vector<std::string>& modeNames();

    Delay();

    // Delay time in seconds currently targeted (after tempo sync), for the UI and tests.
    // voice 0 = TIME / DIVISAO, voice 1 = TIME 2 / DIVISAO 2 (Dual mode).
    double targetSeconds (int voice = 0) const noexcept;

private:
    void prepareEffect (double, int) override;
    void resetEffect() override;
    void processEffect (float* l, float* r, int n, bool inputMuted) noexcept override;
    void processDual (float* l, float* r, int n, bool inputMuted) noexcept;
    bool tailWhenBypassed() const noexcept override { return true; }

    float reverseRead (const DelayLine& line, float segment) noexcept;
    void setFilters (int mode) noexcept;

    int pMode, pTime, pSync, pDivision, pFeedback, pMix, pTone, pMod, pWidth;
    int pTime2, pDivision2, pConfig, pStereo;
    DelayLine lineL, lineR, line2L, line2R;
    OnePole lpL, lpR, hpL, hpR, lp2L, lp2R, hp2L, hp2R;
    Lfo wowL, wowR, flutterL, flutterR, modL, modR, mod2L, mod2R;
    Smoothed timeSmooth, timeSmooth2;
    double reversePhase = 0.0;
    int lastMode = -1;
};

} // namespace gsp::fx
