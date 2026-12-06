// Stand-alone tests for the VocaMIDI core engine (no JUCE needed).
//   g++ -std=c++17 -O2 -Wall -Wextra -I Source/Core tests/core_test.cpp -o core_test && ./core_test
#include "Engine.h"
#include <cstdio>
#include <random>

using namespace voca;
static const double SR = 48000.0;
static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("  FAIL: %s\n", msg); ++failures; } else std::printf("  ok:   %s\n", msg); } while (0)

struct Ev { MidiEvent e; int64_t t; };

static std::vector<float> tone (double f, double dur, double amp = 0.2)
{
    std::vector<float> v ((size_t) (SR * dur));
    for (size_t i = 0; i < v.size(); ++i)
    {
        double t = i / SR, s = 0;
        for (int k = 1; k <= 3; ++k) s += std::sin (2 * voca::kPi * f * k * t) / k;
        v[i] = (float) (amp * s);
    }
    return v;
}
static std::vector<float> sil (double d) { return std::vector<float> ((size_t) (SR * d), 0.f); }
static std::vector<float> burst (double lo, double hi, std::mt19937& rng, double amp = 0.6)
{
    const int n = (int) (SR * 0.08);
    FFT fft; int N = 1; while (N < n) N <<= 1; fft.init (N);
    std::vector<FFT::cd> a ((size_t) N);
    std::normal_distribution<double> nd;
    for (auto& v : a) v = nd (rng);
    fft.transform (a.data(), false);
    for (int k = 0; k < N; ++k)
    {
        double fr = (k <= N / 2 ? k : N - k) * SR / N;
        if (fr < lo || fr > hi) a[(size_t) k] = 0;
    }
    fft.transform (a.data(), true);
    double mx = 1e-9;
    for (int i = 0; i < n; ++i) mx = std::max (mx, std::abs (a[(size_t) i].real()));
    std::vector<float> out ((size_t) n);
    const int ramp = (int) (SR * 0.002);
    for (int i = 0; i < n; ++i)
    {
        double env = std::exp (-6.0 * i / n);
        if (i < ramp) env *= (double) i / ramp;
        out[(size_t) i] = (float) (amp * a[(size_t) i].real() / mx * env);
    }
    return out;
}
static void cat (std::vector<float>& dst, const std::vector<float>& s) { dst.insert (dst.end(), s.begin(), s.end()); }

static std::vector<Ev> run (Engine& eng, const std::vector<float>& sig, int block = 480)
{
    std::vector<Ev> all; std::vector<MidiEvent> out;
    int64_t pos = 0;
    for (size_t i = 0; i < sig.size(); i += (size_t) block)
    {
        int n = (int) std::min<size_t> ((size_t) block, sig.size() - i);
        out.clear();
        eng.process (sig.data() + i, n, out);
        for (auto& e : out) all.push_back ({ e, pos + e.sampleOffset });
        pos += n;
    }
    return all;
}
static std::vector<int> noteOns (const std::vector<Ev>& v, int ch)
{
    std::vector<int> r;
    for (auto& x : v) if (x.e.type == MidiEvent::NoteOn && x.e.channel == ch) r.push_back (x.e.a);
    return r;
}
static int countOff (const std::vector<Ev>& v, int ch)
{
    int c = 0; for (auto& x : v) if (x.e.type == MidiEvent::NoteOff && x.e.channel == ch) ++c; return c;
}
static std::string str (const std::vector<int>& v) { std::string s; for (int i : v) s += std::to_string (i) + " "; return s; }

int main()
{
    std::mt19937 rng (7);

    std::printf("[1] pitch tracking A3 -> C4 -> E4 (block size 480, not a multiple of hop)\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 2; e.setSettings (s);
        std::vector<float> sig = sil (0.3);
        cat (sig, tone (220.0, 0.5)); cat (sig, sil (0.3));
        cat (sig, tone (261.63, 0.5)); cat (sig, tone (329.63, 0.5)); cat (sig, sil (0.4));
        auto ev = run (e, sig);
        auto on = noteOns (ev, 0);
        std::printf("      notes: %s\n", str (on).c_str());
        CHECK (on == std::vector<int> ({ 57, 60, 64 }), "notes are 57, 60, 64");
        CHECK (countOff (ev, 0) == 3, "every note released");
        CHECK (noteOns (ev, 9).empty(), "no false drum triggers on sung notes");
    }

    std::printf("[2] scale lock (C major): 255 Hz (~B3 -40c) stays in key; 277 Hz (C#4) snaps\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 0; s.scale = 1; s.root = 0; e.setSettings (s);
        std::vector<float> sig = sil (0.2); cat (sig, tone (255.0, 0.5)); cat (sig, sil (0.3));
        cat (sig, tone (277.18, 0.5)); cat (sig, sil (0.3));
        auto on = noteOns (run (e, sig), 0);
        std::printf("      notes: %s\n", str (on).c_str());
        bool inKey = true;
        for (int n : on) { int pc = n % 12; if (pc==1||pc==3||pc==6||pc==8||pc==10) inKey = false; }
        CHECK (on.size() == 2 && inKey, "both notes are in C major");
    }

    std::printf("[3] diatonic chords (C major): C4 -> C E G, D4 -> D F A\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 0; s.scale = 1; s.chord = 1; e.setSettings (s);
        std::vector<float> sig = sil (0.2); cat (sig, tone (261.63, 0.5)); cat (sig, sil (0.3));
        cat (sig, tone (293.66, 0.5)); cat (sig, sil (0.3));
        auto on = noteOns (run (e, sig), 0);
        std::printf("      notes: %s\n", str (on).c_str());
        CHECK (on == std::vector<int> ({ 60, 64, 67, 62, 65, 69 }), "chords 60 64 67 and 62 65 69");
    }

    std::printf("[4] chord strum 40 ms spreads the notes in time\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 0; s.scale = 1; s.chord = 3; s.strumMs = 40; e.setSettings (s);
        std::vector<float> sig = sil (0.2); cat (sig, tone (261.63, 0.5)); cat (sig, sil (0.3));
        auto ev = run (e, sig);
        std::vector<int64_t> t; for (auto& x : ev) if (x.e.type == MidiEvent::NoteOn) t.push_back (x.t);
        CHECK (t.size() == 3 && t[1] - t[0] == 1920 && t[2] - t[1] == 1920, "note-ons are 40 ms (1920 samples) apart");
    }

    std::printf("[5] pitch bend: 224.5 Hz is ~+35 cents above A3\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 0; s.bend = true; s.bendRange = 2; e.setSettings (s);
        std::vector<float> sig = sil (0.2); cat (sig, tone (224.5, 0.6)); cat (sig, sil (0.3));
        auto ev = run (e, sig);
        int bendVal = 8192;
        for (auto& x : ev) if (x.e.type == MidiEvent::PitchBend && x.e.a != 8192) bendVal = x.e.a;
        std::printf("      last bend value: %d (expected ~9634)\n", bendVal);
        CHECK (std::abs (bendVal - 9634) < 400, "bend value matches detuning");
    }

    std::printf("[6] default drum classification: low -> kick(36), mid -> snare(38), high -> hat(42)\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 1; e.setSettings (s);
        std::vector<float> sig = sil (0.2);
        cat (sig, burst (40, 400, rng)); cat (sig, sil (0.3));
        cat (sig, burst (800, 3000, rng)); cat (sig, sil (0.3));
        cat (sig, burst (6000, 15000, rng)); cat (sig, sil (0.3));
        auto on = noteOns (run (e, sig), 9);
        std::printf("      drums: %s\n", str (on).c_str());
        CHECK (on == std::vector<int> ({ 36, 38, 42 }), "36, 38, 42");
    }

    std::printf("[7] learning: teach slot 1 a 'clap' (1.5-2.5 kHz), then it is recognised\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 1; s.trigEnabled[3] = true; e.setSettings (s);
        e.requestLearn (3);
        std::vector<float> sig = sil (0.2);
        for (int i = 0; i < 6; ++i) { cat (sig, burst (1500, 2500, rng)); cat (sig, sil (0.25)); }
        auto ev = run (e, sig);
        CHECK (noteOns (ev, 9).empty(), "no MIDI output while learning");
        CHECK (e.status.trained[3].load(), "slot 4 is now trained");
        std::vector<float> sig2 = sil (0.2);
        cat (sig2, burst (1500, 2500, rng)); cat (sig2, sil (0.3));
        cat (sig2, burst (6000, 15000, rng)); cat (sig2, sil (0.3));
        auto on = noteOns (run (e, sig2), 9);
        std::printf("      drums: %s\n", str (on).c_str());
        CHECK (on.size() == 2 && on[0] == 39 && on[1] == 42, "clap -> 39, hat -> 42");
        auto saved = e.getTemplates();
        CHECK (saved[3].trained, "template available for saving");
    }

    std::printf("[8] CC loudness + panic\n");
    {
        Engine e; e.prepare (SR); Settings s; s.mode = 0; s.ccLoud = true; e.setSettings (s);
        std::vector<float> sig = sil (0.2); cat (sig, tone (220.0, 0.4, 0.3)); cat (sig, sil (0.3));
        auto ev = run (e, sig);
        int ccs = 0, mx = 0; for (auto& x : ev) if (x.e.type == MidiEvent::CC) { ++ccs; mx = std::max (mx, x.e.b); }
        CHECK (ccs > 3 && mx > 60, "CC11 follows loudness");
        e.requestPanic();
        auto ev2 = run (e, sil (0.1));
        bool any = false; for (auto& x : ev2) if (x.e.type == MidiEvent::AllNotesOff) any = true;
        CHECK (any, "panic sends All Notes Off");
    }

    std::printf("\n%s (%d failure%s)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
