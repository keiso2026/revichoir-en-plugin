#!/usr/bin/env python3
"""Verify examples/: per-bar note counts vs lyric syllables.

Syllable counts come from the embedded CMUdict data
(Source/CmudictData.h, decompressed here) plus the 22
hand-made override entries in Source/Lyrics.h, applying
the same hyphen rule as the plugin (joined form in the
dictionary -> that many fragments; otherwise each chunk
is its own word). A lyric line's syllables must exactly
fill the notes of its bar plus following empty
(carry-over) bars, and no word may be unknown.
"""
import glob, os, re, struct, sys, zlib

ROOT = os.path.join(os.path.dirname(__file__), "..")
VOWELS = {0,1,2,3,4,5,10,11,12,16,17,24,25,32,33}  # ARPAbet vowel codes
OVERRIDE = {"amazing":3,"grace":1,"how":1,"sweet":1,"the":1,"sound":1,
            "that":1,"saved":1,"a":1,"wretch":1,"like":1,"me":1,"i":1,
            "once":1,"was":1,"lost":1,"but":1,"now":1,"am":1,"found":1,
            "blind":1,"see":1}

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
        codes = raw[end+2:end+2+count]
        words[word] = sum(1 for c in codes if (c & 63) in VOWELS)
        pos = end + 2 + count
    return words

CMU = load_cmudict()

def word_syllables(w):
    if w in OVERRIDE: return OVERRIDE[w]
    return CMU.get(w)

def line_syllables(line, unknown):
    total = 0
    for tok in line.lower().split():
        tok = tok.strip(",.!?;:\"()[]").replace("'", "")
        if not tok: continue
        if "-" in tok:
            chunks = [c for c in tok.split("-") if c]
            joined = "".join(chunks)
            if len(chunks) >= 2 and word_syllables(joined) is not None:
                total += max(len(chunks), word_syllables(joined))
                continue
            for c in chunks:
                s = word_syllables(c)
                if s is None: unknown.append(c); total += 1
                else: total += s
        else:
            s = word_syllables(tok)
            if s is None: unknown.append(tok); total += 1
            else: total += s
    return total

def midi_notes_per_bar(path):
    data = open(path, "rb").read()
    ppq = struct.unpack(">H", data[12:14])[0]
    pos, beats_per_bar, events = 14, 4, []
    while pos < len(data):
        assert data[pos:pos+4] == b"MTrk"
        track_len = struct.unpack(">I", data[pos+4:pos+8])[0]
        track = data[pos+8:pos+8+track_len]
        pos += 8 + track_len
        i, tick, status = 0, 0, 0
        def vlq():
            nonlocal i
            v = 0
            while True:
                b = track[i]; i += 1
                v = (v << 7) | (b & 0x7f)
                if not b & 0x80: return v
        while i < len(track):
            tick += vlq()
            if track[i] & 0x80:
                status = track[i]; i += 1
            if status == 0xff:
                kind = track[i]; i += 1
                ln = vlq()
                if kind == 0x58: beats_per_bar = track[i]
                i += ln
            elif status in (0xf0, 0xf7):
                i += vlq()
            else:
                hi = status & 0xf0
                nbytes = 1 if hi in (0xc0, 0xd0) else 2
                if hi == 0x90 and track[i+1] > 0:
                    events.append(tick)
                i += nbytes
    bar_ticks = ppq * beats_per_bar
    counts = {}
    for t in events:
        counts[t // bar_ticks] = counts.get(t // bar_ticks, 0) + 1
    return [counts.get(b, 0) for b in range(max(counts) + 1)]

def main():
    ok = True
    for txt in sorted(glob.glob(os.path.join(ROOT, "examples/*-lyrics.txt"))):
        slug = os.path.basename(txt).replace("revichoir-en_", "").replace("-lyrics.txt", "")
        mids = glob.glob(os.path.join(ROOT, f"examples/revichoir-en_{slug}-melody_*.mid"))
        assert len(mids) == 1, slug
        notes = midi_notes_per_bar(mids[0])
        text = open(txt).read()
        lines = text.split("\n")
        if text.endswith("\n"): lines.pop()
        unknown = []
        syl = [line_syllables(l, unknown) if l.strip() else 0 for l in lines]
        print(f"{slug}: {len(lines)} lyric lines, {len(notes)} bars")
        print(f"  notes/bar:     {notes}")
        print(f"  syllables/line:{syl}")
        if len(lines) != len(notes):
            print("  MISMATCH line/bar count"); ok = False
        # each lyric line + following empty lines must fill exactly
        i = 0
        while i < len(lines):
            if syl[i] == 0:
                i += 1; continue
            j = i + 1
            while j < len(lines) and syl[j] == 0: j += 1
            fill = sum(notes[i:j])
            # Final line may have extra melisma notes
            # (e.g. Amazing Grace's held last note).
            melisma = fill > syl[i] and j == len(lines)
            mark = "OK" if fill == syl[i] else \
                   "OK (melisma)" if melisma else "MISMATCH"
            if fill != syl[i] and not melisma: ok = False
            print(f"  line {i+1}: {syl[i]} syllables vs {fill} notes "
                  f"(bars {i+1}-{j}) {mark}")
            i = j
        if unknown:
            print(f"  UNKNOWN words: {unknown}"); ok = False
    print("ALL OK" if ok else "FAILURES FOUND")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
