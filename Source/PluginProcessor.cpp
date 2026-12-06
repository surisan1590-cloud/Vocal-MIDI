#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

static StringArray toStringArray (const std::vector<const char*>& v)
{
    StringArray a;
    for (auto* s : v) a.add (s);
    return a;
}

juce::AudioProcessorValueTreeState::ParameterLayout VocaProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout L;
    auto pid = [] (const char* id) { return ParameterID { id, 1 }; };
    auto choice = [&] (const char* id, const char* name, StringArray items, int def)
    { L.add (std::make_unique<AudioParameterChoice> (pid (id), name, items, def)); };
    auto flt = [&] (const char* id, const char* name, float lo, float hi, float step, float def)
    { L.add (std::make_unique<AudioParameterFloat> (pid (id), name, NormalisableRange<float> (lo, hi, step), def)); };
    auto integer = [&] (const char* id, const char* name, int lo, int hi, int def)
    { L.add (std::make_unique<AudioParameterInt> (pid (id), name, lo, hi, def)); };
    auto toggle = [&] (const char* id, const char* name, bool def)
    { L.add (std::make_unique<AudioParameterBool> (pid (id), name, def)); };

    // Main
    choice ("mode", "Mode", { "Pitch (notes)", "Triggers (drums)", "Hybrid (both)" }, 2);
    flt ("inGain", "Input Gain", -24.f, 36.f, 0.1f, 6.f);
    flt ("gate", "Gate Threshold", -70.f, -15.f, 0.5f, -45.f);
    toggle ("monitor", "Monitor Input", false);

    // Pitch
    choice ("scale", "Scale", toStringArray (voca::kScaleNames), 0);
    choice ("root", "Key", toStringArray (voca::kNoteNames), 0);
    integer ("transpose", "Transpose", -24, 24, 0);
    integer ("octave", "Octave", -3, 3, 0);
    flt ("response", "Note Response (ms)", 5.f, 80.f, 1.f, 12.f);
    flt ("release", "Note Release (ms)", 10.f, 250.f, 1.f, 30.f);
    toggle ("legato", "Legato", false);
    toggle ("bend", "Pitch Bend", false);
    integer ("bendRange", "Bend Range (semitones)", 1, 24, 2);

    // Chords
    choice ("chord", "Chord Mode", toStringArray (voca::kChordNames), 0);
    integer ("inversion", "Inversion", 0, 3, 0);
    flt ("strum", "Strum (ms)", 0.f, 150.f, 1.f, 0.f);
    toggle ("chordBass", "Add Bass Note", false);

    // Triggers
    flt ("onset", "Hit Sensitivity (dB jump)", 3.f, 24.f, 0.5f, 8.f);
    flt ("refractory", "Retrigger Lockout (ms)", 20.f, 400.f, 1.f, 80.f);
    flt ("hitLen", "Hit Length (ms)", 10.f, 300.f, 1.f, 50.f);
    const int defNotes[4] = { 36, 38, 42, 39 };
    for (int i = 0; i < 4; ++i)
    {
        const String noteId = "trigNote" + String (i + 1), onId = "trigOn" + String (i + 1);
        L.add (std::make_unique<AudioParameterInt> (ParameterID { noteId, 1 }, "Trigger " + String (i + 1) + " Note", 0, 127, defNotes[i]));
        L.add (std::make_unique<AudioParameterBool> (ParameterID { onId, 1 }, "Trigger " + String (i + 1) + " Enabled", i < 3));
    }

    // Expression
    toggle ("ccLoud", "Loudness to CC", false);
    integer ("ccLoudNum", "Loudness CC Number", 0, 127, 11);
    toggle ("ccBright", "Brightness to CC", false);
    integer ("ccBrightNum", "Brightness CC Number", 0, 127, 74);

    // Output
    choice ("velMode", "Velocity", { "Dynamic (follows loudness)", "Fixed" }, 0);
    integer ("velFixed", "Fixed Velocity", 1, 127, 100);
    flt ("velSens", "Velocity Sensitivity", 0.25f, 3.f, 0.05f, 1.f);
    integer ("pitchCh", "Notes MIDI Channel", 1, 16, 1);
    integer ("drumCh", "Drums MIDI Channel", 1, 16, 10);
    return L;
}

VocaProcessor::VocaProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", AudioChannelSet::stereo(), true)
                          .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "VOCA_STATE", createLayout())
{
}

bool VocaProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo()) return false;
    return l.getMainInputChannelSet() == out || l.getMainInputChannelSet().isDisabled();
}

void VocaProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate);
    monoBuf.assign ((size_t) std::max (samplesPerBlock, 8192), 0.f);
    events.clear();
    events.reserve (1024);
}

voca::Settings VocaProcessor::readSettings() const
{
    auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    voca::Settings s;
    s.mode = (int) get ("mode");
    s.gateDb = get ("gate");
    s.scale = (int) get ("scale");
    s.root = (int) get ("root");
    s.transpose = (int) get ("transpose");
    s.octave = (int) get ("octave");
    s.responseMs = get ("response");
    s.releaseMs = get ("release");
    s.legato = get ("legato") > 0.5f;
    s.bend = get ("bend") > 0.5f;
    s.bendRange = (int) get ("bendRange");
    s.chord = (int) get ("chord");
    s.inversion = (int) get ("inversion");
    s.strumMs = get ("strum");
    s.chordBass = get ("chordBass") > 0.5f;
    s.onsetDb = get ("onset");
    s.refractoryMs = get ("refractory");
    s.hitLenMs = get ("hitLen");
    for (int i = 0; i < 4; ++i)
    {
        s.trigNote[i] = (int) get (("trigNote" + String (i + 1)).toRawUTF8());
        s.trigEnabled[i] = get (("trigOn" + String (i + 1)).toRawUTF8()) > 0.5f;
    }
    s.ccLoud = get ("ccLoud") > 0.5f;
    s.ccLoudNum = (int) get ("ccLoudNum");
    s.ccBright = get ("ccBright") > 0.5f;
    s.ccBrightNum = (int) get ("ccBrightNum");
    s.velFixed = (int) get ("velMode") == 1;
    s.velFixedValue = (int) get ("velFixed");
    s.velSens = get ("velSens");
    s.pitchCh = (int) get ("pitchCh") - 1;
    s.drumCh = (int) get ("drumCh") - 1;
    return s;
}

void VocaProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int nIn = getTotalNumInputChannels();
    if ((int) monoBuf.size() < n) monoBuf.resize ((size_t) n);

    const float gain = Decibels::decibelsToGain (apvts.getRawParameterValue ("inGain")->load());
    float* m = monoBuf.data();
    if (nIn <= 0)
        std::fill (m, m + n, 0.f);
    else
    {
        for (int i = 0; i < n; ++i) m[i] = 0.f;
        for (int ch = 0; ch < nIn; ++ch)
        {
            const float* in = buffer.getReadPointer (ch);
            for (int i = 0; i < n; ++i) m[i] += in[i];
        }
        const float k = gain / (float) nIn;
        for (int i = 0; i < n; ++i) m[i] *= k;
    }

    engine.setSettings (readSettings());
    events.clear();
    engine.process (m, n, events);

    midi.clear();
    for (const auto& e : events)
    {
        const int ch = e.channel + 1;
        const int pos = jlimit (0, n - 1, e.sampleOffset);
        switch (e.type)
        {
            case voca::MidiEvent::NoteOn:
                midi.addEvent (MidiMessage::noteOn (ch, e.a, (uint8) e.b), pos); break;
            case voca::MidiEvent::NoteOff:
                midi.addEvent (MidiMessage::noteOff (ch, e.a, (uint8) 0), pos); break;
            case voca::MidiEvent::PitchBend:
                midi.addEvent (MidiMessage::pitchWheel (ch, e.a), pos); break;
            case voca::MidiEvent::CC:
                midi.addEvent (MidiMessage::controllerEvent (ch, e.a, e.b), pos); break;
            case voca::MidiEvent::AllNotesOff:
                midi.addEvent (MidiMessage::allNotesOff (ch), pos); break;
        }
    }

    if (apvts.getRawParameterValue ("monitor")->load() < 0.5f)
        buffer.clear();
}

String VocaProcessor::templatesToString()
{
    String s;
    for (const auto& t : engine.getTemplates())
    {
        s << (t.trained ? "1" : "0");
        for (float v : t.f) s << " " << String (v, 6);
        s << ";";
    }
    return s;
}

void VocaProcessor::templatesFromString (const String& str)
{
    std::array<voca::DrumTemplate, 4> arr {};
    auto parts = StringArray::fromTokens (str, ";", "");
    for (int i = 0; i < 4 && i < parts.size(); ++i)
    {
        auto tok = StringArray::fromTokens (parts[i], " ", "");
        if (tok.size() >= 5)
        {
            arr[(size_t) i].trained = tok[0] == "1";
            for (int d = 0; d < 4; ++d) arr[(size_t) i].f[d] = tok[d + 1].getFloatValue();
        }
    }
    engine.setTemplates (arr);
}

void VocaProcessor::getStateInformation (MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("templates", templatesToString(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void VocaProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = ValueTree::fromXml (*xml);
            apvts.replaceState (tree);
            templatesFromString (tree.getProperty ("templates").toString());
        }
}

AudioProcessorEditor* VocaProcessor::createEditor() { return new VocaEditor (*this); }

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new VocaProcessor(); }
