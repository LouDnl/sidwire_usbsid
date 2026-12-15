// The Effects panel (Voices 24 / 30): layers, echo, unison and drift, a filter sweep per note.
// It opens over the Play tab's sound cards from its Effects button; every control is a plugin
// parameter (fx_*), so a DAW saves and automates them like the rest.
#pragma once

#include "PluginProcessor.h"
#include "Ui.h"

class EffectsPanel : public juce::Component
{
public:
    explicit EffectsPanel (SidBridgeProcessor&);
    ~EffectsPanel() override;

    /// Editor timer: parameters -> buttons, what the SIDs do.
    void refresh (const BridgeStatus&);
    /// The layer whose transpose / detune / level / preset show (0-3).
    void showLayer (int index);
    int layerShown() const { return shownLayer; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    void setInt (const juce::String& id, int value);
    int getInt (const juce::String& id) const;
    void bar (juce::Slider&, const juce::String& suffix, bool signedValue = false);
    juce::Label& caption (juce::Component& c, const juce::String& words);
    void row (juce::Rectangle<int>& area, juce::Component& c, int height = 26);
    void fillLayerPresets();

    SidBridgeProcessor& proc;
    ui::Card layersCard { "Layers" }, echoCard { "Echo" }, unisonCard { "Unison and drift" }, sweepCard { "Filter sweep" };

    ui::Segmented layerCount { { "1", "2", "3", "4" } };
    ui::Segmented layerTabs { { "Layer 1", "Layer 2", "Layer 3", "Layer 4" } };
    juce::ComboBox layerPreset;
    juce::Label presetNote;
    juce::Slider transpose, detune, level;

    ui::Segmented repeats { { "Off", "1", "2", "3" } };
    juce::ComboBox echoTime;
    juce::Slider feedback, darken;

    ui::Segmented unisonVoices { { "1", "2", "3" } };
    juce::Slider spread, drift;

    ui::Segmented sweep { { "Off", "On" } };
    juce::Slider sweepAmount, sweepDecay;

    juce::Label budget, layersHint, echoHint, unisonHint, sweepHint;
    std::map<juce::Slider*, juce::String> signedSuffix;   // +/- sliders: their unit
    std::map<juce::Component*, std::unique_ptr<juce::Label>> captions;
    int shownLayer = 0, presetsShown = -1;
    // last: attachments must go before the controls they attach to
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> timeAttachment;
    std::vector<std::unique_ptr<SliderAttachment>> attachments, layerAttachments;
};
