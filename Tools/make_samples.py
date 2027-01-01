#!/usr/bin/env python3
"""Generate sample-song melody MIDIs + lyrics texts in examples/.

Own single-melody arrangements of public-domain songs (see
README.md for the rights basis per song). Song starts at
bar 1 = lyrics line 1 (Start bar 1 in the plugin); one
lyrics line = one bar, empty lines are carry-over bars.
MIDI meta text is ASCII only.

Phrasing (v1.8.0 remake): note lengths are shaped so the
singing breathes like English instead of running to the
last tick of every note.

- A syllable with a coda consonant (grace, sweet, sound)
  ends about 0.16 s before the next note, so the coda is
  sung in that space with room to spare instead of being
  squeezed against the next onset.
- Long coda words are hyphen-split (gra-ce, swee-t,
  soun-d, pea-ce, sta-r) so the coda fragment gets its
  own short note and its timing can be placed early.
- A syllable without a coda overlaps the next note by
  about 0.07 s (about 50-70 ticks at these tempos), so
  the pitch change connects smoothly; with Mono +
  Portamento on, that overlap is what makes it slide.
- The last note of a phrase (a lyrics line plus its
  carry-over bars) ends about 0.30 s early: a breath.
- Same-pitch repeats get a short 0.04 s gap so the
  re-articulation is clear.

Coda presence per syllable comes from the embedded
CMUdict data plus the hand-made override words, the same
sources the plugin sings from.
"""
import os, re, struct, zlib

PPQ = 480
ROOT = os.path.join(os.path.dirname(__file__), "..")
OUT = os.path.join(ROOT, "examples")
VOWELS = {0,1,2,3,4,5,10,11,12,16,17,24,25,32,33}
# Coda flag per syllable for the hand-made override words.
OVERRIDE_CODA = {
    "amazing":[False,False,True], "grace":[True], "how":[False],
    "sweet":[True], "the":[False], "sound":[True], "that":[True],
    "saved":[True], "a":[False], "wretch":[True], "like":[True],
    "me":[False], "i":[False], "once":[True], "was":[True],
    "lost":[True], "but":[True], "now":[False], "am":[True],
    "found":[True], "blind":[True], "see":[False],
}

def load_cmudict():
    src = open(os.path.join(ROOT, "Source/CmudictData.h")).read()
    body = src[src.index("cmudictData[] = {")+len("cmudictData[] = {"):src.rindex("}")]
    packed = bytes(int(x) for x in re.findall(r"\d+", body))
    raw = zlib.decompress(packed)
    words, pos = {}, 0
    while pos < len(raw):
        end = raw.index(0, pos)
        word = raw[pos:end].decode()
        count = raw[end+1]
        words[word] = list(raw[end+2:end+2+count])
        pos = end + 2 + count
    return words

CMU = load_cmudict()

def syllable_codas(word):
    """[coda?] per syllable, or None if unknown."""
    if word in OVERRIDE_CODA:
        return OVERRIDE_CODA[word]
    codes = CMU.get(word)
    if codes is None:
        return None
    vowel_at = [i for i, c in enumerate(codes) if (c & 63) in VOWELS]
    out = []
    for k, v in enumerate(vowel_at):
        nxt = vowel_at[k+1] if k+1 < len(vowel_at) else len(codes)
        cons_after = nxt - v - 1
        # Word-final: any trailing consonant is a coda.
        # Internal: two or more consonants, the first is.
        out.append(cons_after >= 1 if k == len(vowel_at)-1
                   else cons_after >= 2)
    return out

def line_codas(line):
    """Coda flag per sung note assignment in a lyrics line."""
    out = []
    for tok in line.lower().split():
        tok = tok.strip(",.!?;:\"()[]").replace("'", "")
        if not tok:
            continue
        if "-" in tok:
            chunks = [c for c in tok.split("-") if c]
            joined = "".join(chunks)
            codas = syllable_codas(joined)
            if codas is not None and len(chunks) >= 2:
                if len(chunks) > len(codas):
                    # Extra split of the last syllable: only
                    # the final fragment carries the coda.
                    out += [False] * (len(chunks) - 1) + [codas[-1]]
                else:
                    out += codas[:len(chunks)]
                continue
            for c in chunks:
                cc = syllable_codas(c)
                assert cc is not None, c
                out += cc
        else:
            cc = syllable_codas(tok)
            assert cc is not None, tok
            out += cc
    return out

def n(name):
    base = {"C":0,"D":2,"E":4,"F":5,"G":7,"A":9,"B":11}
    return base[name[0]] + (int(name[1:]) + 1) * 12

def vlq(v):
    b = [v & 0x7f]; v >>= 7
    while v:
        b.append(0x80 | (v & 0x7f)); v >>= 7
    return bytes(reversed(b))

def bar(*notes):
    """Sequential notes: (pitch, beats) -> (pitch, start, beats)."""
    out, t = [], 0.0
    for pitch, beats in notes:
        out.append((n(pitch), t, beats))
        t += beats
    return out

def midi(path, title, bpm, beats_per_bar, bars, lyrics, breath_notes=()):
    # Flatten notes with absolute tick onsets.
    notes = []  # [pitch, onset_tick, grid_end_tick, bar_index]
    for bi, b in enumerate(bars):
        for pitch, start, beats in b:
            onset = int(round((bi * beats_per_bar + start) * PPQ))
            end = onset + int(round(beats * PPQ))
            notes.append([pitch, onset, end, bi])
    # Sections: a lyrics line plus following empty lines.
    sections, i = [], 0
    while i < len(lyrics):
        j = i + 1
        while j < len(lyrics) and not lyrics[j].strip():
            j += 1
        sections.append((i, j))
        i = j
    # Coda flag per note, assigned section by section;
    # notes past the syllable count are melisma (no coda).
    codas = [False] * len(notes)
    phrase_end = [False] * len(notes)
    for first, last in sections:
        flags = line_codas(lyrics[first]) if lyrics[first].strip() else []
        idx = [k for k, nt in enumerate(notes) if first <= nt[3] < last]
        for pos, k in enumerate(idx):
            if pos < len(flags):
                codas[k] = flags[pos]
        if idx:
            phrase_end[idx[-1]] = True
    for bi, ni in breath_notes:
        k = sum(len(bars[b]) for b in range(bi)) + ni
        phrase_end[k] = True

    def sec_ticks(sec):
        return int(round(sec * bpm / 60.0 * PPQ))

    events = []
    for k, (pitch, onset, grid_end, bi) in enumerate(notes):
        dur = grid_end - onset
        next_onset = notes[k+1][1] if k+1 < len(notes) else grid_end
        if k+1 == len(notes):
            end = grid_end - sec_ticks(0.10)
        elif phrase_end[k]:
            end = max(onset + int(dur * 0.5),
                      next_onset - sec_ticks(0.30))
            end = min(end, grid_end)
        elif codas[k]:
            end = max(onset + int(dur * 0.45),
                      next_onset - sec_ticks(0.16))
            end = min(end, grid_end)
        elif notes[k+1][0] == pitch:
            end = next_onset - sec_ticks(0.04)
        else:
            # Smooth connection: overlap into the next note.
            end = next_onset + sec_ticks(0.07)
        events.append((onset, bytes([0x90, pitch, 96])))
        events.append((end, bytes([0x80, pitch, 0])))
    events.sort(key=lambda e: e[0])

    track = b""
    def meta(delta, kind, data):
        nonlocal track
        track += vlq(delta) + b"\xff" + bytes([kind]) + vlq(len(data)) + data
    meta(0, 0x03, title.encode("ascii"))
    meta(0, 0x51, struct.pack(">I", int(60_000_000 / bpm))[1:])
    meta(0, 0x58, bytes([beats_per_bar, 2, 24, 8]))
    last = 0
    for tick, msg in events:
        track += vlq(tick - last) + msg
        last = tick
    meta(0, 0x2f, b"")
    data = b"MThd" + struct.pack(">IHHH", 6, 0, 1, PPQ)
    data += b"MTrk" + struct.pack(">I", len(track)) + track
    with open(path, "wb") as f:
        f.write(data)

SONGS = [
  # slug, title, bpm, beats/bar, bars, lyrics, breath notes
  ("amazing-grace", "Amazing Grace", 90, 3,
   [[(n("G3"), 2, 1)],
    bar(("C4",2),("E4",1)),
    bar(("C4",1.5),("C4",0.5),("E4",1)),
    bar(("D4",1.5),("D4",0.5),("C4",1)),
    bar(("A3",1.5),("A3",0.5),("G3",1)),
    bar(("C4",1.5),("C4",0.5),("E4",1)),
    bar(("G4",1.5),("G4",0.5),("E4",1)),
    bar(("D4",2),("G3",1)),
    bar(("C4",1.5),("C4",0.5),("E4",1)),
    bar(("C4",1.5),("C4",0.5),("E4",1)),
    bar(("D4",2),("C4",1)),
    bar(("A3",1.5),("A3",0.5),("G3",1)),
    bar(("C4",1.5),("C4",0.5),("E4",1)),
    bar(("G4",2),("E4",1)),
    bar(("D4",2),("C4",1))],
   ["amazing", "",
    "gra-ce how", "swee-t the", "soun-d that",
    "save-d a", "wre-tch like", "me I",
    "on-ce was", "lo-st but", "now am", "foun-d was",
    "bli-nd but", "now I", "see"],
   [(7,0),(11,1)]),  # breath after "me" and after "found was"
  ("ode-to-joy", "Ode to Joy", 100, 4,
   [bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("E4",1.5),("D4",0.5),("D4",1.5),("D4",0.5)),
    bar(("E4",0.5),("E4",0.5),("F4",1),("G4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",0.5),("C4",0.5),("D4",1),("E4",1),("E4",1)),
    bar(("D4",1),("C4",1),("C4",1.5),("C4",0.5)),
    bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("E4",1.5),("D4",0.5),("D4",1.5),("D4",0.5)),
    bar(("E4",1),("E4",1),("F4",1),("G4",1)),
    bar(("G4",1),("F4",1),("E4",1),("D4",1)),
    bar(("C4",1),("C4",1),("D4",1),("E4",1)),
    bar(("D4",1),("C4",1),("C4",1.5),("C4",0.5))],
   ["joyful joyful we adore thee", "",
    "god of glory lord of lo-ve", "",
    "hearts unfold like flowers before thee", "",
    "opening to the sun a-bo-ve", "",
    "melt the clouds of sin and sadness", "",
    "drive the dark of doubt a-wa-y", "",
    "giver of immortal glad-ness", "",
    "fill us with the light of da-y", ""],
   ()),
  ("twinkle-twinkle-little-star", "Twinkle Twinkle Little Star", 100, 4,
   [bar(("C4",1),("C4",1),("G4",1),("G4",1)),
    bar(("A4",1),("A4",1),("G4",1.5),("G4",0.5)),
    bar(("F4",1),("F4",1),("E4",1),("E4",1)),
    bar(("D4",1),("D4",1),("C4",1.5),("C4",0.5)),
    bar(("G4",1),("G4",1),("F4",1),("F4",1)),
    bar(("E4",1),("E4",1),("D4",2)),
    bar(("G4",1),("G4",1),("F4",1),("F4",1)),
    bar(("E4",1),("E4",1),("D4",2)),
    bar(("C4",1),("C4",1),("G4",1),("G4",1)),
    bar(("A4",1),("A4",1),("G4",1.5),("G4",0.5)),
    bar(("F4",1),("F4",1),("E4",1),("E4",1)),
    bar(("D4",1),("D4",1),("C4",1.5),("C4",0.5))],
   ["twinkle twinkle little sta-r", "",
    "how I wonder what you a-re", "",
    "up above the world so high", "",
    "like a diamond in the sky", "",
    "twinkle twinkle little sta-r", "",
    "how I wonder what you a-re", ""],
   ()),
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
    "for I come from Alabama with my banjo on my knee", "", "", ""],
   ()),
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
    bar(("E5",0.5),("D5",0.5),("C5",1.5),("C5",0.5)),
    bar(("D5",1),("D5",1),("F5",1)),
    bar(("E5",0.5),("D5",0.5),("C5",1.5),("C5",0.5))],
   ["silent ni-ght", "",
    "holy ni-ght", "",
    "all is calm",
    "all is bright",
    "round yon virgin mother and child", "",
    "holy infant so tender and mild", "",
    "sleep in heavenly pea-ce", "",
    "sleep in heavenly pea-ce", ""],
   ()),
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
    "oh what fun it is to ride in a one horse open sleigh", "", "", ""],
   ()),
]

def main():
    os.makedirs(OUT, exist_ok=True)
    for slug, title, bpm, bpb, bars, lyrics, breath in SONGS:
        assert len(bars) == len(lyrics), slug
        for i, b in enumerate(bars):
            total = sum(d for _, _, d in b)
            assert total <= bpb + 1e-9, (slug, i + 1, total)
        midi(os.path.join(OUT, f"revichoir-en_{slug}-melody_{bpm}bpm_start-at-bar1.mid"),
             title, bpm, bpb, bars, lyrics, breath)
        with open(os.path.join(OUT, f"revichoir-en_{slug}-lyrics.txt"), "w") as f:
            f.write("\n".join(lyrics) + "\n")
        print(slug, len(bars), "bars")

if __name__ == "__main__":
    main()
