#include "EffectsPanel.h"

using namespace ui::colours;

namespace {
constexpr int kSameAsLayer1 = 1;   // layer preset menu: item ids (presets from 2)
constexpr int kCaptionWidth = 64;
} // namespace

EffectsPanel::EffectsPanel (SidBridgeProcessor& p) : proc (p)
{
    for (auto* c : { &layersCard, &echoCard, &unisonCard, &sweepCard })
        addAndMakeVisible (*c);

    // layers
    caption (layerCount, "Layers");
    layerCount.setTooltip ("Every note plays on each layer, a group of SIDs with its own sound, transpose and level");
    layerCount.onChange = [this] (int i) {
        setInt ("fx_layers", i + 1);
        if (shownLayer > i)
            showLayer (i);
    };
    addAndMakeVisible (layerCount);
    layerTabs.setTooltip ("The layer to change below");
    layerTabs.onChange = [this] (int i) { showLayer (i); };
    addAndMakeVisible (layerTabs);
    caption (layerPreset, "Sound");
    layerPreset.setTooltip ("This layer's preset, or the same sound as layer 1 (it then follows every change to it)");
    layerPreset.onChange = [this] {
        int id = layerPreset.getSelectedId();
        if (id > 0 && shownLayer > 0)
            setInt ("fx_layer" + juce::String (shownLayer + 1) + "_preset", id == kSameAsLayer1 ? -1 : id - 2);
    };
    addAndMakeVisible (layerPreset);
    presetNote.setText ("the preset at the top", juce::dontSendNotification);
    presetNote.setFont (ui::font (ui::type::small));
    presetNote.setColour (juce::Label::textColourId, label);
    presetNote.setTooltip ("Layer 1 plays the preset chosen at the top, and the knobs change it");
    addChildComponent (presetNote);
    caption (transpose, "Transpose");
    caption (detune, "Detune");
    caption (level, "Level");
    bar (transpose, " st", true);
    bar (detune, " ct", true);
    bar (level, "%");
    transpose.setTooltip ("Semitones up or down: 12 is an octave, 7 a fifth");
    detune.setTooltip ("Cents up or down: a few cents against another layer thicken the sound");
    level.setTooltip ("The layer's volume, against its preset's");

    // echo
    caption (repeats, "Repeats");
    repeats.setTooltip ("Layer 1 plays again on SIDs of its own, each repeat later, quieter and darker");
    repeats.onChange = [this] (int i) { setInt ("fx_echo_repeats", i); };
    addAndMakeVisible (repeats);
    caption (echoTime, "Time");
    for (auto& t : msid::echoTimeNames())
        echoTime.addItem (t, echoTime.getNumItems() + 1);
    echoTime.setTooltip ("Time between repeats, in beats of the tempo (the arpeggiator's, the host's or MIDI clock's)");
    addAndMakeVisible (echoTime);
    timeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "fx_echo_time", echoTime);
    caption (feedback, "Feedback");
    caption (darken, "Darken");
    bar (feedback, "%");
    bar (darken, "%");
    feedback.setTooltip ("Each repeat's level against the one before");
    darken.setTooltip ("How far the filter closes by the last repeat (heard when the filter is on)");
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_echo_feedback", feedback));
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_echo_darken", darken));

    // unison and drift
    caption (unisonVoices, "Voices");
    unisonVoices.setTooltip ("Voices per note, detuned against each other. Each note gets a SID of its own: "
                             "as many notes at once as the layer has SIDs");
    unisonVoices.onChange = [this] (int i) { setInt ("fx_unison_voices", i + 1); };
    addAndMakeVisible (unisonVoices);
    caption (spread, "Spread");
    caption (drift, "Drift");
    bar (spread, " ct");
    bar (drift, "%");
    spread.setTooltip ("Cents from the lowest voice of a note to the highest");
    drift.setTooltip ("Each SID a little out of tune and a little brighter or darker than the next, "
                      "the same every time: like an analog polysynth");
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_unison_spread", spread));
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_drift", drift));

    // filter sweep
    caption (sweep, "Sweep");
    sweep.setTooltip ("Each note opens the filter and lets it fall back to the cutoff. Each note gets a SID of its own, "
                      "so each has its own sweep. Heard when the filter is on (LP, BP or HP)");
    sweep.onChange = [this] (int i) { setInt ("fx_filter_env", i); };
    addAndMakeVisible (sweep);
    caption (sweepAmount, "Amount");
    caption (sweepDecay, "Decay");
    bar (sweepAmount, "%");
    bar (sweepDecay, " ms");
    sweepAmount.setTooltip ("How far above the cutoff a note starts: a share of the room up to fully open");
    sweepDecay.setTooltip ("How long the filter takes to fall back to the cutoff");
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_env_amount", sweepAmount));
    attachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, "fx_env_decay", sweepDecay));

    for (auto [hint, words] : { std::pair { &layersHint, "Every note plays on each layer: a group of SIDs with a sound of its own." },
                                std::pair { &echoHint, "Layer 1 again on SIDs of its own: each repeat later, quieter and darker." },
                                std::pair { &unisonHint, "Voices: detuned copies of each note, on a SID of its own. "
                                                          "Drift: each SID a little off, like analog." },
                                std::pair { &sweepHint, "Each note opens the filter and lets it fall back, on a SID of its own. "
                                                         "Needs the filter on." } })
    {
        hint->setText (words, juce::dontSendNotification);
        hint->setFont (ui::font (ui::type::small));
        hint->setColour (juce::Label::textColourId, label);
        hint->setJustificationType (juce::Justification::bottomLeft);
        hint->setBorderSize ({});
        addAndMakeVisible (*hint);
    }
    budget.setFont (ui::font (ui::type::small));
    budget.setColour (juce::Label::textColourId, label);
    budget.setComponentID ("effects-budget");
    addAndMakeVisible (budget);

    showLayer (0);
}

EffectsPanel::~EffectsPanel()
{
    layerAttachments.clear();
    attachments.clear();
    timeAttachment.reset();
}

juce::Label& EffectsPanel::caption (juce::Component& c, const juce::String& words)
{
    auto l = std::make_unique<juce::Label> (juce::String(), words);
    l->setFont (ui::font (ui::type::small));
    l->setColour (juce::Label::textColourId, label);
    l->setBorderSize ({});
    addAndMakeVisible (*l);
    auto& ref = *l;
    captions[&c] = std::move (l);
    return ref;
}

void EffectsPanel::bar (juce::Slider& s, const juce::String& suffix, bool signedValue)
{
    s.setSliderStyle (juce::Slider::LinearBar);
    s.setColour (juce::Slider::textBoxTextColourId, bright);
    s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    if (signedValue)
        signedSuffix[&s] = suffix;   // set after each attachment (it brings its own text)
    else
        s.setTextValueSuffix (suffix);
    addAndMakeVisible (s);
}

void EffectsPanel::setInt (const juce::String& id, int value)
{
    if (auto* prm = proc.apvts.getParameter (id))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 ((float) value));
        prm->endChangeGesture();
    }
}

int EffectsPanel::getInt (const juce::String& id) const
{
    auto* prm = proc.apvts.getParameter (id);
    return prm != nullptr ? juce::roundToInt (prm->convertFrom0to1 (prm->getValue())) : 0;
}

void EffectsPanel::showLayer (int index)
{
    shownLayer = juce::jlimit (0, 3, index);
    layerTabs.setSelected (shownLayer);
    layerAttachments.clear();
    auto id = "fx_layer" + juce::String (shownLayer + 1) + "_";
    layerAttachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, id + "transpose", transpose));
    layerAttachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, id + "detune", detune));
    layerAttachments.push_back (std::make_unique<SliderAttachment> (proc.apvts, id + "level", level));
    for (auto& [slider, suffix] : signedSuffix)
    {
        slider->textFromValueFunction = [sfx = suffix] (double v) {
            int i = juce::roundToInt (v);
            return (i > 0 ? "+" : "") + juce::String (i) + sfx;
        };
        slider->updateText();
    }
    layerPreset.setVisible (shownLayer > 0);
    presetNote.setVisible (shownLayer == 0);
    presetsShown = -1;   // the menu shows this layer's choice
}

void EffectsPanel::fillLayerPresets()
{
    auto presets = proc.bridge().presets();
    layerPreset.clear (juce::dontSendNotification);
    layerPreset.addItem ("Same as layer 1", kSameAsLayer1);
    layerPreset.addSeparator();
    for (size_t i = 0; i < presets.size(); ++i)
        layerPreset.addItem (juce::String ((int) i) + "   " + presets[i].name.value_or (""), (int) i + 2);
    presetsShown = proc.bridge().presetsVersion();
}

void EffectsPanel::refresh (const BridgeStatus& st)
{
    int layers = juce::jlimit (1, 4, getInt ("fx_layers"));
    layerCount.setSelected (layers - 1);
    for (int i = 0; i < 4; ++i)
        layerTabs.chip (i).setEnabled (i < layers);
    if (shownLayer >= layers)
        showLayer (layers - 1);
    if (shownLayer > 0 && ! layerPreset.isPopupActive())
    {
        if (presetsShown != proc.bridge().presetsVersion())
            fillLayerPresets();
        int pr = getInt ("fx_layer" + juce::String (shownLayer + 1) + "_preset");
        layerPreset.setSelectedId (pr < 0 ? kSameAsLayer1 : pr + 2, juce::dontSendNotification);
    }

    int reps = juce::jlimit (0, 3, getInt ("fx_echo_repeats"));
    repeats.setSelected (reps);
    for (auto* c : { (juce::Component*) &echoTime, (juce::Component*) &feedback, (juce::Component*) &darken })
        c->setEnabled (reps > 0);

    int uv = juce::jlimit (1, 3, getInt ("fx_unison_voices"));
    unisonVoices.setSelected (uv - 1);
    spread.setEnabled (uv > 1);

    bool sw = getInt ("fx_filter_env") != 0;
    sweep.setSelected (sw ? 1 : 0);
    sweepAmount.setEnabled (sw);
    sweepDecay.setEnabled (sw);

    auto line = st.effectsInfo;
    if (layers > 1)
        line << juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) << "the preset bar and knobs change layer 1";
    budget.setText (line, juce::dontSendNotification);
}

void EffectsPanel::paint (juce::Graphics& g)
{
    g.fillAll (bg);   // over the sound cards
}

void EffectsPanel::row (juce::Rectangle<int>& area, juce::Component& c, int height)
{
    auto r = area.removeFromTop (height);
    area.removeFromTop (8);
    if (auto it = captions.find (&c); it != captions.end())
        it->second->setBounds (r.removeFromLeft (kCaptionWidth));
    c.setBounds (r);
}

void EffectsPanel::resized()
{
    auto r = getLocalBounds();
    budget.setBounds (r.removeFromBottom (20));
    r.removeFromBottom (8);
    // echo has the most to fit on a row (Off 1 2 3), unison and sweep the least
    int w = (r.getWidth() - 36) / 20;
    layersCard.setBounds (r.removeFromLeft (w * 6));
    r.removeFromLeft (12);
    echoCard.setBounds (r.removeFromLeft (w * 5));
    r.removeFromLeft (12);
    unisonCard.setBounds (r.removeFromLeft (w * 9 / 2));
    r.removeFromLeft (12);
    sweepCard.setBounds (r);
    auto hintArea = [] (juce::Rectangle<int> c) { return c.removeFromBottom (48); };
    layersHint.setBounds (hintArea (layersCard.content()));
    echoHint.setBounds (hintArea (echoCard.content()));
    unisonHint.setBounds (hintArea (unisonCard.content()));
    sweepHint.setBounds (hintArea (sweepCard.content()));

    auto c = layersCard.content();
    row (c, layerCount, 30);
    row (c, layerTabs, 30);
    row (c, layerPreset, 28);
    presetNote.setBounds (layerPreset.getBounds());   // layer 1: where the menu is for the others
    row (c, transpose);
    row (c, detune);
    row (c, level);

    c = echoCard.content();
    row (c, repeats, 30);
    row (c, echoTime, 28);
    row (c, feedback);
    row (c, darken);

    c = unisonCard.content();
    row (c, unisonVoices, 30);
    row (c, spread);
    row (c, drift);

    c = sweepCard.content();
    row (c, sweep, 30);
    row (c, sweepAmount);
    row (c, sweepDecay);
}
