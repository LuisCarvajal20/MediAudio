#pragma once
#include "PluginProcessor.h"

namespace medi
{
    const juce::Colour bg      { 0xff0b0d11 };
    const juce::Colour panel   { 0xff13161c };
    const juce::Colour edge    { 0xff262c37 };
    const juce::Colour text    { 0xffdde3ec };
    const juce::Colour muted   { 0xff7b8594 };
    const juce::Colour green   { 0xff2ee59d };
    const juce::Colour pink    { 0xffff5fa8 };
    const juce::Colour orange  { 0xffff9a1f };
    const juce::Colour cyan    { 0xff49d6d0 };
    const juce::Colour purple  { 0xffb591ff };
    const juce::Colour red     { 0xffff5560 };
    const juce::Colour ok      { 0xff3ddc84 };
    const juce::Colour yellow  { 0xffe6d84a };

    inline juce::Font font (float h, bool bold = false)
    {
        return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
    }
}

//==============================================================================
class MediAudioEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
{
public:
    explicit MediAudioEditor (MediAudioProcessor&);
    ~MediAudioEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    //==========================================================================
    struct MediLookAndFeel : public juce::LookAndFeel_V4
    {
        MediLookAndFeel();
    };

    class SpectrumView : public juce::Component
    {
    public:
        explicit SpectrumView (MediAudioProcessor& p) : proc (p) {}
        void paint (juce::Graphics&) override;
    private:
        MediAudioProcessor& proc;
    };

    class EqView : public juce::Component
    {
    public:
        explicit EqView (MediAudioProcessor& p) : proc (p) {}
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent& e) override { setFromMouse (e.position, true); }
        void mouseDrag (const juce::MouseEvent& e) override { setFromMouse (e.position, false); }
        void mouseDoubleClick (const juce::MouseEvent& e) override;
    private:
        juce::Rectangle<float> plotArea() const;
        void setFromMouse (juce::Point<float>, bool);
        MediAudioProcessor& proc;
    };

    void timerCallback() override;

    //==========================================================================
    MediAudioProcessor& proc;
    MediLookAndFeel laf;

    SpectrumView spectrum;
    EqView       eqView;

    juce::ComboBox   sourceBox, targetBox;
    juce::Slider     noiseSlider, strengthSlider;
    juce::TextButton noiseButton { "Ruido rosa" };
    juce::TextButton measureButton { "Medir la sala" };
    juce::TextButton resetButton { "Restablecer EQ" };
    juce::ToggleButton eqToggle { "Corrección activa" };

    juce::Rectangle<int> inputPanel, outputPanel, sidebar;
    float shownLevel = -100.0f, roomLevel = -100.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MediAudioEditor)
};
