#pragma once

// "Latência" window: what you hear (monitoring) and how recordings are lined up
// (measured with a loopback cable, or the driver's figure), plus a fine adjustment.

#include "LookAndFeel.h"

#include <functional>

namespace gsp::ui
{

class LatencyPanel final : public juce::Component
{
public:
    struct Info
    {
        juce::String deviceType, deviceName;
        double rate = 0.0;
        int buffer = 0;
        int reported = 0;          // driver: input + output latency (samples)
        int measured = -1;         // loopback measurement for this device setup (-1 = none)
        double fineMs = 0.0;
        int used = 0;              // compensation in use (samples)
    };

    LatencyPanel();
    void paint (juce::Graphics&) override;
    void resized() override;
    void setInfo (const Info&);
    void setStatus (const juce::String& text, bool error);
    void setMeasuring (bool);

    std::function<void()> onMeasure, onUseDriver, onOpenAudioSettings;
    std::function<void (double ms)> onFineChanged;

private:
    juce::Label title, monitorTitle, monitorText, recTitle, recText, cableText, status, fineLabel;
    juce::TextButton audioButton { juce::String::fromUTF8 ("Configurar áudio...") },
                     measureButton { "Medir com cabo" }, driverButton { "Usar o valor do driver" };
    juce::Slider fine;
};

} // namespace gsp::ui
