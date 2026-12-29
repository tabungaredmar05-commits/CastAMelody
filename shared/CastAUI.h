#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace casta
{
namespace colours
{
    const juce::Colour background { 0xff1f2a33 };
    const juce::Colour panel      { 0xff2a3742 };
    const juce::Colour text       { 0xffeef1ee };
    const juce::Colour track      { 0xff47596a };
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;
};

// A labelled rotary control bound to a parameter. Double-click resets it.
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramID,
          const juce::String& label, juce::Colour accent);
    void resized() override;

private:
    juce::Label caption;
    juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// A titled column of knobs with its own bypass button.
class Section : public juce::Component
{
public:
    Section (juce::AudioProcessorValueTreeState&, const juce::String& title,
             const juce::String& bypassID, juce::Colour accent);
    void addKnob (const juce::String& paramID, const juce::String& label);
    void addChoice (const juce::String& paramID);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void showBypass();

    juce::AudioProcessorValueTreeState& state;
    const juce::String title;
    const juce::Colour accent;
    juce::TextButton bypass { "Bypass" };
    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<juce::ComboBox> boxes;
    juce::OwnedArray<juce::AudioProcessorValueTreeState::ComboBoxAttachment> boxLinks;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

// Base editor: product header plus sections side by side. Scales with the window.
class Editor : public juce::AudioProcessorEditor
{
public:
    Editor (juce::AudioProcessor&, juce::AudioProcessorValueTreeState&);
    ~Editor() override;

    Section& addSection (const juce::String& title, const juce::String& bypassID, juce::Colour accent);
    void setView (juce::Component&, int width);   // optional display after the sections
    void finishLayout();   // call once, after all sections and knobs are added
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Canvas : juce::Component
    {
        juce::String title;
        void paint (juce::Graphics&) override;
    };

    juce::AudioProcessorValueTreeState& state;
    LookAndFeel look;
    Canvas canvas;
    juce::OwnedArray<Section> sections;
    juce::Component* view = nullptr;
    int viewWidth = 0;
};
}
