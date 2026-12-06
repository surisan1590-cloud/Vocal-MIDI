#include "PluginEditor.h"

using namespace juce;

static const Colour kBg (0xff15181d), kPanel (0xff1f242b), kAccent (0xff4fd1c5), kText (0xffe6edf3), kDim (0xff8b98a5);

// ------------------------------------------------------------------ ParamPanel
void ParamPanel::addSlider (const String& id, const String& label, const String& suffix)
{
    auto r = std::make_unique<Row>();
    r->label.setText (label, dontSendNotification);
    r->label.setColour (Label::textColourId, kText);
    addAndMakeVisible (r->label);
    auto sl = std::make_unique<Slider> (Slider::LinearHorizontal, Slider::TextBoxRight);
    sl->setTextBoxStyle (Slider::TextBoxRight, false, 70, 22);
    sl->setTextValueSuffix (suffix);
    sl->setColour (Slider::trackColourId, kAccent);
    r->sa = std::make_unique<SA> (apvts, id, *sl);
    r->comp = std::move (sl);
    addAndMakeVisible (*r->comp);
    rows.push_back (std::move (r));
}

void ParamPanel::addCombo (const String& id, const String& label)
{
    auto r = std::make_unique<Row>();
    r->label.setText (label, dontSendNotification);
    r->label.setColour (Label::textColourId, kText);
    addAndMakeVisible (r->label);
    auto cb = std::make_unique<ComboBox>();
    if (auto* p = dynamic_cast<AudioParameterChoice*> (apvts.getParameter (id)))
        cb->addItemList (p->choices, 1);
    r->ca = std::make_unique<CA> (apvts, id, *cb);
    r->comp = std::move (cb);
    addAndMakeVisible (*r->comp);
    rows.push_back (std::move (r));
}

void ParamPanel::addToggle (const String& id, const String& label)
{
    auto r = std::make_unique<Row>();
    r->label.setText (label, dontSendNotification);
    r->label.setColour (Label::textColourId, kText);
    addAndMakeVisible (r->label);
    auto tb = std::make_unique<ToggleButton> ("On");
    r->ba = std::make_unique<BA> (apvts, id, *tb);
    r->comp = std::move (tb);
    addAndMakeVisible (*r->comp);
    rows.push_back (std::move (r));
}

void ParamPanel::resized()
{
    const int n = (int) rows.size();
    if (n == 0) return;
    const int cols = n > 7 ? 2 : 1;
    const int perCol = (n + cols - 1) / cols;
    auto area = getLocalBounds().reduced (10, 8);
    const int colW = area.getWidth() / cols;
    const int rowH = jmin (34, area.getHeight() / perCol);
    for (int i = 0; i < n; ++i)
    {
        const int c = i / perCol, r = i % perCol;
        Rectangle<int> cell (area.getX() + c * colW, area.getY() + r * rowH, colW - 14, rowH);
        rows[(size_t) i]->label.setBounds (cell.removeFromLeft (colW * 40 / 100));
        rows[(size_t) i]->comp->setBounds (cell.reduced (0, 3));
    }
}

// ------------------------------------------------------------------ TriggersPanel
TriggersPanel::TriggersPanel (VocaProcessor& p) : proc (p), common (p.apvts)
{
    static const char* defNames[4] = { "Kick", "Snare", "Hi-hat", "Extra (clap / perc)" };
    for (int i = 0; i < 4; ++i)
    {
        auto& s = slots[i];
        s.enable.setButtonText ("");
        s.enAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "trigOn" + String (i + 1), s.enable);
        s.name.setText (String (i + 1) + ". " + defNames[i], dontSendNotification);
        s.name.setColour (Label::textColourId, kText);
        s.note.setSliderStyle (Slider::IncDecButtons);
        s.note.setTextBoxStyle (Slider::TextBoxLeft, false, 50, 22);
        s.noteAtt = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (p.apvts, "trigNote" + String (i + 1), s.note);
        s.state.setColour (Label::textColourId, kDim);
        s.learn.onClick = [this, i]
        {
            if (proc.engine.status.learnSlot.load() == i) proc.engine.requestLearn (-1);
            else                                           proc.engine.requestLearn (i);
        };
        s.clear.onClick = [this, i] { proc.engine.requestClear (i); };
        for (Component* c : std::initializer_list<Component*> { &s.enable, &s.name, &s.note, &s.learn, &s.clear, &s.state })
            addAndMakeVisible (c);
    }
    common.addSlider ("onset", "Hit sensitivity (lower = more sensitive)", " dB");
    common.addSlider ("refractory", "Retrigger lockout", " ms");
    common.addSlider ("hitLen", "Note length", " ms");
    addAndMakeVisible (common);

    hint.setText ("Learn: click Learn, then make the same sound 6 times (e.g. 'b', 'ts', 'k'). "
                  "Untrained Kick/Snare/Hi-hat use built-in low / mid / high detection. "
                  "Mode must be Triggers or Hybrid.", dontSendNotification);
    hint.setColour (Label::textColourId, kDim);
    hint.setJustificationType (Justification::topLeft);
    addAndMakeVisible (hint);
    startTimerHz (10);
}

void TriggersPanel::resized()
{
    auto area = getLocalBounds().reduced (10, 8);
    for (int i = 0; i < 4; ++i)
    {
        auto row = area.removeFromTop (34);
        auto& s = slots[i];
        s.enable.setBounds (row.removeFromLeft (30));
        s.name.setBounds (row.removeFromLeft (170));
        s.note.setBounds (row.removeFromLeft (110).reduced (0, 4));
        row.removeFromLeft (10);
        s.learn.setBounds (row.removeFromLeft (110).reduced (0, 3));
        row.removeFromLeft (6);
        s.clear.setBounds (row.removeFromLeft (70).reduced (0, 3));
        row.removeFromLeft (10);
        s.state.setBounds (row);
    }
    area.removeFromTop (6);
    hint.setBounds (area.removeFromBottom (52));
    common.setBounds (area);
}

void TriggersPanel::paint (Graphics&) {}

void TriggersPanel::timerCallback()
{
    const int learning = proc.engine.status.learnSlot.load();
    const int count = proc.engine.status.learnCount.load();
    for (int i = 0; i < 4; ++i)
    {
        auto& s = slots[i];
        if (learning == i)
        {
            s.learn.setButtonText ("Listening " + String (count) + "/" + String (voca::Engine::kLearnHits) + " (cancel)");
            s.state.setText ("make your sound now...", dontSendNotification);
        }
        else
        {
            s.learn.setButtonText ("Learn");
            const bool tr = proc.engine.status.trained[i].load();
            s.state.setText (tr ? "trained  (" + String (voca::midiNoteName ((int) s.note.getValue()).c_str()) + ")"
                                : (i < 3 ? "default detection" : "not trained"),
                             dontSendNotification);
        }
    }
}

// ------------------------------------------------------------------ LevelMeter
void LevelMeter::paint (Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (kPanel);
    g.fillRoundedRectangle (b, 4.f);
    auto pos = [&] (float db) { return b.getX() + b.getWidth() * jlimit (0.f, 1.f, (db + 70.f) / 70.f); };
    g.setColour (level > gate ? kAccent : kDim);
    g.fillRoundedRectangle (b.withRight (pos (level)).reduced (1.f), 3.f);
    g.setColour (Colours::orange);
    const float gx = pos (gate);
    g.drawLine (gx, b.getY(), gx, b.getBottom(), 2.f);
}

// ------------------------------------------------------------------ VocaEditor
VocaEditor::VocaEditor (VocaProcessor& p)
    : AudioProcessorEditor (&p), proc (p),
      inputPanel (p.apvts), pitchPanel (p.apvts), chordPanel (p.apvts), exprPanel (p.apvts), outPanel (p.apvts),
      triggersPanel (p)
{
    setSize (780, 560);

    title.setText ("VocaMIDI", dontSendNotification);
    title.setFont (Font (FontOptions (24.f, Font::bold)));
    title.setColour (Label::textColourId, kAccent);
    addAndMakeVisible (title);

    noteLabel.setFont (Font (FontOptions (34.f, Font::bold)));
    noteLabel.setColour (Label::textColourId, kText);
    noteLabel.setJustificationType (Justification::centred);
    hzLabel.setColour (Label::textColourId, kDim);
    hzLabel.setJustificationType (Justification::centred);
    drumLabel.setFont (Font (FontOptions (20.f, Font::bold)));
    drumLabel.setJustificationType (Justification::centred);
    for (auto* l : { &noteLabel, &hzLabel, &drumLabel }) addAndMakeVisible (l);
    addAndMakeVisible (meter);

    if (auto* mp = dynamic_cast<AudioParameterChoice*> (p.apvts.getParameter ("mode")))
        modeBox.addItemList (mp->choices, 1);
    modeAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "mode", modeBox);
    addAndMakeVisible (modeBox);

    panic.onClick = [this] { proc.engine.requestPanic(); };
    addAndMakeVisible (panic);

    inputPanel.addSlider ("inGain", "Input gain", " dB");
    inputPanel.addSlider ("gate", "Gate threshold (orange line)", " dB");
    inputPanel.addToggle ("monitor", "Monitor (pass mic audio through)");

    pitchPanel.addCombo ("scale", "Scale");
    pitchPanel.addCombo ("root", "Key / root");
    pitchPanel.addSlider ("transpose", "Transpose", " st");
    pitchPanel.addSlider ("octave", "Octave");
    pitchPanel.addSlider ("response", "Note response (lower = faster)", " ms");
    pitchPanel.addSlider ("release", "Note release", " ms");
    pitchPanel.addToggle ("legato", "Legato (for mono synths)");
    pitchPanel.addToggle ("bend", "Send pitch bend");
    pitchPanel.addSlider ("bendRange", "Bend range (set synth to match)", " st");

    chordPanel.addCombo ("chord", "Chord mode");
    chordPanel.addSlider ("inversion", "Inversion");
    chordPanel.addSlider ("strum", "Strum", " ms");
    chordPanel.addToggle ("chordBass", "Add bass note");

    exprPanel.addToggle ("ccLoud", "Loudness -> CC");
    exprPanel.addSlider ("ccLoudNum", "Loudness CC number");
    exprPanel.addToggle ("ccBright", "Brightness -> CC");
    exprPanel.addSlider ("ccBrightNum", "Brightness CC number");

    outPanel.addCombo ("velMode", "Velocity mode");
    outPanel.addSlider ("velFixed", "Fixed velocity");
    outPanel.addSlider ("velSens", "Velocity sensitivity");
    outPanel.addSlider ("pitchCh", "Notes MIDI channel");
    outPanel.addSlider ("drumCh", "Drums MIDI channel");

    tabs.setTabBarDepth (32);
    tabs.addTab ("Input", kPanel, &inputPanel, false);
    tabs.addTab ("Pitch", kPanel, &pitchPanel, false);
    tabs.addTab ("Chords", kPanel, &chordPanel, false);
    tabs.addTab ("Triggers", kPanel, &triggersPanel, false);
    tabs.addTab ("Expression", kPanel, &exprPanel, false);
    tabs.addTab ("Output", kPanel, &outPanel, false);
    tabs.setCurrentTabIndex (1);
    addAndMakeVisible (tabs);

    startTimerHz (30);
}

void VocaEditor::paint (Graphics& g) { g.fillAll (kBg); }

void VocaEditor::resized()
{
    auto area = getLocalBounds().reduced (12);
    auto head = area.removeFromTop (92);
    auto left = head.removeFromLeft (200);
    title.setBounds (left.removeFromTop (36));
    modeBox.setBounds (left.removeFromTop (28).reduced (0, 2));
    panic.setBounds (left.removeFromTop (26).removeFromLeft (80));
    auto mid = head.removeFromLeft (300);
    noteLabel.setBounds (mid.removeFromTop (44));
    hzLabel.setBounds (mid.removeFromTop (20));
    meter.setBounds (mid.reduced (0, 4));
    head.removeFromLeft (10);
    drumLabel.setBounds (head);
    area.removeFromTop (6);
    tabs.setBounds (area);
}

void VocaEditor::timerCallback()
{
    const auto& st = proc.engine.status;
    const int note = st.currentNote.load();
    noteLabel.setText (note >= 0 ? String (voca::midiNoteName (note).c_str()) : String ("-"), dontSendNotification);
    const float hz = st.pitchHz.load();
    hzLabel.setText (hz > 0.f ? String (hz, 1) + " Hz" : String ("no pitch"), dontSendNotification);
    meter.setLevel (st.levelDb.load(), *proc.apvts.getRawParameterValue ("gate"));

    const int dc = st.drumCounter.load();
    if (dc != lastDrumCounter)
    {
        lastDrumCounter = dc;
        drumFlash = 8;
        static const char* names[4] = { "HIT 1", "HIT 2", "HIT 3", "HIT 4" };
        const int slot = st.lastDrumSlot.load();
        drumLabel.setText (slot >= 0 ? names[slot] : "", dontSendNotification);
    }
    drumLabel.setColour (Label::textColourId, drumFlash > 0 ? kAccent : kBg);
    if (drumFlash > 0) --drumFlash;
}
