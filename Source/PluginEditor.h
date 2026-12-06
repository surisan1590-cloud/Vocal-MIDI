#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

// A simple vertical list of labelled parameter controls.
class ParamPanel : public juce::Component
{
public:
    explicit ParamPanel (juce::AudioProcessorValueTreeState& s) : apvts (s) {}

    void addSlider (const juce::String& id, const juce::String& label, const juce::String& suffix = {});
    void addCombo (const juce::String& id, const juce::String& label);
    void addToggle (const juce::String& id, const juce::String& label);
    void resized() override;
    int preferredRows() const { return (int) rows.size(); }

private:
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Row
    {
        juce::Label label;
        std::unique_ptr<juce::Component> comp;   // declared before attachments: destroyed after them
        std::unique_ptr<SA> sa;
        std::unique_ptr<CA> ca;
        std::unique_ptr<BA> ba;
    };

    juce::AudioProcessorValueTreeState& apvts;
    std::vector<std::unique_ptr<Row>> rows;
};

// Trigger page: four sound slots with Learn / Clear, plus sensitivity settings.
class TriggersPanel : public juce::Component, private juce::Timer
{
public:
    explicit TriggersPanel (VocaProcessor& p);
    ~TriggersPanel() override { stopTimer(); }
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;

    struct Slot
    {
        juce::ToggleButton enable;
        juce::Label name;
        juce::Slider note;
        juce::TextButton learn { "Learn" }, clear { "Reset" };
        juce::Label state;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> enAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> noteAtt;
    };

    VocaProcessor& proc;
    Slot slots[4];
    ParamPanel common;
    juce::Label hint;
};

class LevelMeter : public juce::Component
{
public:
    void setLevel (float db, float gateDb) { level = db; gate = gateDb; repaint(); }
    void paint (juce::Graphics&) override;
private:
    float level = -120.f, gate = -45.f;
};

class VocaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit VocaEditor (VocaProcessor&);
    ~VocaEditor() override { stopTimer(); }
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    VocaProcessor& proc;
    LevelMeter meter;
    juce::Label noteLabel, hzLabel, drumLabel, title;
    juce::ComboBox modeBox;
    juce::TextButton panic { "Panic" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAtt;

    ParamPanel inputPanel, pitchPanel, chordPanel, exprPanel, outPanel;
    TriggersPanel triggersPanel;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };

    int lastDrumCounter = 0;
    int drumFlash = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocaEditor)
};
