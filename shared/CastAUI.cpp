#include "CastAUI.h"

namespace casta
{
constexpr int sectionWidth = 148, gap = 10, header = 54, height = 500;

LookAndFeel::LookAndFeel()
{
    setColour (juce::Label::textColourId, colours::text);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonColourId, colours::background);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, colours::background);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                    float start, float end, juce::Slider& s)
{
    auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (5.0f);
    const auto r = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
    const auto c = area.getCentre();
    const auto angle = start + pos * (end - start);
    const juce::PathStrokeType stroke (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // Gain fills from 12 o'clock, cut fills back from 0 dB, others from the left.
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const auto from = bipolar ? (start + end) * 0.5f : s.getMaximum() <= 0.0 ? end : start;

    juce::Path track, value;
    track.addCentredArc (c.x, c.y, r, r, 0.0f, start, end, true);
    value.addCentredArc (c.x, c.y, r, r, 0.0f, from, angle, true);
    g.setColour (colours::track);
    g.strokePath (track, stroke);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
    g.strokePath (value, stroke);

    g.setColour (colours::text);
    g.drawLine ({ c.getPointOnCircumference (r * 0.35f, angle),
                  c.getPointOnCircumference (r - 6.0f, angle) }, 3.0f);
}

Knob::Knob (juce::AudioProcessorValueTreeState& s, const juce::String& id,
            const juce::String& label, juce::Colour accent)
{
    caption.setText (label, juce::dontSendNotification);
    caption.setJustificationType (juce::Justification::centred);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
    slider.setTitle (label);
    addAndMakeVisible (caption);
    addAndMakeVisible (slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, id, slider);

    if (auto* p = s.getParameter (id))
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
}

void Knob::resized()
{
    auto r = getLocalBounds();
    caption.setBounds (r.removeFromTop (18));
    slider.setBounds (r);
}

Section::Section (juce::AudioProcessorValueTreeState& s, const juce::String& t,
                  const juce::String& bypassID, juce::Colour a)
    : state (s), title (t), accent (a)
{
    bypass.setClickingTogglesState (true);
    bypass.setColour (juce::TextButton::buttonOnColourId, accent);
    bypass.setTitle (title + " bypass");
    bypass.onStateChange = [this] { showBypass(); };
    addAndMakeVisible (bypass);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, bypassID, bypass);
}

void Section::addKnob (const juce::String& id, const juce::String& label)
{
    addAndMakeVisible (knobs.add (new Knob (state, id, label, accent)));
    showBypass();
}

void Section::addChoice (const juce::String& id)
{
    auto* box = boxes.add (new juce::ComboBox());
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
        box->addItemList (p->choices, 1);
    box->setTitle (id);
    addAndMakeVisible (box);
    boxLinks.add (new juce::AudioProcessorValueTreeState::ComboBoxAttachment (state, id, *box));
}

void Section::showBypass()
{
    for (auto* k : knobs)
        k->setAlpha (bypass.getToggleState() ? 0.35f : 1.0f);
}

void Section::paint (juce::Graphics& g)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    g.setColour (accent);
    g.fillRect (12, 0, getWidth() - 24, 3);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    g.drawText (title, 0, 10, getWidth(), 22, juce::Justification::centred);
}

void Section::resized()
{
    auto r = getLocalBounds().reduced (10);
    r.removeFromTop (30);
    bypass.setBounds (r.removeFromBottom (28).reduced (14, 0));
    r.removeFromBottom (8);

    for (auto* box : boxes)
        box->setBounds (r.removeFromTop (34).reduced (0, 4));

    const int knobHeight = r.getHeight() / juce::jmax (3, knobs.size());
    for (auto* k : knobs)
        k->setBounds (r.removeFromTop (knobHeight).reduced (0, 4));
}

void Editor::Canvas::paint (juce::Graphics& g)
{
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText (title, gap + 4, 0, getWidth(), header, juce::Justification::centredLeft);
}

Editor::Editor (juce::AudioProcessor& p, juce::AudioProcessorValueTreeState& s)
    : AudioProcessorEditor (p), state (s)
{
    setLookAndFeel (&look);
    canvas.title = p.getName();
    addAndMakeVisible (canvas);
}

Editor::~Editor() { setLookAndFeel (nullptr); }

Section& Editor::addSection (const juce::String& title, const juce::String& bypassID, juce::Colour accent)
{
    auto* section = sections.add (new Section (state, title, bypassID, accent));
    canvas.addAndMakeVisible (section);
    return *section;
}

void Editor::setView (juce::Component& v, int width)
{
    view = &v;
    viewWidth = width;
    canvas.addAndMakeVisible (v);
}

void Editor::finishLayout()
{
    const int width = gap + sections.size() * (sectionWidth + gap) + (view != nullptr ? viewWidth + gap : 0);
    canvas.setSize (width, height);

    int x = gap;
    for (auto* s : sections)
    {
        s->setBounds (x, header, sectionWidth, height - header - gap);
        x += sectionWidth + gap;
    }

    if (view != nullptr)
        view->setBounds (x, header, viewWidth, height - header - gap);

    setResizable (true, true);
    setResizeLimits (width * 3 / 4, height * 3 / 4, width * 2, height * 2);
    getConstrainer()->setFixedAspectRatio ((double) width / height);
    setSize (width, height);
}

void Editor::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void Editor::resized()
{
    if (canvas.getWidth() > 0)
        canvas.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) canvas.getWidth()));
}
}
