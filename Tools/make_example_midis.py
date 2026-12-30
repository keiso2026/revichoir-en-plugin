#!/usr/bin/env python3
"""Generate the ReviChoir EN example MIDIs (SPEC section 7).

Files (examples/):
  revichoir-en_example_amazing-grace_90bpm_start-at-bar5.mid
  revichoir-en_phoneme-chart_100bpm_start-at-bar5.mid
  revichoir-en_minimal-pairs_100bpm_start-at-bar5.mid

Conventions (standing MIDI rules): meta text ASCII only, song
starts at file bar 5 (first 4 bars empty), melody and selectors
on separate tracks, same MIDI channel (0). Selector notes are
staggered by 2 ticks in phoneme order just before the pitch note
(SPEC 4.1); coda selectors sit at 72% of the word, y/w glides at
55% (SPEC 4.2/4.3).

Amazing Grace: words by John Newton (1725-1807, printed 1779),
tune NEW BRITAIN, an American folk melody first printed in 1829.
Both are public domain; only verse 1 is used, in C major.
"""
import struct
from pathlib import Path

PPQ = 480
# Consonant indices (Cons enum order) and vowel indices (SPEC 3.2).
P,B,T,D,K,G,F,V,TH,DH,S,Z,SH,ZH,H,CH,J,M,N,NG,L,R,W,Y = range(24)
I,IH,EI,EH,AE,AH,AW,OU,UH,OO,U2,SCHWA = range(12)

def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append(0x80 | (n & 0x7F)); n >>= 7
    return bytes(reversed(out))

def track(events):
    """events: list of (tick, bytes) -> MTrk chunk."""
    events = sorted(events, key=lambda e: e[0])
    data, last = b"", 0
    for tick, msg in events:
        data += vlq(tick - last) + msg
        last = tick
    data += vlq(0) + b"\xff\x2f\x00"
    return b"MTrk" + struct.pack(">I", len(data)) + data

def meta(tick, kind, text):
    raw = text.encode("ascii")  # ASCII only (standing rule)
    return (tick, b"\xff" + bytes([kind]) + vlq(len(raw)) + raw)

def note_on(tick, note, vel=100):
    return (tick, bytes([0x90, note, vel]))
def note_off(tick, note):
    return (tick, bytes([0x80, note, 0]))

class Song:
    """Words on a beat grid. Word = (onset, vowel, coda, pitch,
    beats, glide or None)."""
    def __init__(self, bpm, beats_per_bar=4):
        self.bpm = bpm
        self.bpb = beats_per_bar
        self.melody = []
        self.selectors = []
        self.markers = []
        self.beat = 4 * beats_per_bar  # song starts at file bar 5

    def marker(self, text):
        self.markers.append((self.beat, text))

    def word(self, onset, vowel, coda, pitch, beats, glide=None, gap=0.0):
        start = int(round(self.beat * PPQ))
        dur = int(round(beats * PPQ))
        st = start - 12
        for c in onset:
            self.selectors.append(note_on(st, 24 + c, 90))
            self.selectors.append(note_off(st + 24, 24 + c))
            st += 2
        self.selectors.append(note_on(st, 12 + vowel, 90))
        self.selectors.append(note_off(st + 24, 12 + vowel))
        self.melody.append(note_on(start, pitch, 100))
        if glide is not None:
            gt = start + int(dur * 0.55)
            self.selectors.append(note_on(gt, 24 + glide, 90))
            self.selectors.append(note_off(gt + 24, 24 + glide))
        ct = start + int(dur * 0.72)
        for c in coda:
            self.selectors.append(note_on(ct, 24 + c, 90))
            self.selectors.append(note_off(ct + 24, 24 + c))
            ct += 2
        self.melody.append(note_off(start + dur - 24, pitch))
        self.beat += beats + gap

    def write(self, path, title):
        conductor = [meta(0, 0x03, "Conductor"),
                     (0, b"\xff\x58\x04" + bytes([self.bpb, 2, 24, 8])),
                     (0, b"\xff\x51\x03" + struct.pack(">I", int(60_000_000 / self.bpm))[1:])]
        for beat, text in self.markers:
            conductor.append(meta(int(round(beat * PPQ)), 0x06, text))
        melody = [meta(0, 0x03, "Melody")] + self.melody
        selectors = [meta(0, 0x03, "Selectors")] + self.selectors
        header = b"MThd" + struct.pack(">IHHH", 6, 1, 3, PPQ)
        data = header + track(conductor) + track(melody) + track(selectors)
        Path(path).write_bytes(data)
        print(f"wrote {path} ({len(data)} bytes)")

def amazing_grace(out):
    s = Song(90, beats_per_bar=3)
    s.marker("Verse")
    # (onset, vowel, coda, pitch, beats, glide) - C major, 3/4.
    # Pickup "A-" then three-beat bars.
    s.beat += 2  # pickup on beat 3 of bar 5
    lines = [
        # A-ma-zing grace how sweet the sound
        [([], SCHWA, [], 55, 1, None), ([M], EI, [], 60, 2, None),
         ([Z], IH, [NG], 64, 1, None), ([G, R], EI, [S], 60, 2, None),
         ([H], AH, [], 64, 1, W), ([S, W], I, [T], 62, 2, None),
         ([DH], SCHWA, [], 60, 1, None), ([S], AH, [N, D], 57, 2, W),
         ([], AH, [], 55, 1, None)],
        # That saved a wretch like me
        [([DH], AE, [T], 55, 1, None), ([S], EI, [V, D], 60, 2, None),
         ([], SCHWA, [], 64, 1, None), ([R], EH, [CH], 67, 2, None),
         ([L], AH, [K], 64, 1, Y), ([M], I, [], 62, 2, None),
         ([], I, [], 60, 3, None)],
        # I once was lost but now am found
        [([], AH, [], 55, 1, Y), ([W], U2, [N, S], 60, 2, None),
         ([W], U2, [Z], 64, 1, None), ([L], AW, [S, T], 60, 2, None),
         ([B], U2, [T], 64, 1, None), ([N], AH, [], 62, 2, W),
         ([], AE, [M], 60, 1, None), ([F], AH, [N, D], 57, 2, W),
         ([], AH, [], 55, 1, None)],
        # Was blind but now I see
        [([W], U2, [Z], 55, 1, None), ([B, L], AH, [N, D], 60, 2, Y),
         ([B], U2, [T], 64, 1, None), ([N], AH, [], 67, 2, W),
         ([], AH, [], 64, 1, Y), ([S], I, [], 62, 2, None),
         ([], I, [], 60, 3, None)],
    ]
    for line in lines:
        for onset, vowel, coda, pitch, beats, glide in line:
            s.word(onset, vowel, coda, pitch, beats, glide)
    s.write(out, "Amazing Grace")

def phoneme_chart(out):
    s = Song(100, beats_per_bar=4)
    s.marker("Onsets")
    for c in range(24):  # onset + ah, selector order (ng -> n)
        s.word([c], AH, [], 60, 0.9, gap=0.1)
    s.marker("Vowels")
    for v in range(12):
        s.word([], v, [], 60, 0.9, gap=0.1)
    s.marker("Codas")
    for c in range(24):
        if c in (H, W, Y):
            continue
        s.word([], AH, [c], 60, 0.9, gap=0.1)
    s.write(out, "Phoneme Chart")

def minimal_pairs(out):
    s = Song(100, beats_per_bar=4)
    s.marker("Minimal Pairs")
    words = [
        ([SH], IH, [P], None), ([SH], I, [P], None),      # ship sheep
        ([TH], IH, [N], None), ([DH], IH, [S], None),     # thin this
        ([L], AH, [T], Y), ([R], AH, [T], Y),             # light right
        ([S], IH, [N], None), ([S], IH, [NG], None),      # sin sing
        ([K], AE, [P], None), ([K], AE, [B], None),       # cap cab
        ([P], AE, [T], None), ([B], AE, [T], None),       # pat bat
        ([F], AE, [N], None), ([V], AE, [N], None),       # fan van
        ([CH], U2, [R, CH], None), ([J], U2, [J], None),  # church judge
    ]
    for onset, vowel, coda, glide in words:
        s.word(onset, vowel, coda, 60, 0.9, glide, gap=0.35)
    s.write(out, "Minimal Pairs")

if __name__ == "__main__":
    examples = Path(__file__).resolve().parent.parent / "examples"
    examples.mkdir(exist_ok=True)
    amazing_grace(examples / "revichoir-en_example_amazing-grace_90bpm_start-at-bar5.mid")
    phoneme_chart(examples / "revichoir-en_phoneme-chart_100bpm_start-at-bar5.mid")
    minimal_pairs(examples / "revichoir-en_minimal-pairs_100bpm_start-at-bar5.mid")
