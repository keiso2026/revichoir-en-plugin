#pragma once
#include <JuceHeader.h>
#include "PluginDSP.h"
#include "CmudictData.h"
#include <array>
#include <mutex>
#include <unordered_map>
#include <vector>

// =====================================================================
// ReviChoir EN simple lyrics mode (v1.1.0 trial; kana input
// added in v1.2.0 so playback-position behaviour can be checked
// in Japanese before the English dictionary grows).
//
// The keyswitch phoneme input of v1.0.x is retired: the user
// types lyrics and each melody note sings the next syllable.
// Simple rule (v1.4.0, user-approved): one text line = one
// bar. A lyric that crosses a bar line is written whole on
// its line and the next line is left empty; that empty
// line's bar sings the leftover syllables. At the head of a
// bar whose line has lyrics, singing always starts at that
// line's first syllable (leftovers are discarded). "|"
// from older lyrics is read as whitespace. The
// Since v1.7.0 the dictionary is the CMU Pronouncing
// Dictionary (CMUdict, BSD 2-clause; see CMUDICT-LICENSE.txt
// and CmudictData.h), embedded compressed. The 22 hand-made
// entries of the trial (Amazing Grace verse 1, incl. the
// weak forms of "the"/"a") stay as overrides so the initial
// lyrics keep their pronunciation. Unknown words sing a
// fallback "la" syllable and are listed for the editor to
// show.
//
// Hyphen manual split (v1.6.0, user request): a dictionary
// word written with hyphens ("gra-ce", "swee-t") is split
// into that many note assignments, so a one-syllable word's
// coda can be timed by its own note, Japanese-style. The
// split cuts the dictionary pronunciation at the vowel
// boundary: onset+vowel first, coda consonants last (with
// a short schwa so the fragment is audible). Auto Split
// (v1.9.0, toggle, default off) does the same cut without
// hyphens for a word-final syllable whose coda is a stop /
// affricate (p b t d k g ch j) or a consonant cluster, so
// "sweet" written plain takes a vowel note plus a coda
// fragment note. Since v1.10.0 it defaults ON and, with
// Portamento / Mono, is independent of presets. A single
// stretchable coda (ng, s, z, m,
// l, r, ...) is not split ("amazing" stays 3 syllables,
// "grace" stays 1); hyphenate by hand to split those.
// Only the word-final syllable is considered: an internal
// coda is already timed by the next syllable's note, and
// giving it a note of its own would break the word's
// rhythm. If the joined
// form is not in the dictionary ("grace-how"), the chunks
// keep the old behaviour and are looked up as separate
// words. A plain word is looked up whole and may carry
// several syllables (amazing = 3).
// =====================================================================
namespace keisoplug
{

struct LyricSyllable
{
    std::array<Cons, 3> onset {};
    int onsetCount = 0;
    int vowel = 5; // ah
    std::array<Cons, 3> coda {};
    int codaCount = 0;
    Cons glide = Cons::None; // y / w sung during the vowel
    juce::String word;       // source token (display)
    int wordIndex = 0;       // token index within the line
    bool unknown = false;
    // Hyphen-split coda fragment (v1.6.0): the coda
    // consonants sing as the onset over a short schwa
    // that decays quickly instead of sustaining, so the
    // fragment reads as the word-final consonant timed
    // by its own note ("gra-ce" -> /greI/ + /s/).
    bool shortVowel = false;
    // Stress gain from CMUdict (v1.7.0; widened in
    // v1.11.0 so unstressed syllables stop sounding like
    // full morae): primary 1.0, secondary 0.71 (-3 dB),
    // unstressed 0.53 (-5.5 dB; raised 1.5 dB after a
    // listening comparison found -7 dB buried weak
    // syllables under accompaniment). Applied as a direct
    // amplitude scale in the DSP (not via velocity, so
    // portamento slide time is unaffected). Hand-made
    // entries carry their own gains (weak "the"/"a"
    // etc.); kana / after-lyrics keep 1.0.
    float gain = 1.0f;
    // Vowel reduction toward schwa (v1.11.0): 0 = full
    // vowel, 1 = schwa formants. Unstressed CMUdict
    // syllables get 0.55, secondary stress 0.15.
    float reduction = 0.0f;
};

struct LyricLine
{
    std::vector<LyricSyllable> syllables;
};

struct ParsedLyrics
{
    // One text line = one bar (v1.4.0 simple rule): line i
    // belongs to the bar Start bar + i, empty lines included
    // (an empty line's bar sings the previous line's leftover
    // syllables). A single trailing newline is only a line
    // terminator; further trailing empty lines are real
    // carry-over bars. "|" from older lyrics is read as
    // whitespace and otherwise ignored.
    std::vector<LyricLine> lines;
    // Text line (0-based) of each line, for the editor's
    // playback follow-scroll and gutter highlight. With the
    // one-line-one-bar rule this is the identity mapping,
    // kept so the editor code does not special-case it.
    std::vector<int> sectionTextLines;
    juce::StringArray unknownWords;
};

// Vowel indices (SPEC 3.2 order): i ih eI eh ae ah aw oU uh oo u2 schwa
namespace lyricvowel
{
enum { I, IH, EI, EH, AE, AH, AW, OU, UH, OO, U2, SCHWA };
}

// What notes sing once the lyrics run out (v1.3.0, user
// request: do not jump back to the first lyric unless asked).
// Loop is the pre-v1.3.0 behaviour; LaLaLa is the default.
// Stored as non-parameter state beside the lyrics text; a
// state saved before v1.3.0 has no entry and reads as the
// default. The integer values are saved in projects, so do
// not reorder.
enum class AfterLyricsMode
{
    Loop = 0,    // wrap to the first line
    Silence = 1, // notes after the lyrics do not sound
    LaLaLa = 2,  // every later note sings the ra syllable
    DoReMi = 3   // do re mi fa so la shi, cycling
};
inline constexpr AfterLyricsMode defaultAfterLyricsMode =
    AfterLyricsMode::LaLaLa;
inline AfterLyricsMode afterLyricsModeFromInt (int value)
{
    return value >= 0 && value <= 3
        ? (AfterLyricsMode) value : defaultAfterLyricsMode;
}

// Syllable sung by the LaLaLa / DoReMi after-lyrics modes.
// index counts after-lyrics notes (chords count once); the
// do-re-mi cycle is do re mi fa so la shi (7), built from the
// same phoneme mapping as kana input (ra-row = English r,
// shi = sh, vowels a=ah e=eh i=i o=aw), and the word shown
// in the current-syllable display is the kana itself.
inline LyricSyllable afterLyricsSyllable (AfterLyricsMode mode, int index)
{
    namespace V = lyricvowel;
    struct Entry { Cons onset; int vowel; const char* word; };
    static const Entry doReMi[7] = {
        { Cons::D,  V::AW, "\xe3\x83\x89" },             // do
        { Cons::R,  V::EH, "\xe3\x83\xac" },             // re
        { Cons::M,  V::I,  "\xe3\x83\x9f" },             // mi
        { Cons::F,  V::AH, "\xe3\x83\x95\xe3\x82\xa1" }, // fa
        { Cons::S,  V::AW, "\xe3\x82\xbd" },             // so
        { Cons::R,  V::AH, "\xe3\x83\xa9" },             // la (ra)
        { Cons::SH, V::I,  "\xe3\x82\xb7" },             // shi
    };
    const Entry& e = mode == AfterLyricsMode::DoReMi
        ? doReMi[((index % 7) + 7) % 7]
        : doReMi[5]; // LaLaLa: the ra syllable every note
    LyricSyllable s;
    s.onset[0] = e.onset;
    s.onsetCount = 1;
    s.vowel = e.vowel;
    s.word = juce::String::fromUTF8 (e.word);
    s.wordIndex = index;
    return s;
}

inline juce::String defaultLyricsText()
{
    // Amazing Grace verse 1 (3/4), one line per bar.
    // "amazing" is written whole on the bar-1 line: its 3
    // syllables carry over bars 1-2 (pickup + bar 2), so
    // the bar-2 line is empty. Every later line is one bar
    // of two notes; the final "see" bar has an extra
    // melisma note.
    return "amazing\n"
           "\n"
           "grace how\n"
           "sweet the\n"
           "sound that\n"
           "saved a\n"
           "wretch like\n"
           "me I\n"
           "once was\n"
           "lost but\n"
           "now am\n"
           "found was\n"
           "blind but\n"
           "now I\n"
           "see";
}

namespace lyricdetail
{
struct DictSyllable
{
    Cons onset[3];
    int onsetCount;
    int vowel;
    Cons coda[3];
    int codaCount;
    Cons glide;
};
struct DictEntry
{
    const char* word;
    DictSyllable syllables[3];
    int syllableCount;
};

inline const DictEntry* dictionary (int& count)
{
    using C = Cons;
    namespace V = lyricvowel;
    // Hand-written table for the sample song only. the/a are the
    // weak forms (schwa), as sung.
    static const DictEntry table[] = {
        { "amazing", { { {}, 0, V::SCHWA, {}, 0, C::None },
                       { { C::M }, 1, V::EI, {}, 0, C::None },
                       { { C::Z }, 1, V::IH, { C::NG }, 1, C::None } }, 3 },
        { "grace",   { { { C::G, C::R }, 2, V::EI, { C::S }, 1, C::None } }, 1 },
        { "how",     { { { C::H }, 1, V::AH, {}, 0, C::W } }, 1 },
        { "sweet",   { { { C::S, C::W }, 2, V::I, { C::T }, 1, C::None } }, 1 },
        { "the",     { { { C::DH }, 1, V::SCHWA, {}, 0, C::None } }, 1 },
        { "sound",   { { { C::S }, 1, V::AH, { C::N, C::D }, 2, C::W } }, 1 },
        { "that",    { { { C::DH }, 1, V::AE, { C::T }, 1, C::None } }, 1 },
        { "saved",   { { { C::S }, 1, V::EI, { C::V, C::D }, 2, C::None } }, 1 },
        { "a",       { { {}, 0, V::SCHWA, {}, 0, C::None } }, 1 },
        { "wretch",  { { { C::R }, 1, V::EH, { C::CH }, 1, C::None } }, 1 },
        { "like",    { { { C::L }, 1, V::AH, { C::K }, 1, C::Y } }, 1 },
        { "me",      { { { C::M }, 1, V::I, {}, 0, C::None } }, 1 },
        { "i",       { { {}, 0, V::AH, {}, 0, C::Y } }, 1 },
        { "once",    { { { C::W }, 1, V::U2, { C::N, C::S }, 2, C::None } }, 1 },
        { "was",     { { { C::W }, 1, V::U2, { C::Z }, 1, C::None } }, 1 },
        { "lost",    { { { C::L }, 1, V::AW, { C::S, C::T }, 2, C::None } }, 1 },
        { "but",     { { { C::B }, 1, V::U2, { C::T }, 1, C::None } }, 1 },
        { "now",     { { { C::N }, 1, V::AH, {}, 0, C::W } }, 1 },
        { "am",      { { {}, 0, V::AE, { C::M }, 1, C::None } }, 1 },
        { "found",   { { { C::F }, 1, V::AH, { C::N, C::D }, 2, C::W } }, 1 },
        { "blind",   { { { C::B, C::L }, 2, V::AH, { C::N, C::D }, 2, C::Y } }, 1 },
        { "see",     { { { C::S }, 1, V::I, {}, 0, C::None } }, 1 },
    };
    count = (int) (sizeof (table) / sizeof (table[0]));
    return table;
}

inline const DictEntry* lookup (const juce::String& word)
{
    int count = 0;
    const auto* table = dictionary (count);
    for (int i = 0; i < count; ++i)
        if (word == table[i].word)
            return &table[i];
    return nullptr;
}

inline juce::String cleanToken (juce::String token)
{
    token = token.trim().toLowerCase();
    // Strip surrounding punctuation; keep internal hyphens and
    // apostrophes are dropped (don't -> dont, unknown for now).
    while (token.isNotEmpty()
           && juce::String (",.!?;:\"()[]").containsChar (token[0]))
        token = token.substring (1);
    while (token.isNotEmpty()
           && juce::String (",.!?;:\"()[]").containsChar (token[token.length() - 1]))
        token = token.dropLastCharacters (1);
    return token.removeCharacters ("'");
}

// -----------------------------------------------------------------
// CMUdict (v1.7.0): the CMU Pronouncing Dictionary, embedded
// zlib-compressed in CmudictData.h (generated by
// Tools/make_cmudict_data.py from the official distribution;
// BSD 2-clause, see CMUDICT-LICENSE.txt). One pronunciation
// per word: the first listed (variants like read(2) are not
// included). Decompressed once on first use into a hash map;
// a lookup is then a hash hit plus syllabification, so lyric
// parsing stays fast. The 22 hand-made entries above are
// checked first and act as overrides (weak forms etc.).
//
// ARPAbet -> existing phonemes: consonants map one to one
// (HH->H, JH->J); vowels IY->I, EY->EI, AA->AH, AO->AW,
// OW->OU, UW->OO, AH unstressed->schwa / stressed->U2,
// ER->U2 or schwa plus an r coda, AY/AW/OY->vowel + y/w
// glide. Syllabification: each vowel is a syllable nucleus;
// consonants between vowels go to the next onset as far as
// English onset clusters allow (onset maximization), the
// rest close the previous syllable. Onset/coda are capped
// at 3 consonants. Stress becomes a per-syllable gain
// (primary 1.0, secondary -3 dB, unstressed -5.5 dB) plus
// vowel reduction toward schwa when unstressed.
// -----------------------------------------------------------------
inline const std::unordered_map<std::string, std::string>& cmudictMap()
{
    static std::unordered_map<std::string, std::string> map;
    static std::once_flag once;
    std::call_once (once, []
    {
        juce::MemoryInputStream packed (cmudictData,
                                        sizeof (cmudictData), false);
        juce::GZIPDecompressorInputStream unzip (&packed, false);
        juce::MemoryBlock raw;
        unzip.readIntoMemoryBlock (raw);
        const auto* bytes = (const char*) raw.getData();
        const size_t size = raw.getSize();
        map.reserve (cmudictWordCount * 2);
        size_t pos = 0;
        while (pos < size)
        {
            const size_t wordEnd = std::char_traits<char>::length (bytes + pos);
            std::string word (bytes + pos, wordEnd);
            pos += wordEnd + 1;
            const auto count = (size_t) (unsigned char) bytes[pos++];
            map.emplace (std::move (word),
                         std::string (bytes + pos, count));
            pos += count;
        }
    });
    return map;
}

inline int cmudictLoadedWordCount()
{
    return (int) cmudictMap().size();
}

namespace cmuarpabet
{
// Phoneme codes, fixed order shared with the generator.
enum
{
    AA, AE, AH, AO, AW, AY, B, CH, D, DH, EH, ER, EY, F, G, HH,
    IH, IY, JH, K, L, M, N, NG, OW, OY, P, R, S, SH, T, TH,
    UH, UW, V, W, Y, Z, ZH
};
inline bool isVowel (int code)
{
    switch (code)
    {
        case AA: case AE: case AH: case AO: case AW: case AY:
        case EH: case ER: case EY: case IH: case IY: case OW:
        case OY: case UH: case UW: return true;
        default: return false;
    }
}
inline Cons consOf (int code)
{
    using C = Cons;
    switch (code)
    {
        case B: return C::B; case CH: return C::CH; case D: return C::D;
        case DH: return C::DH; case F: return C::F; case G: return C::G;
        case HH: return C::H; case JH: return C::J; case K: return C::K;
        case L: return C::L; case M: return C::M; case N: return C::N;
        case NG: return C::NG; case P: return C::P; case R: return C::R;
        case S: return C::S; case SH: return C::SH; case T: return C::T;
        case TH: return C::TH; case V: return C::V; case W: return C::W;
        case Y: return C::Y; case Z: return C::Z; case ZH: return C::ZH;
        default: return C::None;
    }
}
inline bool isStopOrFricative (int code)
{
    switch (code)
    {
        case P: case B: case T: case D: case K: case G:
        case F: case V: case TH: case SH: case CH: case JH:
            return true;
        default: return false;
    }
}
// Can these consonant codes form an English syllable onset?
inline bool legalOnset (const int* codes, int count)
{
    if (count <= 0) return true;
    if (count == 1) return codes[0] != NG;
    if (count == 2)
    {
        const int a = codes[0], b = codes[1];
        if (b == R || b == L || b == W || b == Y)
            return isStopOrFricative (a) || a == S;
        if (a == S)
            return b == P || b == T || b == K || b == M || b == N;
        return false;
    }
    if (count == 3)
    {
        return codes[0] == S
            && (codes[1] == P || codes[1] == T || codes[1] == K)
            && (codes[2] == R || codes[2] == L
                || codes[2] == W || codes[2] == Y);
    }
    return false;
}
} // namespace cmuarpabet

// Syllables for a CMUdict word; empty when not in CMUdict.
// word/wordIndex are left for the caller to fill.
inline std::vector<LyricSyllable> cmudictSyllables (const juce::String& word)
{
    namespace A = cmuarpabet;
    namespace V = lyricvowel;
    std::vector<LyricSyllable> out;
    const auto& map = cmudictMap();
    const auto it = map.find (word.toStdString());
    if (it == map.end())
        return out;
    struct Ph { int code; int stress; };
    std::vector<Ph> ph;
    for (const unsigned char b : it->second)
        ph.push_back ({ b & 63, b >> 6 });
    std::vector<int> vowels;
    for (int i = 0; i < (int) ph.size(); ++i)
        if (A::isVowel (ph[(size_t) i].code))
            vowels.push_back (i);
    if (vowels.empty())
        return out;
    // Consonant run boundaries: syllable k spans
    // [start_k, vowel_k] onset + vowel + coda up to start_{k+1}.
    const int n = (int) vowels.size();
    std::vector<int> starts ((size_t) n, 0);
    for (int k = 1; k < n; ++k)
    {
        const int runBegin = vowels[(size_t) k - 1] + 1;
        const int runEnd = vowels[(size_t) k]; // exclusive
        int onset = 0;
        for (int take = juce::jmin (3, runEnd - runBegin); take > 0; --take)
        {
            int codes[3];
            for (int j = 0; j < take; ++j)
                codes[j] = ph[(size_t) (runEnd - take + j)].code;
            if (A::legalOnset (codes, take))
            {
                onset = take;
                break;
            }
        }
        starts[(size_t) k] = runEnd - onset;
    }
    for (int k = 0; k < n; ++k)
    {
        const int vIdx = vowels[(size_t) k];
        const int start = starts[(size_t) k];
        const int end = k + 1 < n ? starts[(size_t) k + 1]
                                  : (int) ph.size();
        LyricSyllable s;
        // Onset: keep the last 3 consonants before the vowel.
        const int onsetBegin = juce::jmax (start, vIdx - 3);
        for (int i = onsetBegin; i < vIdx; ++i)
        {
            auto c = A::consOf (ph[(size_t) i].code);
            if (c == Cons::NG) c = Cons::N; // no ng onset
            s.onset[(size_t) s.onsetCount++] = c;
        }
        const int code = ph[(size_t) vIdx].code;
        const int stress = ph[(size_t) vIdx].stress;
        s.gain = stress == 1 ? 1.0f : stress == 2 ? 0.71f : 0.53f;
        s.reduction = stress == 1 ? 0.0f
                    : stress == 2 ? 0.15f : 0.55f;
        bool erCoda = false;
        switch (code)
        {
            case A::IY: s.vowel = V::I; break;
            case A::IH: s.vowel = V::IH; break;
            case A::EY: s.vowel = V::EI; break;
            case A::EH: s.vowel = V::EH; break;
            case A::AE: s.vowel = V::AE; break;
            case A::AA: s.vowel = V::AH; break;
            case A::AO: s.vowel = V::AW; break;
            case A::OW: s.vowel = V::OU; break;
            case A::UH: s.vowel = V::UH; break;
            case A::UW: s.vowel = V::OO; break;
            case A::AH: s.vowel = stress == 0 ? V::SCHWA : V::U2; break;
            case A::ER:
                s.vowel = stress == 0 ? V::SCHWA : V::U2;
                erCoda = true;
                break;
            case A::AY: s.vowel = V::AH; s.glide = Cons::Y; break;
            case A::AW: s.vowel = V::AH; s.glide = Cons::W; break;
            case A::OY: s.vowel = V::AW; s.glide = Cons::Y; break;
            default: s.vowel = V::AH; break;
        }
        if (erCoda)
            s.coda[(size_t) s.codaCount++] = Cons::R;
        for (int i = vIdx + 1; i < end && s.codaCount < 3; ++i)
            s.coda[(size_t) s.codaCount++] =
                A::consOf (ph[(size_t) i].code);
        out.push_back (s);
    }
    return out;
}

// Pronunciation of a word: hand-made override first, then
// CMUdict. Empty when unknown. word/wordIndex unset.
inline std::vector<LyricSyllable> wordSyllables (const juce::String& word)
{
    if (const auto* entry = lookup (word))
    {
        std::vector<LyricSyllable> out;
        for (int i = 0; i < entry->syllableCount; ++i)
        {
            const auto& d = entry->syllables[i];
            LyricSyllable s;
            s.onsetCount = d.onsetCount;
            for (int j = 0; j < d.onsetCount; ++j)
                s.onset[(size_t) j] = d.onset[j];
            s.vowel = d.vowel;
            s.codaCount = d.codaCount;
            for (int j = 0; j < d.codaCount; ++j)
                s.coda[(size_t) j] = d.coda[j];
            s.glide = d.glide;
            out.push_back (s);
        }
        // Hand-made entries carry stress too (v1.11.0):
        // before this they all sang at gain 1.0, so the
        // weak forms "the"/"a" were as loud as "grace".
        if (word == "amazing" && out.size() == 3)
        {
            out[0].gain = 0.53f;                    // a-
            out[2].gain = 0.53f;                    // -zing
            out[2].reduction = 0.55f;
        }
        else if (word == "the" || word == "a")
            out[0].gain = 0.47f;                    // weak forms (-6.5 dB)
        else if (word == "was")
        {
            out[0].gain = 0.73f;
            out[0].reduction = 0.40f;
        }
        else if (word == "but" || word == "am")
        {
            out[0].gain = 0.78f;
            out[0].reduction = 0.30f;
        }
        else if (word == "that")
            out[0].gain = 0.80f;
        return out;
    }
    return cmudictSyllables (word);
}

inline void appendWordSyllables (LyricLine& line,
                                 const std::vector<LyricSyllable>& base,
                                 const juce::String& word, int wordIndex)
{
    for (auto s : base)
    {
        s.word = word;
        s.wordIndex = wordIndex;
        line.syllables.push_back (s);
    }
}

inline void appendSyllables (LyricLine& line, const DictEntry& entry,
                             const juce::String& word, int wordIndex)
{
    for (int i = 0; i < entry.syllableCount; ++i)
    {
        const auto& d = entry.syllables[i];
        LyricSyllable s;
        s.onsetCount = d.onsetCount;
        for (int j = 0; j < d.onsetCount; ++j) s.onset[(size_t) j] = d.onset[j];
        s.vowel = d.vowel;
        s.codaCount = d.codaCount;
        for (int j = 0; j < d.codaCount; ++j) s.coda[(size_t) j] = d.coda[j];
        s.glide = d.glide;
        s.word = word;
        s.wordIndex = wordIndex;
        line.syllables.push_back (s);
    }
}

inline void appendFallback (LyricLine& line, const juce::String& word,
                            int wordIndex)
{
    LyricSyllable s;
    s.onset[0] = Cons::L;
    s.onsetCount = 1;
    s.vowel = lyricvowel::AH;
    s.word = word;
    s.wordIndex = wordIndex;
    s.unknown = true;
    line.syllables.push_back (s);
}

// Hyphen manual split of a dictionary word (v1.6.0).
// fragments = number of hyphen chunks, chunkTexts their
// spellings (display only; the pronunciation always comes
// from the dictionary entry, cut at vowel boundaries):
// - fragments == syllables: one fragment per syllable
//   ("a-ma-zing").
// - fragments > syllables: the extra cuts split syllables
//   further, applied from the last syllable backwards
//   (the common case is timing the word-final coda:
//   "a-ma-zi-ng"). A syllable cut into k pieces sings
//   onset+vowel, then vowel repeats, then the coda
//   consonants over a short schwa ("g-ra-ce" = /greI/
//   + /eI/ + /s/). A syllable with no coda repeats its
//   vowel, or sings its y/w glide as the last fragment
//   ("ho-w" = /haU/ + /w/).
// - fragments < syllables: the hyphens are ignored and
//   the word sings its natural syllables ("a-mazing"
//   still takes 3 notes), so writing fewer cuts than
//   syllables never merges syllables onto one note.
// All fragments share the word's wordIndex, so the
// >300 ms gap skip stays word-unit: a gap mid-word skips
// the remaining fragments to the next word, exactly as
// with a multi-syllable word.
inline void appendSplitSyllables (LyricLine& line,
                                  const std::vector<LyricSyllable>& base,
                                  const juce::String& wholeWord,
                                  const juce::StringArray& chunks,
                                  int wordIndex)
{
    const int fragments = chunks.size();
    const int syllables = (int) base.size();
    auto baseSyllable = [&] (int i, const juce::String& display)
    {
        auto s = base[(size_t) i];
        s.word = display;
        s.wordIndex = wordIndex;
        return s;
    };
    if (fragments <= syllables)
    {
        // One fragment per syllable; fewer fragments than
        // syllables ignores the hyphens (see above). The
        // display word is the chunk when counts match.
        for (int i = 0; i < syllables; ++i)
            line.syllables.push_back (baseSyllable (
                i, fragments == syllables ? chunks[i] : wholeWord));
        return;
    }
    // Pieces per syllable: 1 each, extras from the last
    // syllable backwards, cycling if there are many.
    std::vector<int> pieces ((size_t) syllables, 1);
    for (int extra = fragments - syllables, k = 0; extra > 0; --extra, ++k)
        pieces[(size_t) (syllables - 1 - (k % syllables))]++;
    int chunkIndex = 0;
    for (int i = 0; i < syllables; ++i)
    {
        const auto& d = base[(size_t) i];
        const int k = pieces[(size_t) i];
        for (int piece = 0; piece < k; ++piece)
        {
            const auto display = chunks[chunkIndex++];
            if (k == 1)
            {
                line.syllables.push_back (baseSyllable (i, display));
            }
            else if (piece == 0)
            {
                // Onset + vowel; the coda moves to the
                // last piece. The glide stays here unless
                // it is the only thing the last piece has.
                auto s = baseSyllable (i, display);
                s.codaCount = 0;
                if (d.codaCount == 0)
                    s.glide = Cons::None;
                line.syllables.push_back (s);
            }
            else if (piece < k - 1)
            {
                // Vowel repeat ("g-ra-ce" middle piece).
                LyricSyllable s;
                s.vowel = d.vowel;
                s.word = display;
                s.wordIndex = wordIndex;
                s.gain = d.gain;
                s.reduction = d.reduction;
                line.syllables.push_back (s);
            }
            else
            {
                // Last piece: coda consonants (or the
                // glide) over a short schwa. With neither,
                // repeat the vowel.
                LyricSyllable s;
                s.word = display;
                s.wordIndex = wordIndex;
                s.gain = d.gain;
                if (d.codaCount > 0)
                {
                    s.onsetCount = d.codaCount;
                    for (int j = 0; j < d.codaCount; ++j)
                        s.onset[(size_t) j] = d.coda[j];
                    s.vowel = lyricvowel::SCHWA;
                    s.shortVowel = true;
                }
                else if (d.glide != Cons::None)
                {
                    s.onset[0] = d.glide;
                    s.onsetCount = 1;
                    s.vowel = lyricvowel::SCHWA;
                    s.shortVowel = true;
                }
                else
                {
                    s.vowel = d.vowel;
                }
                line.syllables.push_back (s);
            }
        }
    }
}


// -----------------------------------------------------------------
// Auto Split (v1.9.0): see the file header. The display
// spelling of the two fragments is a heuristic cut of the
// written word (display only; pronunciation always comes
// from the dictionary): drop a silent final "e", then move
// as many trailing consonant letters (digraphs ch/sh/ng/th
// count as one) as the coda has consonants to the fragment,
// keeping the silent "e" with the fragment when there was
// one ("sweet" -> swee/t, "sound" -> sou/nd, "like" ->
// li/ke, "wretch" -> wre/tch). When the spelling does not
// cooperate the whole word is shown for both fragments.
// -----------------------------------------------------------------
inline bool autoSplitCoda (const LyricSyllable& s)
{
    if (s.codaCount >= 2)
        return true; // consonant cluster
    if (s.codaCount != 1)
        return false;
    switch (s.coda[0])
    {
        case Cons::P: case Cons::B: case Cons::T: case Cons::D:
        case Cons::K: case Cons::G: case Cons::CH: case Cons::J:
            return true; // stop / affricate: cannot stretch
        default:
            return false; // stretchable single coda
    }
}

inline void appendAutoSplitWord (LyricLine& line,
                                 const std::vector<LyricSyllable>& base,
                                 const juce::String& word, int wordIndex)
{
    if (base.empty() || ! autoSplitCoda (base.back()))
    {
        appendWordSyllables (line, base, word, wordIndex);
        return;
    }
    // Display cut (heuristic, see above).
    juce::String head = word, tail;
    {
        auto w = word;
        juce::String silentE;
        if (w.length() > 2 && w.endsWithChar ('e')
            && ! juce::String ("aeiou").containsChar (w[w.length() - 2]))
        {
            silentE = "e";
            w = w.dropLastCharacters (1);
        }
        int need = base.back().codaCount;
        int cut = w.length();
        while (need > 0 && cut > 0)
        {
            if (cut >= 3)
            {
                const auto trio = w.substring (cut - 3, cut);
                if (trio == "tch" || trio == "dge")
                {
                    cut -= 3;
                    --need;
                    continue;
                }
            }
            if (cut >= 2)
            {
                const auto pair = w.substring (cut - 2, cut);
                if (pair == "ch" || pair == "sh" || pair == "ng"
                    || pair == "th" || pair == "ck")
                {
                    cut -= 2;
                    --need;
                    continue;
                }
            }
            if (juce::String ("aeiouy").containsChar (w[cut - 1]))
                break;
            --cut;
            --need;
        }
        if (need == 0 && cut > 0 && cut < w.length())
        {
            head = w.substring (0, cut);
            tail = w.substring (cut) + silentE;
        }
    }
    for (size_t i = 0; i + 1 < base.size(); ++i)
    {
        auto s = base[i];
        s.word = word;
        s.wordIndex = wordIndex;
        line.syllables.push_back (s);
    }
    // Vowel part: onset + vowel (+ glide); coda moves out.
    auto vowelPart = base.back();
    vowelPart.codaCount = 0;
    vowelPart.word = head;
    vowelPart.wordIndex = wordIndex;
    line.syllables.push_back (vowelPart);
    // Coda fragment: same handling as the hyphen split's
    // last piece (coda consonants over a short schwa).
    LyricSyllable frag;
    frag.onsetCount = base.back().codaCount;
    for (int j = 0; j < frag.onsetCount; ++j)
        frag.onset[(size_t) j] = base.back().coda[j];
    frag.vowel = lyricvowel::SCHWA;
    frag.shortVowel = true;
    frag.gain = base.back().gain;
    frag.word = tail.isNotEmpty() ? tail : word;
    frag.wordIndex = wordIndex; // gap skip stays word-unit
    line.syllables.push_back (frag);
}

// -----------------------------------------------------------------
// Kana input (v1.2.0): hiragana / katakana, one mora = one
// syllable, mixed freely with English words. Pronunciation is
// mapped onto the existing English phoneme set (approximations):
// vowels a=ah i=i u=oo e=eh o=aw; ra-row = English r; shi=sh,
// chi=ch, tsu=t+s, ji=j, fu=f, wo=o, ha=ha, he=he (particle
// readings wa/e are NOT applied, so each kana reads as written).
// Yoon (kya/shu/cho...) is one mora; small-vowel combos
// (fa/ti/we...) override the vowel. Sokuon (small tsu) does not
// consume a note: it closes the previous syllable with the next
// consonant (geminate). Moraic n does not consume a note either:
// it becomes an "ng" coda on the previous syllable. The long
// mark (choon) does not consume a note; the vowel already
// sustains until note-off. Each mora gets its own word index,
// so the >300 ms gap word-skip never skips inside kana text:
// notes always advance one mora, which is what makes kana
// handy for checking playback position.
// -----------------------------------------------------------------
inline bool isKanaChar (juce::juce_wchar c)
{
    return (c >= 0x3041 && c <= 0x3096)      // hiragana
        || (c >= 0x30A1 && c <= 0x30F6)      // katakana
        || c == 0x30FC;                      // long mark
}

inline juce::juce_wchar toHiragana (juce::juce_wchar c)
{
    if (c >= 0x30A1 && c <= 0x30F6)
        c = (juce::juce_wchar) (c - 0x60);
    if (c == 0x3095) return 0x304B; // small ka -> ka
    if (c == 0x3096) return 0x3051; // small ke -> ke
    return c;
}

struct KanaBase
{
    Cons onset[2];
    int onsetCount;
    int vowel;
    bool iColumn; // can take yoon (small ya/yu/yo)
};

inline bool kanaBase (juce::juce_wchar c, KanaBase& out)
{
    using C = Cons;
    namespace V = lyricvowel;
    auto set = [&] (Cons o, int vowel, bool iCol = false)
    { out = { { o, C::None }, o == C::None ? 0 : 1, vowel, iCol }; return true; };
    switch (c)
    {
        case 0x3042: return set (C::None, V::AH); // a
        case 0x3044: return set (C::None, V::I, true); // i
        case 0x3046: return set (C::None, V::OO); // u
        case 0x3048: return set (C::None, V::EH); // e
        case 0x304A: return set (C::None, V::AW); // o
        case 0x304B: return set (C::K, V::AH); case 0x304D: return set (C::K, V::I, true);
        case 0x304F: return set (C::K, V::OO); case 0x3051: return set (C::K, V::EH);
        case 0x3053: return set (C::K, V::AW);
        case 0x304C: return set (C::G, V::AH); case 0x304E: return set (C::G, V::I, true);
        case 0x3050: return set (C::G, V::OO); case 0x3052: return set (C::G, V::EH);
        case 0x3054: return set (C::G, V::AW);
        case 0x3055: return set (C::S, V::AH); case 0x3057: return set (C::SH, V::I, true);
        case 0x3059: return set (C::S, V::OO); case 0x305B: return set (C::S, V::EH);
        case 0x305D: return set (C::S, V::AW);
        case 0x3056: return set (C::Z, V::AH); case 0x3058: return set (C::J, V::I, true);
        case 0x305A: return set (C::Z, V::OO); case 0x305C: return set (C::Z, V::EH);
        case 0x305E: return set (C::Z, V::AW);
        case 0x305F: return set (C::T, V::AH); case 0x3061: return set (C::CH, V::I, true);
        case 0x3064: out = { { C::T, C::S }, 2, V::OO, false }; return true; // tsu
        case 0x3066: return set (C::T, V::EH); case 0x3068: return set (C::T, V::AW);
        case 0x3060: return set (C::D, V::AH); case 0x3062: return set (C::J, V::I, true);
        case 0x3065: return set (C::Z, V::OO); case 0x3067: return set (C::D, V::EH);
        case 0x3069: return set (C::D, V::AW);
        case 0x306A: return set (C::N, V::AH); case 0x306B: return set (C::N, V::I, true);
        case 0x306C: return set (C::N, V::OO); case 0x306D: return set (C::N, V::EH);
        case 0x306E: return set (C::N, V::AW);
        case 0x306F: return set (C::H, V::AH); case 0x3072: return set (C::H, V::I, true);
        case 0x3075: return set (C::F, V::OO); case 0x3078: return set (C::H, V::EH);
        case 0x307B: return set (C::H, V::AW);
        case 0x3070: return set (C::B, V::AH); case 0x3073: return set (C::B, V::I, true);
        case 0x3076: return set (C::B, V::OO); case 0x3079: return set (C::B, V::EH);
        case 0x307C: return set (C::B, V::AW);
        case 0x3071: return set (C::P, V::AH); case 0x3074: return set (C::P, V::I, true);
        case 0x3077: return set (C::P, V::OO); case 0x307A: return set (C::P, V::EH);
        case 0x307D: return set (C::P, V::AW);
        case 0x307E: return set (C::M, V::AH); case 0x307F: return set (C::M, V::I, true);
        case 0x3080: return set (C::M, V::OO); case 0x3081: return set (C::M, V::EH);
        case 0x3082: return set (C::M, V::AW);
        case 0x3084: return set (C::Y, V::AH); case 0x3086: return set (C::Y, V::OO);
        case 0x3088: return set (C::Y, V::AW);
        case 0x3089: return set (C::R, V::AH); case 0x308A: return set (C::R, V::I, true);
        case 0x308B: return set (C::R, V::OO); case 0x308C: return set (C::R, V::EH);
        case 0x308D: return set (C::R, V::AW);
        case 0x308F: return set (C::W, V::AH); case 0x3090: return set (C::W, V::I);
        case 0x3091: return set (C::W, V::EH); case 0x3092: return set (C::None, V::AW);
        case 0x3094: return set (C::V, V::OO); // vu
        // Small vowels / small ya-yu-yo standing alone.
        case 0x3041: return set (C::None, V::AH); case 0x3043: return set (C::None, V::I);
        case 0x3045: return set (C::None, V::OO); case 0x3047: return set (C::None, V::EH);
        case 0x3049: return set (C::None, V::AW);
        case 0x3083: return set (C::Y, V::AH); case 0x3085: return set (C::Y, V::OO);
        case 0x3087: return set (C::Y, V::AW);
        default: return false;
    }
}

inline int smallVowelOf (juce::juce_wchar c)
{
    namespace V = lyricvowel;
    switch (c)
    {
        case 0x3041: return V::AH; case 0x3043: return V::I;
        case 0x3045: return V::OO; case 0x3047: return V::EH;
        case 0x3049: return V::AW;
        default: return -1;
    }
}

// Appends the syllables of one kana run. wordIndex advances by
// one per mora (see the gap-skip note above).
inline void appendKanaRun (LyricLine& line, const juce::String& run,
                           int& wordIndex)
{
    std::vector<juce::juce_wchar> chars;
    for (auto p = run.getCharPointer(); ! p.isEmpty();)
        chars.push_back (toHiragana (p.getAndAdvance()));
    bool geminate = false;
    juce::String geminateMark;
    auto lastKanaSyllable = [&] () -> LyricSyllable*
    {
        return line.syllables.empty() ? nullptr : &line.syllables.back();
    };
    for (size_t i = 0; i < chars.size(); ++i)
    {
        const auto c = chars[i];
        if (c == 0x3063) // small tsu: closure, no note consumed
        {
            geminate = true;
            geminateMark = juce::String::charToString (run[i < run.length()
                ? (int) i : run.length() - 1]);
            continue;
        }
        if (c == 0x3093) // moraic n: "ng" coda, no note consumed
        {
            if (auto* prev = lastKanaSyllable())
            {
                if (prev->codaCount < 3)
                    prev->coda[(size_t) prev->codaCount++] = Cons::NG;
                prev->word += juce::String::charToString (
                    run[(int) juce::jmin (i, (size_t) run.length() - 1)]);
            }
            else
            {
                LyricSyllable s;
                s.vowel = lyricvowel::SCHWA;
                s.coda[0] = Cons::NG;
                s.codaCount = 1;
                s.word = juce::String::charToString (run[(int) i]);
                s.wordIndex = wordIndex++;
                line.syllables.push_back (s);
            }
            geminate = false;
            continue;
        }
        if (c == 0x30FC) // long mark: no note consumed
        {
            if (auto* prev = lastKanaSyllable())
                prev->word += juce::String::charToString (c);
            else
            {
                LyricSyllable s;
                s.vowel = lyricvowel::AH;
                s.word = juce::String::charToString (c);
                s.wordIndex = wordIndex++;
                line.syllables.push_back (s);
            }
            continue;
        }
        KanaBase base;
        if (! kanaBase (c, base))
            continue; // unsupported kana (iteration marks etc.): skip
        juce::String display = juce::String::charToString (
            run[(int) juce::jmin (i, (size_t) run.length() - 1)]);
        int vowel = base.vowel;
        std::array<Cons, 3> onset {};
        int onsetCount = 0;
        for (int j = 0; j < base.onsetCount; ++j)
            onset[(size_t) onsetCount++] = base.onset[j];
        // Yoon / small-vowel combination with the next kana.
        if (i + 1 < chars.size())
        {
            const auto next = chars[i + 1];
            const bool smallY = next == 0x3083 || next == 0x3085
                             || next == 0x3087;
            if (smallY && base.iColumn)
            {
                vowel = next == 0x3083 ? lyricvowel::AH
                      : next == 0x3085 ? lyricvowel::OO : lyricvowel::AW;
                const auto o0 = onsetCount > 0 ? onset[0] : Cons::None;
                if (o0 != Cons::SH && o0 != Cons::CH && o0 != Cons::J
                    && onsetCount < 3)
                    onset[(size_t) onsetCount++] = Cons::Y;
                display += juce::String::charToString (
                    run[(int) juce::jmin (i + 1, (size_t) run.length() - 1)]);
                ++i;
            }
            else if (smallVowelOf (next) >= 0
                     && base.vowel != smallVowelOf (next))
            {
                vowel = smallVowelOf (next);
                // wi/we/wo and ye gain their glide onset.
                if (onsetCount == 0 && c == 0x3046)
                    onset[(size_t) onsetCount++] = Cons::W;
                else if (onsetCount == 0 && c == 0x3044)
                    onset[(size_t) onsetCount++] = Cons::Y;
                display += juce::String::charToString (
                    run[(int) juce::jmin (i + 1, (size_t) run.length() - 1)]);
                ++i;
            }
        }
        if (geminate)
        {
            // Close the previous syllable with this consonant.
            if (auto* prev = lastKanaSyllable())
            {
                const auto o0 = onsetCount > 0 ? onset[0] : Cons::T;
                if (prev->codaCount < 3)
                    prev->coda[(size_t) prev->codaCount++] = o0;
            }
            display = geminateMark + display;
            geminate = false;
        }
        LyricSyllable s;
        s.onset = onset;
        s.onsetCount = onsetCount;
        s.vowel = vowel;
        s.word = display;
        s.wordIndex = wordIndex++;
        line.syllables.push_back (s);
    }
    if (geminate)
    {
        // Trailing small tsu: close the last syllable with t.
        if (auto* prev = lastKanaSyllable())
            if (prev->codaCount < 3)
                prev->coda[(size_t) prev->codaCount++] = Cons::T;
    }
}
} // namespace lyricdetail

// autoSplit (v1.9.0): when true, plain dictionary words
// whose final syllable ends in a stop/affricate or a
// consonant cluster gain a coda fragment note (see
// appendAutoSplitWord). Hyphenated words, kana and
// unknown words are unaffected either way.
inline ParsedLyrics parseLyrics (const juce::String& textIn,
                                 bool autoSplit = false)
{
    ParsedLyrics parsed;
    // "|" is retired (v1.4.0): read it as whitespace so
    // lyrics written for the old "|" rule still sing,
    // line by line, instead of breaking.
    const auto text = textIn.replace ("|", " ");
    // One text line = one bar. Split into lines, keeping
    // empty lines (intro / carry-over bars); a single
    // trailing newline is only a terminator, further
    // trailing empty lines are real bars.
    std::vector<juce::String> lineTexts;
    {
        int start = 0;
        for (int i = 0; i <= text.length(); ++i)
        {
            if (i == text.length() || text[i] == '\n')
            {
                auto seg = text.substring (start, i);
                if (seg.endsWithChar ('\r'))
                    seg = seg.dropLastCharacters (1); // CRLF
                lineTexts.push_back (seg);
                start = i + 1;
            }
        }
        if (text.endsWithChar ('\n') && lineTexts.size() > 1)
            lineTexts.pop_back(); // terminator, not a bar
    }
    for (const auto& lineText : lineTexts)
    {
        LyricLine line;
        auto tokens = juce::StringArray::fromTokens (lineText, " \t\r\n", "");
        tokens.removeEmptyStrings();
        int wordIndex = 0;
        for (const auto& raw : tokens)
        {
            const auto token = lyricdetail::cleanToken (raw);
            if (token.isEmpty())
                continue;
            // Split into kana / non-kana runs so English and
            // kana can mix with or without spaces between them.
            std::vector<juce::String> runs;
            std::vector<bool> runIsKana;
            for (auto p = token.getCharPointer(); ! p.isEmpty();)
            {
                const auto c = p.getAndAdvance();
                const bool kana = lyricdetail::isKanaChar (c);
                if (runs.empty() || runIsKana.back() != kana)
                {
                    runs.push_back (juce::String());
                    runIsKana.push_back (kana);
                }
                runs.back() += juce::String::charToString (c);
            }
            for (size_t r = 0; r < runs.size(); ++r)
            {
                const auto& part = runs[r];
                if (runIsKana[r])
                {
                    lyricdetail::appendKanaRun (line, part, wordIndex);
                    continue;
                }
                if (part.containsChar ('-'))
                {
                    auto chunks = juce::StringArray::fromTokens (part, "-", "");
                    chunks.removeEmptyStrings();
                    // Hyphen manual split (v1.6.0): when the
                    // joined form is a dictionary word, the
                    // hyphens cut that word into fragments
                    // ("gra-ce"). Otherwise the old rule
                    // stands: each chunk is looked up as a
                    // word of its own ("grace-how", unknown
                    // words fall back per chunk), so lyrics
                    // written before v1.6.0 sing unchanged.
                    const auto joined = part.removeCharacters ("-");
                    const auto joinedBase = chunks.size() >= 2
                        ? lyricdetail::wordSyllables (joined)
                        : std::vector<LyricSyllable> {};
                    if (! joinedBase.empty())
                    {
                        lyricdetail::appendSplitSyllables (
                            line, joinedBase, joined, chunks, wordIndex);
                    }
                    else
                    {
                        for (const auto& chunk : chunks)
                        {
                            const auto base = lyricdetail::wordSyllables (chunk);
                            if (! base.empty())
                                lyricdetail::appendWordSyllables (line, base, part, wordIndex);
                            else
                            {
                                lyricdetail::appendFallback (line, part, wordIndex);
                                parsed.unknownWords.addIfNotAlreadyThere (chunk);
                            }
                        }
                    }
                }
                else if (const auto base = lyricdetail::wordSyllables (part);
                         ! base.empty())
                {
                    if (autoSplit)
                        lyricdetail::appendAutoSplitWord (line, base, part,
                                                          wordIndex);
                    else
                        lyricdetail::appendWordSyllables (line, base, part,
                                                          wordIndex);
                }
                else if (part.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789"))
                {
                    lyricdetail::appendFallback (line, part, wordIndex);
                    parsed.unknownWords.addIfNotAlreadyThere (part);
                }
                else
                {
                    continue; // punctuation-only run: ignore
                }
                ++wordIndex;
            }
        }
        parsed.sectionTextLines.push_back ((int) parsed.lines.size());
        parsed.lines.push_back (std::move (line));
    }
    if (parsed.lines.empty())
    {
        parsed.lines.push_back (LyricLine {});
        parsed.sectionTextLines.push_back (0);
    }
    return parsed;
}

// Bar number of each TEXT line, for the editor gutter:
// Start bar + line index, empty lines included. With the
// one-line-one-bar rule (v1.4.0) this is the actual bar
// each line belongs to, not just a display number.
inline std::vector<int> lyricLineStartBars (const juce::String& text,
                                            int startBar)
{
    std::vector<int> bars;
    int line = 0;
    bars.push_back (startBar);
    for (auto ptr = text.getCharPointer(); ! ptr.isEmpty();)
        if (ptr.getAndAdvance() == '\n')
            bars.push_back (startBar + ++line);
    return bars;
}

// Syllable (= note) count of each parsed line, for the
// editor's right-edge display (v1.10.0): how many melody
// notes that bar needs under the current Auto Split
// setting. An empty (carry-over / intro) line counts 0;
// the editor shows "-" for it, since its bar sings the
// previous line's leftover, not a fixed number of its
// own. After-lyrics notes are not part of any line.
inline std::vector<int> lyricLineSyllableCounts (
    const ParsedLyrics& parsed)
{
    std::vector<int> counts;
    counts.reserve (parsed.lines.size());
    for (const auto& line : parsed.lines)
        counts.push_back ((int) line.syllables.size());
    return counts;
}

// Mid-bar playback start (v1.4.0, user request): when
// playback (or a loop fold-back / seek) starts in the
// middle of a bar, singing that bar's line from its
// first syllable misaligns every following syllable, so
// the plugin stays silent for the rest of the bar and
// starts at the next bar head instead. The tolerance
// absorbs a host reporting the first block a little past
// the bar head: 0.1 beat is 50 ms at 120 BPM, well above
// one 512-1024 sample block's advance at ordinary tempos
// and buffer sizes, and well below a 16th note (0.25
// beat), so a start on the second 16th still counts as
// mid-bar. The decision uses the ppq captured when the
// sync was flagged, not the first note's ppq, so starting
// at the bar head with the first note later in the bar
// (a pickup) still sings immediately.
inline constexpr double lyricBarHeadToleranceBeats = 0.1;
inline double lyricBarPhase (double ppqPosition, double beatsPerBar)
{
    const double beats = juce::jmax (0.25, beatsPerBar);
    const double bar = std::floor (ppqPosition / beats + 1.0e-6);
    return ppqPosition - bar * beats;
}
inline bool lyricMidBarStart (double ppqPosition, double beatsPerBar)
{
    // A position a hair BEFORE the bar head is a bar-head
    // start too (v1.4.1): a host can report the first
    // playing block's ppq just short of the start position,
    // and treating that phase (nearly a full bar) as
    // mid-bar silenced the first note at the bar head.
    const double phase = lyricBarPhase (ppqPosition, beatsPerBar);
    return phase > lyricBarHeadToleranceBeats
        && phase < juce::jmax (0.25, beatsPerBar)
                       - lyricBarHeadToleranceBeats;
}
inline int lyricBarIndex (double ppqPosition, double beatsPerBar)
{
    return (int) std::floor (ppqPosition
                             / juce::jmax (0.25, beatsPerBar) + 1.0e-6);
}
// Bar a note belongs to (v1.4.1): a note within the
// tolerance before a bar head counts as that bar's note,
// matching lyricMidBarStart above, so the first note at a
// bar-head playback start is not filed under the previous
// bar (whose empty line / wait state silenced it).
inline int lyricNoteBarIndex (double ppqPosition, double beatsPerBar)
{
    return (int) std::floor ((ppqPosition
                              + lyricBarHeadToleranceBeats)
                             / juce::jmax (0.25, beatsPerBar)
                             + 1.0e-6);
}
// A note's ppq from its block's ppq plus its sample offset
// inside the block (v1.4.1): the block ppq alone files a
// bar-head note that sits later in a block starting just
// before the bar head under the previous bar.
inline double lyricNotePpq (double blockPpq, int sampleOffset,
                            double sampleRate, double bpm)
{
    if (sampleRate <= 0.0 || bpm <= 0.0 || sampleOffset <= 0)
        return blockPpq;
    return blockPpq + (double) sampleOffset / sampleRate
                          * bpm / 60.0;
}

// Line to show as "current" in the editor (v1.2.2 follow
// scroll + gutter highlight), or -1 for none. While the DAW
// transport is playing, the current line is the transport
// bar's line (one line = one bar, so the view advances at
// bar heads even in rests, and loop / seek jumps are
// followed); before the start bar there is none. Past the
// last line the display stays on the last line in EVERY
// after-lyrics mode, Loop included (user instruction:
// never jump back to an unrelated line number; only the
// singing wraps in Loop). Otherwise (no transport /
// stopped) it is the line of the last sung syllable, once
// anything has sung.
inline int lyricCurrentSection (const ParsedLyrics& parsed,
                                bool transportKnown, bool playing,
                                double ppqPosition, double beatsPerBar,
                                int startBar, int lastSungSection,
                                int sungSyllableCount,
                                AfterLyricsMode afterMode =
                                    defaultAfterLyricsMode)
{
    if (parsed.lines.empty())
        return -1;
    if (transportKnown && playing)
    {
        const int barIndex = (int) std::floor (
            ppqPosition / juce::jmax (0.25, beatsPerBar) + 1.0e-6);
        const int barOffset = barIndex - (startBar - 1);
        if (barOffset < 0)
            return -1;
        juce::ignoreUnused (afterMode); // display clamps in all modes
        if (barOffset >= (int) parsed.lines.size())
            return (int) parsed.lines.size() - 1;
        return barOffset;
    }
    if (sungSyllableCount > 0)
        return juce::jlimit (0, (int) parsed.lines.size() - 1,
                             lastSungSection);
    return -1;
}

// Text line (0-based) of a line index, clamped.
inline int lyricSectionTextLine (const ParsedLyrics& parsed, int section)
{
    if (section < 0 || parsed.sectionTextLines.empty())
        return -1;
    return parsed.sectionTextLines[
        (size_t) juce::jmin (section,
                             (int) parsed.sectionTextLines.size() - 1)];
}

// Follow-scroll decision (v1.2.2), pure for testing. Given
// the current line's top / height in editor coordinates and
// the visible height, returns the pixels to add to the view
// Y offset: 0 while the line is fully visible (no jitter),
// 0 while the user is editing (never lose their place), and
// otherwise the delta that puts the line one line-height
// below the top (second row, one context line above it).
// The caller clamps the resulting view offset to its range.
inline int lyricFollowScrollDelta (int lineTop, int lineHeight,
                                   int viewHeight, bool editing)
{
    if (editing || lineHeight <= 0 || viewHeight <= 0)
        return 0;
    if (lineTop >= 0 && lineTop + lineHeight <= viewHeight)
        return 0;
    return lineTop - lineHeight;
}

// Whether follow-scrolling pauses for editing (v1.3.0).
// Before this, merely clicking into the lyrics field gave
// it keyboard focus and paused follow for as long as the
// focus stayed there, which read as "follow stops partway".
// Now only an actual text change pauses it, for a short
// window after the last change, plus while an IME
// composition is in progress. Focus alone never pauses.
inline constexpr juce::int64 lyricFollowEditPauseMs = 2500;
inline bool lyricFollowEditing (juce::int64 nowMs,
                                juce::int64 lastEditMs,
                                bool imeComposing)
{
    if (imeComposing)
        return true;
    return lastEditMs > 0 && nowMs - lastEditMs >= 0
        && nowMs - lastEditMs < lyricFollowEditPauseMs;
}

// Lyrics text-file round-trip (v1.3.0). Saving appends one
// terminator newline; loading normalises CRLF/CR to LF,
// drops a UTF-8 BOM, and removes exactly one trailing
// newline. That makes save -> load -> save stable even
// when the lyrics end with intentional empty lines, and
// tolerates the single trailing newline text editors add.
inline juce::String lyricsTextForFile (const juce::String& text)
{
    return text + "\n";
}
inline juce::String lyricsTextFromFile (juce::String text)
{
    if (text.startsWithChar ((juce::juce_wchar) 0xFEFF))
        text = text.substring (1);
    text = text.replace ("\r\n", "\n").replace ("\r", "\n");
    if (text.endsWithChar ('\n'))
        text = text.dropLastCharacters (1);
    return text;
}

inline juce::StringArray dictionaryWords()
{
    int count = 0;
    const auto* table = lyricdetail::dictionary (count);
    juce::StringArray words;
    for (int i = 0; i < count; ++i)
        words.add (table[i].word);
    return words;
}

} // namespace keisoplug
