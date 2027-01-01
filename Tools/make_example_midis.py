#!/usr/bin/env python3
"""Generate the ReviChoir EN example MIDI (lyrics mode, v1.1.0).

File (examples/):
  revichoir-en_amazing-grace-melody_90bpm_start-at-bar1.mid

Melody only, no selector notes: the plugin sings the default
lyrics text (one line per bar, DAW bar 1 = lyrics line 1).
Meta text is ASCII only. This example starts at bar 1 by the
user's instruction for the lyrics-mode trial (the usual
bar-5 start does not apply here). The retired keyswitch
examples live in legacy/ and are no longer generated.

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

def amazing_grace_melody(out):
    """Melody only, 3/4, 90 BPM, C major, starting at bar 1.
    (bar, beat in bar, pitch, beats); one lyric line per bar,
    matching the plugin default lyrics text."""
    notes = [
        (1, 2, 55, 1),                                  # A-
        (2, 0, 60, 2), (2, 2, 64, 1),                   # -ma-zing
        (3, 0, 60, 2), (3, 2, 64, 1),                   # grace how
        (4, 0, 62, 2), (4, 2, 60, 1),                   # sweet the
        (5, 0, 57, 2), (5, 2, 55, 1),                   # sound that
        (6, 0, 60, 2), (6, 2, 64, 1),                   # saved a
        (7, 0, 67, 2), (7, 2, 64, 1),                   # wretch like
        (8, 0, 62, 2), (8, 2, 55, 1),                   # me I
        (9, 0, 60, 2), (9, 2, 64, 1),                   # once was
        (10, 0, 60, 2), (10, 2, 64, 1),                 # lost but
        (11, 0, 62, 2), (11, 2, 60, 1),                 # now am
        (12, 0, 57, 2), (12, 2, 55, 1),                 # found was
        (13, 0, 60, 2), (13, 2, 64, 1),                 # blind but
        (14, 0, 67, 2), (14, 2, 64, 1),                 # now I
        (15, 0, 62, 2), (15, 2, 60, 1),                 # see (melisma)
    ]
    conductor = [meta(0, 0x03, "Conductor"),
                 (0, b"\xff\x58\x04" + bytes([3, 2, 24, 8])),
                 (0, b"\xff\x51\x03" + struct.pack(">I", int(60_000_000 / 90))[1:]),
                 meta(0, 0x06, "Verse")]
    melody = [meta(0, 0x03, "Melody")]
    for bar, beat, pitch, beats in notes:
        start = int(round(((bar - 1) * 3 + beat) * PPQ))
        dur = int(round(beats * PPQ))
        melody.append(note_on(start, pitch, 100))
        melody.append(note_off(start + dur - 24, pitch))
    header = b"MThd" + struct.pack(">IHHH", 6, 1, 2, PPQ)
    data = header + track(conductor) + track(melody)
    Path(out).write_bytes(data)
    print(f"wrote {out} ({len(data)} bytes)")

if __name__ == "__main__":
    # Sample songs (including Amazing Grace, with the
    # v1.8.0 phrasing remake) are generated by
    # make_samples.py; this file keeps the retired
    # keyswitch-era generators for reference only.
    print("use Tools/make_samples.py for the sample songs")
