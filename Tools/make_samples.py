#!/usr/bin/env python3
"""Generate sample-song melody MIDIs + lyrics texts in examples/.

Own single-melody arrangements of public-domain songs (see
README.md for the rights basis per song). Song starts at
bar 1 = lyrics line 1 (Start bar 1 in the plugin); one
lyrics line = one bar, empty lines are carry-over bars.
MIDI meta text is ASCII only.
"""
import os, struct

PPQ = 480
OUT = os.path.join(os.path.dirname(__file__), "..", "examples")

def n(name):
    base = {"C":0,"D":2,"E":4,"F":5,"G":7,"A":9,"B":11}
    return base[name[0]] + (int(name[1:]) + 1) * 12

def vlq(v):
    b = [v & 0x7f]; v >>= 7
    while v:
        b.append(0x80 | (v & 0x7f)); v >>= 7
    return bytes(reversed(b))

def midi(path, title, bpm, beats_per_bar, bars):
    track = b""
    def meta(delta, kind, data):
        nonlocal track
        track += vlq(delta) + b"\xff" + bytes([kind]) + vlq(len(data)) + data
    meta(0, 0x03, title.encode("ascii"))
    meta(0, 0x51, struct.pack(">I", int(60_000_000 / bpm))[1:])
    meta(0, 0x58, bytes([beats_per_bar, 2, 24, 8]))
    for bar in bars:
        for pitch, beats in bar:
            ticks = int(beats * PPQ)
            track += vlq(0) + bytes([0x90, pitch, 96])
            track += vlq(ticks) + bytes([0x80, pitch, 0])
    meta(0, 0x2f, b"")
    data = b"MThd" + struct.pack(">IHHH", 6, 0, 1, PPQ)
    data += b"MTrk" + struct.pack(">I", len(track)) + track
    with open(path, "wb") as f:
        f.write(data)

def bar(*notes):
    return [(n(p), d) for p, d in notes]

SONGS = [
  # slug, title, bpm, beats/bar, bars, lyrics lines
  ("ode-to-joy", "Ode to Joy", 100, 4,
   [bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("E4",1.5),("D4",0.5),("D4",2)),
    bar(("E4",0.5),("E4",0.5),("F4",1),("G4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",0.5),("C4",0.5),("D4",1),("E4",1),("E4",1)),
    bar(("D4",1),("C4",1),("C4",2)),
    bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("E4",1.5),("D4",0.5),("D4",2)),
    bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("D4",1),("C4",1),("C4",2))],
   ["joyful joyful we adore thee", "",
    "god of glory lord of love", "",
    "hearts unfold like flowers before thee", "",
    "opening to the sun above", "",
    "melt the clouds of sin and sadness", "",
    "drive the dark of doubt away", "",
    "giver of immortal glad-ness", "",
    "fill us with the light of day", ""]),
  ("twinkle-twinkle-little-star", "Twinkle Twinkle Little Star", 100, 4,
   [bar(("C4",1),("C4",1),("G4",1),("G4",1)),
    bar(("A4",1),("A4",1),("G4",2)),
    bar(("F4",1),("F4",1),("E4",1),("E4",1)),
    bar(("D4",1),("D4",1),("C4",2)),
    bar(("G4",1),("G4",1),("F4",1),("F4",1)),
    bar(("E4",1),("E4",1),("D4",2)),
    bar(("G4",1),("G4",1),("F4",1),("F4",1)),
    bar(("E4",1),("E4",1),("D4",2)),
    bar(("C4",1),("C4",1),("G4",1),("G4",1)),
    bar(("A4",1),("A4",1),("G4",2)),
    bar(("F4",1),("F4",1),("E4",1),("E4",1)),
    bar(("D4",1),("D4",1),("C4",2))],
   ["twinkle twinkle little star", "",
    "how I wonder what you are", "",
    "up above the world so high", "",
    "like a diamond in the sky", "",
    "twinkle twinkle little star", "",
    "how I wonder what you are", ""]),
  ("oh-susanna", "Oh Susanna", 112, 4,
   [bar(("C4",1),("D4",1),("E4",1),("G4",1)),
    bar(("G4",1),("A4",1),("G4",1),("E4",1)),
    bar(("C4",1),("D4",1),("E4",1),("D4",1)),
    bar(("C4",1),("D4",3)),
    bar(("C4",0.5),("D4",0.5),("E4",1),("G4",1),("G4",1)),
    bar(("A4",1),("G4",1),("E4",1),("C4",1)),
    bar(("D4",1),("E4",1),("G4",1),("E4",1)),
    bar(("D4",1),("C4",1),("D4",2)),
    bar(("E4",1),("G4",1),("A4",1),("G4",1)),
    bar(("E4",0.5),("C4",0.5),("D4",1),("E4",1),("E4",1)),
    bar(("D4",1),("C4",3)),
    bar(("C4",1),("D4",1),("E4",1),("G4",1)),
    bar(("G4",1),("A4",1),("G4",1),("E4",1)),
    bar(("C4",1),("D4",1),("E4",1),("D4",1)),
    bar(("C4",1),("D4",1),("C4",2))],
   ["I came from Alabama with", "",
    "my banjo on my knee", "",
    "I am going to Louisiana my true love for to see", "", "", "",
    "oh Susanna oh do not you cry for me", "", "",
    "for I come from Alabama with my banjo on my knee", "", "", ""]),
  ("silent-night", "Silent Night", 60, 3,
   [bar(("G4",1),("A4",1),("G4",1)),
    bar(("E4",3)),
    bar(("G4",1),("A4",1),("G4",1)),
    bar(("E4",3)),
    bar(("D5",1),("D5",1),("B4",1)),
    bar(("C5",1),("C5",1),("G4",1)),
    bar(("A4",1),("C5",0.5),("B4",0.5),("A4",1)),
    bar(("G4",0.5),("A4",0.5),("G4",1),("E4",1)),
    bar(("A4",0.5),("A4",0.5),("C5",0.5),("B4",0.5),("A4",1)),
    bar(("G4",0.5),("A4",0.5),("G4",1),("E4",1)),
    bar(("D5",1),("D5",1),("F5",1)),
    bar(("E5",0.5),("D5",0.5),("C5",2)),
    bar(("D5",1),("D5",1),("F5",1)),
    bar(("E5",0.5),("D5",0.5),("C5",2))],
   ["silent ni-ght", "",
    "holy ni-ght", "",
    "all is calm",
    "all is bright",
    "round yon virgin mother and child", "",
    "holy infant so tender and mild", "",
    "sleep in heavenly peace", "",
    "sleep in heavenly peace", ""]),
  ("jingle-bells", "Jingle Bells", 120, 4,
   [bar(("E4",1),("E4",1),("E4",2)),
    bar(("E4",1),("E4",1),("E4",2)),
    bar(("E4",1),("G4",1),("C4",1),("D4",1)),
    bar(("E4",4)),
    bar(("F4",1),("F4",1),("F4",1),("F4",1)),
    bar(("F4",1),("E4",1),("E4",1),("E4",1)),
    bar(("E4",1),("D4",1),("D4",1),("E4",1)),
    bar(("D4",2),("G4",2)),
    bar(("E4",1),("E4",1),("E4",2)),
    bar(("E4",1),("E4",1),("E4",2)),
    bar(("E4",1),("G4",1),("C4",1),("D4",1)),
    bar(("E4",4)),
    bar(("F4",1),("F4",1),("F4",1),("F4",1)),
    bar(("F4",1),("E4",1),("E4",1),("E4",1)),
    bar(("G4",1),("G4",1),("F4",1),("D4",1)),
    bar(("E4",2),("C4",2))],
   ["jingle bells jingle bells jingle all the way", "", "", "",
    "oh what fun it is to ride in a one horse open sleigh", "", "", "",
    "jingle bells jingle bells jingle all the way", "", "", "",
    "oh what fun it is to ride in a one horse open sleigh", "", "", ""]),
]

AMAZING_LYRICS = ["amazing", "", "grace how", "sweet the", "sound that",
                  "saved a", "wretch like", "me I", "once was", "lost but",
                  "now am", "found was", "blind but", "now I", "see"]

def main():
    os.makedirs(OUT, exist_ok=True)
    for slug, title, bpm, bpb, bars, lyrics in SONGS:
        assert len(bars) == len(lyrics), slug
        for i, b in enumerate(bars):
            assert abs(sum(d for _, d in b) - bpb) < 1e-9, (slug, i + 1)
        midi(os.path.join(OUT, f"revichoir-en_{slug}-melody_{bpm}bpm_start-at-bar1.mid"),
             title, bpm, bpb, bars)
        with open(os.path.join(OUT, f"revichoir-en_{slug}-lyrics.txt"), "w") as f:
            f.write("\n".join(lyrics) + "\n")
        print(slug, len(bars), "bars")
    with open(os.path.join(OUT, "revichoir-en_amazing-grace-lyrics.txt"), "w") as f:
        f.write("\n".join(AMAZING_LYRICS) + "\n")
    print("amazing-grace lyrics")

if __name__ == "__main__":
    main()
