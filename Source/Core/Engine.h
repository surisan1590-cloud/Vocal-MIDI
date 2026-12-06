#pragma once
// VocaMIDI core engine: mono audio in -> MIDI events out.
// Pure C++17, no JUCE dependency (so it can be unit-tested stand-alone).
#include "FFT.h"
#include "PitchDetector.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

namespace voca
{
// ---------------------------------------------------------------- tables
inline const std::vector<const char*> kScaleNames = {
    "Chromatic (all notes)", "Major", "Natural Minor", "Harmonic Minor", "Melodic Minor",
    "Pentatonic Major (Mohanam)", "Pentatonic Minor", "Blues", "Dorian (Kharaharapriya)",
    "Phrygian (Hanumatodi)", "Lydian (Kalyani)", "Mixolydian (Harikambhoji)", "Locrian",
    "Whole Tone", "Double Harmonic (Mayamalavagowla)", "Hindolam", "Hamsadhwani" };

inline const std::vector<std::vector<int>> kScaleIntervals = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 },
    { 0, 2, 3, 5, 7, 8, 11 }, { 0, 2, 3, 5, 7, 9, 11 }, { 0, 2, 4, 7, 9 }, { 0, 3, 5, 7, 10 },
    { 0, 3, 5, 6, 7, 10 }, { 0, 2, 3, 5, 7, 9, 10 }, { 0, 1, 3, 5, 7, 8, 10 },
    { 0, 2, 4, 6, 7, 9, 11 }, { 0, 2, 4, 5, 7, 9, 10 }, { 0, 1, 3, 5, 6, 8, 10 },
    { 0, 2, 4, 6, 8, 10 }, { 0, 1, 4, 5, 7, 8, 11 }, { 0, 3, 5, 8, 10 }, { 0, 2, 4, 7, 11 } };

inline const std::vector<const char*> kChordNames = {
    "Off", "Diatonic Triad", "Diatonic 7th", "Major", "Minor", "Power (5th)", "Sus2", "Sus4",
    "Dominant 7th", "Minor 7th", "Major 7th" };

inline const std::vector<const char*> kNoteNames = { "C", "C#", "D", "D#", "E", "F",
                                                      "F#", "G", "G#", "A", "A#", "B" };

inline std::string midiNoteName (int n)
{
    return std::string (kNoteNames[(size_t) ((n % 12 + 12) % 12)]) + std::to_string (n / 12 - 1);
}

// ---------------------------------------------------------------- types
struct MidiEvent
{
    enum Type : uint8_t { NoteOn, NoteOff, PitchBend, CC, AllNotesOff };
    Type type = NoteOn;
    uint8_t channel = 0;      // 0-based
    int a = 0;                // note / cc number / 14-bit bend value
    int b = 0;                // velocity / cc value
    int sampleOffset = 0;     // filled when flushed into a block
    int64_t time = 0;         // absolute sample time (internal)
};

struct Settings
{
    int   mode = 2;                 // 0 Pitch, 1 Drums, 2 Hybrid
    float gateDb = -45.f;
    int   scale = 0, root = 0, transpose = 0, octave = 0;
    bool  bend = false;
    int   bendRange = 2;
    bool  legato = false;
    float responseMs = 12.f, releaseMs = 30.f;
    int   chord = 0, inversion = 0;
    float strumMs = 0.f;
    bool  chordBass = false;
    float onsetDb = 8.f, refractoryMs = 80.f, hitLenMs = 50.f;
    int   trigNote[4] = { 36, 38, 42, 39 };
    bool  trigEnabled[4] = { true, true, true, false };
    bool  velFixed = false;
    int   velFixedValue = 100;
    float velSens = 1.f;
    bool  ccLoud = false;   int ccLoudNum = 11;
    bool  ccBright = false; int ccBrightNum = 74;
    int   pitchCh = 0, drumCh = 9;  // 0-based
};

struct DrumTemplate
{
    float f[4] = { 0, 0, 0, 0 };
    bool  trained = false;
};

// ---------------------------------------------------------------- engine
class Engine
{
public:
    static constexpr int kHop = 256;
    static constexpr int kFeat = 1024;
    static constexpr int kLearnHits = 6;

    // Read from the GUI thread
    struct Status
    {
        std::atomic<float> levelDb { -120.f };
        std::atomic<float> pitchHz { 0.f };
        std::atomic<int>   currentNote { -1 };
        std::atomic<int>   lastDrumSlot { -1 };
        std::atomic<int>   drumCounter { 0 };
        std::atomic<int>   learnSlot { -1 };
        std::atomic<int>   learnCount { 0 };
        std::atomic<bool>  trained[4] { false, false, false, false };
    } status;

    // ---- lifecycle
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        win = 1;
        while (win < (int) (2.3 * sr / 70.0)) win <<= 1;
        pd.prepare (sr, win, 70.0, 1100.0);
        fft.init (kFeat);
        fbuf.assign ((size_t) kFeat, FFT::cd (0, 0));
        hann.resize ((size_t) kFeat);
        for (int i = 0; i < kFeat; ++i)
            hann[(size_t) i] = 0.5 * (1.0 - std::cos (2.0 * M_PI * i / (kFeat - 1)));
        ring.assign ((size_t) win, 0.f);
        wbuf.assign ((size_t) win, 0.f);
        pend.clear();
        pend.reserve (512);
        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.f);
        wr = 0; hopCount = 0; sampleCounter = 0;
        pend.clear();
        gateOpen = false; histN = 0; curNote = -1; activeNotes.clear();
        cand = -1; candCount = 0; unvoiced = 0;
        prevDb = -120.0; pendingHops = 0; cooldown = 0;
        lastLoudCC = -1; lastBrightCC = -1; lastBend = 8192;
        learning = -1; learnFeatures.clear();
        status.currentNote = -1; status.learnSlot = -1; status.learnCount = 0;
    }

    void setSettings (const Settings& s) { st = s; }

    // ---- requests from the GUI / message thread
    void requestLearn (int slot) { learnRequest = slot; }
    void requestClear (int slot) { clearRequest |= (1 << slot); }
    void requestPanic() { panicRequest = true; }

    std::array<DrumTemplate, 4> getTemplates()
    {
        std::lock_guard<std::mutex> l (mtx);
        return snapshot;
    }
    void setTemplates (const std::array<DrumTemplate, 4>& t)
    {
        std::lock_guard<std::mutex> l (mtx);
        snapshot = t;
        pendingTmpl = t;
        hasPending = true;
    }

    // ---- audio thread: append events for this block into `out`
    void process (const float* in, int n, std::vector<MidiEvent>& out)
    {
        applyPending();
        const int64_t blockStart = sampleCounter;
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) wr] = in[i];
            wr = (wr + 1) % win;
            if (++hopCount >= kHop)
            {
                hopCount = 0;
                analyse (blockStart + i);
            }
        }
        sampleCounter += n;
        flush (blockStart, sampleCounter, out);
    }

private:
    // ------------------------------------------------------------ helpers
    double hopMs() const { return 1000.0 * kHop / sr; }
    int msToSamples (double ms) const { return (int) (ms * sr / 1000.0); }

    void schedule (MidiEvent::Type type, int ch, int a, int b, int64_t t)
    {
        MidiEvent e;
        e.type = type; e.channel = (uint8_t) ch; e.a = a; e.b = b; e.time = t;
        pend.push_back (e);
    }

    void flush (int64_t blockStart, int64_t blockEnd, std::vector<MidiEvent>& out)
    {
        const size_t first = out.size();
        size_t w = 0;
        for (size_t i = 0; i < pend.size(); ++i)
        {
            MidiEvent e = pend[i];
            if (e.time < blockEnd)
            {
                e.sampleOffset = (int) std::max<int64_t> (0, e.time - blockStart);
                out.push_back (e);
            }
            else
                pend[w++] = e;
        }
        pend.resize (w);
        std::stable_sort (out.begin() + (long) first, out.end(),
                          [] (const MidiEvent& a, const MidiEvent& b) { return a.time < b.time; });
    }

    void applyPending()
    {
        if (hasPending.load() && mtx.try_lock())
        {
            tmpl = pendingTmpl;
            hasPending = false;
            mtx.unlock();
            for (int i = 0; i < 4; ++i) status.trained[i] = tmpl[(size_t) i].trained;
        }
        if (snapDirty.load() && mtx.try_lock())
        {
            snapshot = tmpl;
            snapDirty = false;
            mtx.unlock();
        }
    }

    void copyLast (float* dst, int count) const
    {
        int idx = ((wr - count) % win + win) % win;
        for (int i = 0; i < count; ++i)
        {
            dst[i] = ring[(size_t) idx];
            if (++idx >= win) idx = 0;
        }
    }

    int velocityFor (double db) const
    {
        if (st.velFixed) return std::clamp (st.velFixedValue, 1, 127);
        const double top = -8.0;
        double norm = (db - st.gateDb) / std::max (1.0, top - (double) st.gateDb);
        norm = std::clamp (norm, 0.0, 1.0);
        const double sens = std::clamp ((double) st.velSens, 0.2, 4.0);
        return std::clamp ((int) std::lround (20.0 + 107.0 * std::pow (norm, 1.0 / sens)), 1, 127);
    }

    // ------------------------------------------------------------ scales
    bool allowed (int midi) const
    {
        const auto& iv = kScaleIntervals[(size_t) std::clamp (st.scale, 0, (int) kScaleIntervals.size() - 1)];
        const int rel = ((midi - st.root) % 12 + 12) % 12;
        return std::find (iv.begin(), iv.end(), rel) != iv.end();
    }

    int snap (double m) const
    {
        int best = (int) std::lround (m);
        double bestD = 1e9;
        for (int c = best - 3; c <= best + 3; ++c)
            if (allowed (c) && std::abs (c - m) < bestD) { best = c; bestD = std::abs (c - m); }
        return best;
    }

    // ------------------------------------------------------------ chords
    std::vector<int> buildChord (int note) const
    {
        std::vector<int> out;
        auto addIv = [&] (std::initializer_list<int> iv) { for (int i : iv) out.push_back (note + i); };

        switch (st.chord)
        {
            case 1: case 2:
            {
                auto S = kScaleIntervals[(size_t) std::clamp (st.scale, 0, (int) kScaleIntervals.size() - 1)];
                if (S.size() < 7) S = kScaleIntervals[1];            // fall back to major for chord building
                const int n = (int) S.size();
                const int rel = ((note - st.root) % 12 + 12) % 12;
                int idx = 0, bestD = 99;
                for (int k = 0; k < n; ++k)
                {
                    const int dd = std::min (std::abs (S[(size_t) k] - rel), 12 - std::abs (S[(size_t) k] - rel));
                    if (dd < bestD) { bestD = dd; idx = k; }
                }
                const int count = st.chord == 1 ? 3 : 4;
                for (int j = 0; j < count; ++j)
                {
                    const int di = idx + 2 * j;
                    const int pitch = S[(size_t) (di % n)] + 12 * (di / n);
                    out.push_back (note + pitch - S[(size_t) idx]);
                }
                break;
            }
            case 3:  addIv ({ 0, 4, 7 }); break;
            case 4:  addIv ({ 0, 3, 7 }); break;
            case 5:  addIv ({ 0, 7, 12 }); break;
            case 6:  addIv ({ 0, 2, 7 }); break;
            case 7:  addIv ({ 0, 5, 7 }); break;
            case 8:  addIv ({ 0, 4, 7, 10 }); break;
            case 9:  addIv ({ 0, 3, 7, 10 }); break;
            case 10: addIv ({ 0, 4, 7, 11 }); break;
            default: out.push_back (note); break;
        }
        for (int i = 0; i < st.inversion && ! out.empty(); ++i)
        {
            const int low = *std::min_element (out.begin(), out.end());
            out.erase (std::find (out.begin(), out.end(), low));
            out.push_back (low + 12);
        }
        if (st.chordBass && st.chord != 0)
            out.insert (out.begin(), *std::min_element (out.begin(), out.end()) - 12);

        out.erase (std::remove_if (out.begin(), out.end(), [] (int v) { return v < 0 || v > 127; }), out.end());
        if (out.empty()) out.push_back (std::clamp (note, 0, 127));
        return out;
    }

    void startNotes (const std::vector<int>& notes, int vel, int64_t t)
    {
        const int strum = msToSamples (st.strumMs);
        for (size_t k = 0; k < notes.size(); ++k)
            schedule (MidiEvent::NoteOn, st.pitchCh, notes[k], vel, t + (int64_t) k * strum);
    }

    void stopNotes (const std::vector<int>& notes, int64_t t)
    {
        for (int n : notes) schedule (MidiEvent::NoteOff, st.pitchCh, n, 0, t);
    }

    void stopCurrent (int64_t t)
    {
        if (curNote >= 0)
        {
            stopNotes (activeNotes, t);
            if (st.bend && lastBend != 8192) { schedule (MidiEvent::PitchBend, st.pitchCh, 8192, 0, t); lastBend = 8192; }
        }
        activeNotes.clear();
        curNote = -1;
        status.currentNote = -1;
    }

    // ------------------------------------------------------------ main step
    void analyse (int64_t t)
    {
        if (panicRequest.exchange (false))
        {
            stopNotes (activeNotes, t);
            activeNotes.clear(); curNote = -1;
            for (int ch : { st.pitchCh, st.drumCh })
                schedule (MidiEvent::AllNotesOff, ch, 123, 0, t);
            status.currentNote = -1;
        }
        handleLearnRequests();

        copyLast (wbuf.data(), win);
        const int L = 512;
        double e = 0.0;
        for (int i = win - L; i < win; ++i) e += (double) wbuf[(size_t) i] * wbuf[(size_t) i];
        const double db = 10.0 * std::log10 (e / L + 1e-18);
        status.levelDb = (float) db;

        if (gateOpen && db < st.gateDb - 4.0) gateOpen = false;
        else if (! gateOpen && db > st.gateDb) gateOpen = true;

        const bool wantPitch = st.mode != 1;
        const bool wantDrums = st.mode != 0 || learning >= 0;

        float f = 0.f;
        if (gateOpen && (wantPitch || (wantDrums && st.mode == 2)))
            f = pd.detect (wbuf.data(), win);
        status.pitchHz = f;

        if (wantPitch) pitchStep (f, db, t);
        else if (curNote >= 0) stopCurrent (t);
        if (wantDrums) drumStep (db, f, t);

        expressionStep (db, t);
        prevDb = db;
    }

    // ------------------------------------------------------------ pitch
    void pitchStep (float f, double db, int64_t t)
    {
        const int onHops = std::max (2, (int) std::lround (st.responseMs / hopMs()));
        const int changeHops = onHops + 1;
        const int releaseHops = std::max (2, (int) std::lround (st.releaseMs / hopMs()));

        if (f <= 0.f || ! gateOpen)
        {
            ++unvoiced; histN = 0; cand = -1; candCount = 0;
            if (unvoiced >= releaseHops && curNote >= 0) stopCurrent (t);
            return;
        }
        unvoiced = 0;

        const double m = 69.0 + 12.0 * std::log2 ((double) f / 440.0) + st.transpose + 12.0 * st.octave;
        if (histN < 3) hist[histN++] = m;
        else { hist[0] = hist[1]; hist[1] = hist[2]; hist[2] = m; }
        double tmp[3] = { hist[0], hist[1], hist[2] };
        std::sort (tmp, tmp + std::min (histN, 3));
        const double med = tmp[histN / 2];
        const int c = std::clamp (snap (med), 0, 127);

        if (curNote < 0)
        {
            if (c == cand) ++candCount; else { cand = c; candCount = 1; }
            if (candCount >= onHops)
            {
                curNote = c;
                activeNotes = buildChord (c);
                startNotes (activeNotes, velocityFor (db), t);
                status.currentNote = c;
                cand = -1; candCount = 0;
            }
        }
        else
        {
            if (c != curNote && std::abs (med - curNote) > 0.75)
            {
                if (c == cand) ++candCount; else { cand = c; candCount = 1; }
                if (candCount >= changeHops)
                {
                    auto oldNotes = activeNotes;
                    auto newNotes = buildChord (c);
                    if (st.legato) { startNotes (newNotes, velocityFor (db), t); stopNotes (oldNotes, t); }
                    else           { stopNotes (oldNotes, t); startNotes (newNotes, velocityFor (db), t); }
                    activeNotes = newNotes; curNote = c;
                    status.currentNote = c;
                    cand = -1; candCount = 0;
                }
            }
            else { cand = -1; candCount = 0; }

            if (st.bend)
            {
                const double semis = std::clamp (med - curNote, -(double) st.bendRange, (double) st.bendRange);
                const int val = std::clamp ((int) std::lround (8192.0 + semis / st.bendRange * 8191.0), 0, 16383);
                if (std::abs (val - lastBend) >= 16)
                {
                    schedule (MidiEvent::PitchBend, st.pitchCh, val, 0, t);
                    lastBend = val;
                }
            }
        }
    }

    // ------------------------------------------------------------ drums
    struct Feat { float f[4]; float peakDb; };

    Feat computeFeatures() const
    {
        Feat r {};
        const float* x = wbuf.data() + (win - kFeat);
        double peak = 1e-9;
        int zc = 0;
        for (int i = 0; i < kFeat; ++i)
        {
            peak = std::max (peak, (double) std::abs (x[i]));
            if (i > 0 && ((x[i] >= 0.f) != (x[i - 1] >= 0.f))) ++zc;
        }
        auto* buf = fbuf.data();
        for (int i = 0; i < kFeat; ++i) buf[i] = FFT::cd (x[i] * hann[(size_t) i], 0.0);
        fft.transform (buf, false);

        double sum = 1e-12, wsum = 0, low = 0, high = 0;
        const double binHz = sr / kFeat;
        for (int k = 1; k < kFeat / 2; ++k)
        {
            const double p = std::norm (buf[k]), fr = k * binHz;
            sum += p; wsum += fr * p;
            if (fr < 400.0) low += p;
            if (fr > 4000.0) high += p;
        }
        const double centroid = std::max (20.0, wsum / sum);
        r.f[0] = (float) std::log2 (centroid / 1000.0);
        r.f[1] = (float) (low / sum);
        r.f[2] = (float) (high / sum);
        r.f[3] = (float) zc / (float) (kFeat - 1);
        r.peakDb = (float) (20.0 * std::log10 (peak));
        return r;
    }

    double distance (int slot, const Feat& x) const
    {
        static const double scale[4] = { 1.0, 0.3, 0.3, 0.15 };
        const auto& T = tmpl[(size_t) slot];
        if (T.trained)
        {
            double s = 0;
            for (int d = 0; d < 4; ++d) { const double q = (x.f[d] - T.f[d]) / scale[d]; s += q * q; }
            return std::sqrt (s / 4.0);
        }
        static const double defaults[3] = { -1.737, 1.0, 3.0 };   // ~300 Hz, ~2 kHz, ~8 kHz centroids
        if (slot < 3) return std::abs (x.f[0] - defaults[slot]);
        return 1e9;
    }

    void drumStep (double db, float f, int64_t t)
    {
        if (cooldown > 0) --cooldown;

        if (pendingHops > 0)
        {
            if (--pendingHops == 0)
            {
                bool voiced = f > 0.f;
                if (st.mode == 2 && learning < 0 && ! voiced)
                {
                    const float f2 = pd.detect (wbuf.data() + (win - kFeat), kFeat, nullptr, 100.0);
                    voiced = f2 > 0.f;
                }
                if (st.mode == 2 && learning < 0 && voiced) return;   // sung note, not a hit

                const Feat ft = computeFeatures();
                cooldown = std::max (2, (int) std::lround (st.refractoryMs / hopMs()));

                if (learning >= 0)
                {
                    learnFeatures.push_back (ft);
                    status.learnCount = (int) learnFeatures.size();
                    if ((int) learnFeatures.size() >= kLearnHits) finishLearning();
                    return;
                }

                int best = -1; double bd = 1e9;
                for (int s = 0; s < 4; ++s)
                {
                    if (! st.trigEnabled[s]) continue;
                    const double d = distance (s, ft);
                    if (d < bd) { bd = d; best = s; }
                }
                if (best >= 0)
                {
                    const int vel = velocityFor (ft.peakDb);
                    schedule (MidiEvent::NoteOn, st.drumCh, st.trigNote[best], vel, t);
                    schedule (MidiEvent::NoteOff, st.drumCh, st.trigNote[best], 0, t + msToSamples (st.hitLenMs));
                    status.lastDrumSlot = best;
                    status.drumCounter++;
                }
            }
        }
        else if (cooldown == 0 && db > st.gateDb && db - prevDb > st.onsetDb)
            pendingHops = 3;
    }

    void handleLearnRequests()
    {
        const int req = learnRequest.exchange (-2);
        if (req != -2)
        {
            if (req >= 0 && req < 4)
            {
                learning = req;
                learnFeatures.clear();
                status.learnSlot = req;
                status.learnCount = 0;
                pendingHops = 0;
            }
            else   // -1 = cancel
            {
                learning = -1; learnFeatures.clear();
                status.learnSlot = -1; status.learnCount = 0;
            }
        }
        const int mask = clearRequest.exchange (0);
        if (mask)
            for (int i = 0; i < 4; ++i)
                if (mask & (1 << i))
                {
                    tmpl[(size_t) i] = DrumTemplate();
                    status.trained[i] = false;
                    snapDirty = true;
                }
    }

    void finishLearning()
    {
        DrumTemplate T;
        for (auto& ft : learnFeatures)
            for (int d = 0; d < 4; ++d) T.f[d] += ft.f[d] / (float) learnFeatures.size();
        T.trained = true;
        tmpl[(size_t) learning] = T;
        status.trained[learning] = true;
        snapDirty = true;
        learning = -1;
        learnFeatures.clear();
        status.learnSlot = -1;
        status.learnCount = 0;
    }

    // ------------------------------------------------------------ CC
    void expressionStep (double db, int64_t t)
    {
        if (st.ccLoud)
        {
            int v = gateOpen ? (int) std::lround (std::clamp ((db - st.gateDb) / (-10.0 - st.gateDb), 0.0, 1.0) * 127.0) : 0;
            if (v != lastLoudCC) { schedule (MidiEvent::CC, st.pitchCh, st.ccLoudNum, v, t); lastLoudCC = v; }
        }
        if (st.ccBright)
        {
            int v = lastBrightCC < 0 ? 0 : lastBrightCC;
            if (gateOpen)
            {
                const Feat ft = computeFeatures();
                const double oct = std::clamp ((double) ft.f[0] + std::log2 (1000.0 / 200.0), 0.0, 5.0);
                v = (int) std::lround (oct / 5.0 * 127.0);   // 200 Hz .. ~6.4 kHz
            }
            if (v != lastBrightCC) { schedule (MidiEvent::CC, st.pitchCh, st.ccBrightNum, v, t); lastBrightCC = v; }
        }
    }

    // ------------------------------------------------------------ state
    Settings st;
    double sr = 44100.0;
    int win = 2048;
    PitchDetector pd;
    FFT fft;
    mutable std::vector<FFT::cd> fbuf;
    std::vector<double> hann;
    std::vector<float> ring, wbuf;
    int wr = 0, hopCount = 0;
    int64_t sampleCounter = 0;
    std::vector<MidiEvent> pend;

    bool gateOpen = false;
    double hist[3] = { 0, 0, 0 };
    int histN = 0;
    int curNote = -1;
    std::vector<int> activeNotes;
    int cand = -1, candCount = 0, unvoiced = 0;
    int lastBend = 8192, lastLoudCC = -1, lastBrightCC = -1;

    double prevDb = -120.0;
    int pendingHops = 0, cooldown = 0;

    std::array<DrumTemplate, 4> tmpl {};
    int learning = -1;
    std::vector<Feat> learnFeatures;

    std::atomic<int> learnRequest { -2 };
    std::atomic<int> clearRequest { 0 };
    std::atomic<bool> panicRequest { false };

    std::mutex mtx;
    std::array<DrumTemplate, 4> snapshot {}, pendingTmpl {};
    std::atomic<bool> hasPending { false }, snapDirty { false };
};

} // namespace voca
