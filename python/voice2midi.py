#!/usr/bin/env python3
"""
voice2midi.py - turn your voice into MIDI in real time (personal-use tool).

  * Sing / hum / whistle  -> MIDI notes (with velocity, optional pitch bend)
  * Beatbox (b / ts / k)  -> drum notes: kick, snare, hi-hat

SETUP
  pip install numpy sounddevice mido python-rtmidi

  macOS : a virtual MIDI port is created automatically (shows up in your DAW).
  Windows: install loopMIDI (free), create a port, then run with --port "loopMIDI Port".
  Linux : virtual port is created automatically (ALSA).

USAGE
  python voice2midi.py --list-devices
  python voice2midi.py                         # default mic, hybrid mode
  python voice2midi.py --mode pitch --scale minor --key A --bend
  python voice2midi.py --mode drums --debug    # --debug prints loudness/centroid to tune
  python voice2midi.py --selftest              # no mic or MIDI needed

TIPS
  * A dynamic mic close to your mouth works best. Raise --gate (e.g. -35) if it
    triggers on room noise, lower it (e.g. -55) if it misses quiet notes.
  * Drum sounds are told apart by brightness: low = kick, mid = snare,
    high = hi-hat. Use --debug and adjust --kick-max / --snare-max (Hz).
  * Use "b", "ts", "k", "tss" style sounds for drums; deep voiced "boom"
    sounds are treated as pitched notes in hybrid mode.
"""
import argparse
import sys
import time
from collections import deque

import numpy as np

NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
SCALES = {
    "chromatic": [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11],
    "major": [0, 2, 4, 5, 7, 9, 11],
    "minor": [0, 2, 3, 5, 7, 8, 10],
    "pentatonic": [0, 2, 4, 7, 9],
    "minor-pentatonic": [0, 3, 5, 7, 10],
    "blues": [0, 3, 5, 6, 7, 10],
    "dorian": [0, 2, 3, 5, 7, 9, 10],
}


def note_name(n):
    return f"{NOTE_NAMES[n % 12]}{n // 12 - 1}"


# --------------------------------------------------------------------------
# Pitch detection (YIN algorithm, FFT-accelerated)
# --------------------------------------------------------------------------
def yin(x, sr, fmin=70.0, fmax=1000.0, thresh=0.15):
    """Return (frequency_hz or None, confidence 0..1)."""
    x = x - np.mean(x)
    n = len(x)
    tau_max = min(int(sr / fmin), n // 2)
    tau_min = max(2, int(sr / fmax))
    W = n - tau_max
    if W < 16:
        return None, 0.0

    cs = np.concatenate(([0.0], np.cumsum(x * x)))
    taus = np.arange(tau_max + 1)
    e1 = cs[W]
    e2 = cs[W + taus] - cs[taus]
    size = 1 << int(np.ceil(np.log2(n + W)))
    f1 = np.fft.rfft(x[:W], size)
    f2 = np.fft.rfft(x, size)
    corr = np.fft.irfft(np.conj(f1) * f2, size)[: tau_max + 1]
    d = e1 + e2 - 2.0 * corr
    d[0] = 0.0

    cm = np.ones_like(d)
    csum = np.cumsum(d[1:])
    cm[1:] = d[1:] * taus[1:] / np.maximum(csum, 1e-12)

    t = tau_min
    found = False
    while t < tau_max:
        if cm[t] < thresh:
            while t + 1 < tau_max and cm[t + 1] < cm[t]:
                t += 1
            found = True
            break
        t += 1
    if not found:
        return None, 0.0

    tau = float(t)
    if 1 <= t < tau_max:
        a, b, c = cm[t - 1], cm[t], cm[t + 1]
        denom = a - 2 * b + c
        if denom != 0:
            tau = t + 0.5 * (a - c) / denom
    return sr / tau, float(1.0 - cm[t])


# --------------------------------------------------------------------------
# Engine: audio blocks in -> MIDI events out
# --------------------------------------------------------------------------
class Engine:
    def __init__(self, sr=44100, hop=1024, mode="hybrid", gate_db=-45.0,
                 scale="chromatic", key="C", transpose=0, bend=False,
                 legato=False, onset_db=8.0, kick_max=900.0, snare_max=3500.0,
                 pitch_ch=0, drum_ch=9, debug=False):
        self.sr, self.hop, self.win = sr, hop, hop * 2
        self.mode = mode
        self.gate_db = gate_db
        self.transpose = transpose
        self.bend = bend
        self.legato = legato
        self.onset_db = onset_db
        self.kick_max, self.snare_max = kick_max, snare_max
        self.pitch_ch, self.drum_ch = pitch_ch, drum_ch
        self.debug = debug

        root = NOTE_NAMES.index(key.upper().replace("♯", "#"))
        self.allowed = {(root + i) % 12 for i in SCALES[scale]}

        self.buf = np.zeros(self.win)
        self.hann = np.hanning(self.win)
        self.freqs = np.fft.rfftfreq(self.win, 1.0 / sr)

        # pitch state
        self.gate_open = False
        self.hist = deque(maxlen=3)
        self.note = None
        self.cand, self.cand_count = None, 0
        self.unvoiced = 0
        self.on_hops, self.change_hops, self.release_hops = 2, 3, 3

        # drum state
        self.prev_db = -120.0
        self.pending = None      # hops until analysis
        self.cooldown = 0
        self.offs = []           # [hops_left, note]

    # -- helpers ----------------------------------------------------------
    @staticmethod
    def _db(x):
        return 20 * np.log10(np.sqrt(np.mean(x * x)) + 1e-9)

    def _vel(self, db):
        return int(np.clip(np.interp(db, [self.gate_db, -8.0], [30, 127]), 1, 127))

    def _snap(self, m):
        best, best_d = round(m), 1e9
        for c in range(int(round(m)) - 3, int(round(m)) + 4):
            if c % 12 in self.allowed and abs(c - m) < best_d:
                best, best_d = c, abs(c - m)
        return best

    # -- main -------------------------------------------------------------
    def process(self, block):
        ev = []
        self.buf = np.concatenate([self.buf[self.hop:], block])
        db = self._db(block)

        # note-offs for drum hits
        for o in self.offs:
            o[0] -= 1
        for o in [o for o in self.offs if o[0] <= 0]:
            ev.append(("off", o[1], self.drum_ch))
            self.offs.remove(o)

        # gate with hysteresis
        if self.gate_open and db < self.gate_db - 4:
            self.gate_open = False
        elif not self.gate_open and db > self.gate_db:
            self.gate_open = True

        f, conf = (None, 0.0)
        if self.gate_open:
            f, conf = yin(self.buf, self.sr)

        if self.mode in ("pitch", "hybrid"):
            ev += self._pitch(f, db)
        if self.mode in ("drums", "hybrid"):
            ev += self._drums(db, f)

        self.prev_db = db
        return ev

    # -- pitch path -------------------------------------------------------
    def _pitch(self, f, db):
        ev = []
        if f is None or not self.gate_open:
            self.unvoiced += 1
            self.hist.clear()
            self.cand, self.cand_count = None, 0
            if self.unvoiced >= self.release_hops and self.note is not None:
                ev.append(("off", self.note, self.pitch_ch))
                if self.bend:
                    ev.append(("bend", 8192, self.pitch_ch))
                self.note = None
            return ev

        self.unvoiced = 0
        m = 69 + 12 * np.log2(f / 440.0) + self.transpose
        self.hist.append(m)
        med = float(np.median(self.hist))
        cand = int(np.clip(self._snap(med), 0, 127))

        if self.note is None:
            if cand == self.cand:
                self.cand_count += 1
            else:
                self.cand, self.cand_count = cand, 1
            if self.cand_count >= self.on_hops:
                self.note = cand
                ev.append(("on", cand, self._vel(db), self.pitch_ch))
                self.cand, self.cand_count = None, 0
        else:
            if cand != self.note and abs(med - self.note) > 0.75:
                if cand == self.cand:
                    self.cand_count += 1
                else:
                    self.cand, self.cand_count = cand, 1
                if self.cand_count >= self.change_hops:
                    old, self.note = self.note, cand
                    if self.legato:
                        ev.append(("on", cand, self._vel(db), self.pitch_ch))
                        ev.append(("off", old, self.pitch_ch))
                    else:
                        ev.append(("off", old, self.pitch_ch))
                        ev.append(("on", cand, self._vel(db), self.pitch_ch))
                    self.cand, self.cand_count = None, 0
            else:
                self.cand, self.cand_count = None, 0
            if self.bend and self.note is not None:
                semis = float(np.clip(med - self.note, -1.0, 1.0))  # bend range +/-2
                ev.append(("bend", int(8192 + semis / 2.0 * 8191), self.pitch_ch))
        return ev

    # -- drum path --------------------------------------------------------
    def _drums(self, db, f):
        ev = []
        if self.cooldown > 0:
            self.cooldown -= 1

        if (self.pending is None and self.cooldown == 0 and db > self.gate_db
                and db - self.prev_db > self.onset_db):
            self.pending = 1

        elif self.pending is not None:
            self.pending -= 1
            if self.pending <= 0:
                self.pending = None
                voiced = f is not None
                if not voiced:
                    # window may straddle the onset; re-check on the newest block only
                    f2, _ = yin(self.buf[-self.hop:], self.sr, fmin=120.0)
                    voiced = f2 is not None
                if self.mode == "hybrid" and voiced:
                    return ev
                spec = np.abs(np.fft.rfft(self.buf * self.hann)) ** 2  # power spectrum
                centroid = float(np.sum(self.freqs * spec) / (np.sum(spec) + 1e-12))
                if centroid < self.kick_max:
                    note, label = 36, "kick"
                elif centroid < self.snare_max:
                    note, label = 38, "snare"
                else:
                    note, label = 42, "hat"
                peak_db = 20 * np.log10(np.max(np.abs(self.buf)) + 1e-9)
                if self.debug:
                    print(f"  [drum] centroid={centroid:6.0f} Hz -> {label}", file=sys.stderr)
                ev.append(("on", note, self._vel(peak_db), self.drum_ch))
                self.offs.append([2, note])
                self.cooldown = 4
        return ev


# --------------------------------------------------------------------------
# Self-test with synthetic audio (no mic / MIDI needed)
# --------------------------------------------------------------------------
def _band_noise(n, sr, lo, hi, amp, rng):
    spec = np.fft.rfft(rng.standard_normal(n))
    fr = np.fft.rfftfreq(n, 1 / sr)
    spec[(fr < lo) | (fr > hi)] = 0
    x = np.fft.irfft(spec, n)
    x /= np.max(np.abs(x)) + 1e-12
    env = np.exp(-np.linspace(0, 6, n))
    a = int(sr * 0.002)
    env[:a] *= np.linspace(0, 1, a)
    return amp * x * env


def selftest(sr=44100):
    rng = np.random.default_rng(1)

    def tone(f, dur, amp=0.2):
        t = np.arange(int(sr * dur)) / sr
        return amp * sum(np.sin(2 * np.pi * f * k * t) / k for k in (1, 2, 3))

    def sil(d):
        return np.zeros(int(sr * d))

    sig = np.concatenate([
        sil(0.3), tone(220.0, 0.5), sil(0.3), tone(261.63, 0.5),
        tone(329.63, 0.5), sil(0.3),
        _band_noise(int(sr * 0.08), sr, 40, 400, 0.6, rng), sil(0.3),
        _band_noise(int(sr * 0.08), sr, 800, 3000, 0.6, rng), sil(0.3),
        _band_noise(int(sr * 0.08), sr, 6000, 15000, 0.6, rng), sil(0.3),
    ])
    eng = Engine(sr=sr, hop=1024, mode="hybrid", debug=True)
    hop = eng.hop
    sig = np.pad(sig, (0, (-len(sig)) % hop))
    for i in range(0, len(sig), hop):
        for e in eng.process(sig[i:i + hop]):
            t = i / sr
            if e[0] == "on":
                print(f"{t:5.2f}s  note_on  {note_name(e[1]):>4} (#{e[1]}) vel={e[2]} ch={e[3]}")
            elif e[0] == "off":
                print(f"{t:5.2f}s  note_off {note_name(e[1]):>4} (#{e[1]}) ch={e[2]}")


# --------------------------------------------------------------------------
# Live mode
# --------------------------------------------------------------------------
def run_live(args):
    import queue
    import sounddevice as sd
    import mido

    if args.list_devices:
        print(sd.query_devices())
        return
    if args.list_ports:
        print("Outputs:", mido.get_output_names())
        return

    try:
        if args.port:
            out = mido.open_output(args.port)
        else:
            out = mido.open_output("Voice2MIDI", virtual=True)
    except Exception as e:
        print(f"Could not open MIDI port: {e}")
        print("On Windows, install loopMIDI, create a port, then use --port \"<port name>\".")
        print("Available outputs:", mido.get_output_names())
        sys.exit(1)

    sr = 44100
    eng = Engine(sr=sr, hop=args.hop, mode=args.mode, gate_db=args.gate,
                 scale=args.scale, key=args.key, transpose=args.transpose,
                 bend=args.bend, legato=args.legato, onset_db=args.onset,
                 kick_max=args.kick_max, snare_max=args.snare_max,
                 drum_ch=args.drum_channel, pitch_ch=args.channel, debug=args.debug)

    q = queue.Queue()

    def cb(indata, frames, t, status):
        q.put(indata[:, 0].copy())

    def send(e):
        if e[0] == "on":
            out.send(mido.Message("note_on", note=e[1], velocity=e[2], channel=e[3]))
            print(f"ON  {note_name(e[1])} vel={e[2]}")
        elif e[0] == "off":
            out.send(mido.Message("note_off", note=e[1], velocity=0, channel=e[2]))
        elif e[0] == "bend":
            out.send(mido.Message("pitchwheel", pitch=e[1] - 8192, channel=e[2]))

    print(f"voice2midi running (mode={args.mode}). Ctrl+C to stop.")
    try:
        with sd.InputStream(samplerate=sr, channels=1, blocksize=args.hop,
                            device=args.device, callback=cb):
            while True:
                block = q.get()
                if len(block) != args.hop:
                    continue
                for e in eng.process(block):
                    send(e)
    except KeyboardInterrupt:
        pass
    finally:
        out.reset()
        out.close()


def main():
    p = argparse.ArgumentParser(description="Voice to MIDI")
    p.add_argument("--mode", choices=["pitch", "drums", "hybrid"], default="hybrid")
    p.add_argument("--device", help="audio input device (index or name)")
    p.add_argument("--port", help="existing MIDI output port name (needed on Windows)")
    p.add_argument("--gate", type=float, default=-45.0, help="noise gate in dBFS")
    p.add_argument("--scale", choices=list(SCALES), default="chromatic")
    p.add_argument("--key", default="C", help="scale root, e.g. A, F#")
    p.add_argument("--transpose", type=int, default=0, help="semitones")
    p.add_argument("--bend", action="store_true", help="send pitch bend for vibrato/slides")
    p.add_argument("--legato", action="store_true", help="overlap notes (for mono synths)")
    p.add_argument("--onset", type=float, default=8.0, help="dB jump that counts as a drum hit")
    p.add_argument("--kick-max", type=float, default=900.0, help="Hz: below = kick")
    p.add_argument("--snare-max", type=float, default=3500.0, help="Hz: below = snare, above = hat")
    p.add_argument("--channel", type=int, default=0, help="MIDI channel for notes (0-15)")
    p.add_argument("--drum-channel", type=int, default=9, help="MIDI channel for drums (0-15)")
    p.add_argument("--hop", type=int, default=1024, help="block size; 512 = lower latency")
    p.add_argument("--list-devices", action="store_true")
    p.add_argument("--list-ports", action="store_true")
    p.add_argument("--selftest", action="store_true")
    p.add_argument("--debug", action="store_true")
    args = p.parse_args()

    if args.selftest:
        selftest()
        return
    if args.device is not None and args.device.isdigit():
        args.device = int(args.device)
    run_live(args)


if __name__ == "__main__":
    main()
