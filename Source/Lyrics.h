#pragma once
#include <JuceHeader.h>
#include "PluginDSP.h"
#include <array>
#include <vector>

// =====================================================================
// ReviChoir EN simple lyrics mode (v1.1.0 trial; kana input
// added in v1.2.0 so playback-position behaviour can be checked
// in Japanese before the English dictionary grows).
//
// The keyswitch phoneme input of v1.0.x is retired: the user
// types English lyrics and each melody note sings the next
// syllable. Syllables carry over bar lines as one stream;
// "|" is a bar-line marker: the sections it separates map to
// successive bars and re-align at each bar head. Newlines are
// only a visual grouping; "||" lets a section span two bars
// (a word carried over the bar line, written whole). The
// built-in dictionary is deliberately tiny for this trial:
// only the words of the bundled sample song (Amazing Grace,
// verse 1); syllable splitting lives in the dictionary, so no
// hyphen notation is needed. Unknown words sing a fallback
// "la" syllable and are listed for the editor to show.
//
// Hyphen notation is still accepted ("grace-how" splits into
// chunks, each looked up on its own) but not needed. A plain word is looked
// up whole and may carry several syllables (amazing = 3).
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
};

struct LyricLine
{
    std::vector<LyricSyllable> syllables;
};

struct ParsedLyrics
{
    // Stream units: "|" sections when bar markers are present,
    // otherwise text lines (visual grouping only).
    std::vector<LyricLine> lines;
    // Bars each section spans ("||" = previous section spans
    // two bars, for a word carried over the bar line).
    std::vector<int> sectionBarSpans;
    // Text line (0-based) where each section's first content
    // sits, for the editor's playback follow-scroll and gutter
    // highlight (v1.2.2). Display only; parsing is unchanged.
    std::vector<int> sectionTextLines;
    bool hasBarMarkers = false;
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
    Loop = 0,    // wrap to the first syllable / section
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
    // Amazing Grace verse 1 (3/4), "|" at each bar line.
    // "amazing" is written whole: its 3 syllables carry over
    // bars 1-2 (pickup + bar 2), so its section spans two
    // bars ("||"). Every later section is one bar of two
    // notes; the final "see" bar has an extra melisma note.
    return "amazing ||\n"
           "grace how |\n"
           "sweet the |\n"
           "sound that |\n"
           "saved a |\n"
           "wretch like |\n"
           "me I |\n"
           "once was |\n"
           "lost but |\n"
           "now am |\n"
           "found was |\n"
           "blind but |\n"
           "now I |\n"
           "see |";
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

inline ParsedLyrics parseLyrics (const juce::String& text)
{
    ParsedLyrics parsed;
    parsed.hasBarMarkers = text.containsChar ('|');
    // Segments with their character offset in the source text,
    // so each section can report the text line it starts on
    // (display follow, v1.2.2). Splitting mirrors the previous
    // fromTokens / fromLines behaviour exactly.
    struct Segment { juce::String text; int offset; };
    std::vector<Segment> segments;
    {
        const auto separator = parsed.hasBarMarkers ? '|' : '\n';
        int start = 0;
        for (int i = 0; i <= text.length(); ++i)
        {
            if (i == text.length() || text[i] == separator)
            {
                auto seg = text.substring (start, i);
                if (! parsed.hasBarMarkers && seg.endsWithChar ('\r'))
                    seg = seg.dropLastCharacters (1); // fromLines parity
                segments.push_back ({ seg, start });
                start = i + 1;
            }
        }
        // A trailing "|" / newline does not add an extra empty
        // bar / line.
        while (segments.size() > 1
               && segments.back().text.trim().isEmpty())
            segments.pop_back();
    }
    auto textLineAt = [&text] (int offset)
    {
        int line = 0;
        for (int i = 0; i < offset && i < text.length(); ++i)
            if (text[i] == '\n')
                ++line;
        return line;
    };
    for (const auto& segment : segments)
    {
        const auto& lineText = segment.text;
        if (parsed.hasBarMarkers && lineText.trim().isEmpty()
            && ! parsed.lines.empty())
        {
            // "||": the previous section spans one more bar.
            parsed.sectionBarSpans.back() += 1;
            continue;
        }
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
                    // Hyphen-split: each chunk is one syllable
                    // chunk, looked up on its own.
                    auto chunks = juce::StringArray::fromTokens (part, "-", "");
                    chunks.removeEmptyStrings();
                    for (const auto& chunk : chunks)
                    {
                        if (const auto* entry = lyricdetail::lookup (chunk))
                            lyricdetail::appendSyllables (line, *entry, part, wordIndex);
                        else
                        {
                            lyricdetail::appendFallback (line, part, wordIndex);
                            parsed.unknownWords.addIfNotAlreadyThere (chunk);
                        }
                    }
                }
                else if (const auto* entry = lyricdetail::lookup (part))
                {
                    lyricdetail::appendSyllables (line, *entry, part, wordIndex);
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
        parsed.lines.push_back (std::move (line));
        parsed.sectionBarSpans.push_back (1);
        // Text line of the section's first non-whitespace
        // character (a section may begin with a newline, e.g.
        // "amazing ||\ngrace how |": grace is on the next line).
        int firstContent = segment.offset;
        while (firstContent < segment.offset + lineText.length()
               && juce::CharacterFunctions::isWhitespace (text[firstContent]))
            ++firstContent;
        parsed.sectionTextLines.push_back (textLineAt (firstContent));
    }
    if (parsed.lines.empty())
    {
        parsed.lines.push_back (LyricLine {});
        parsed.sectionBarSpans.push_back (1);
        parsed.sectionTextLines.push_back (0);
    }
    return parsed;
}

// Bar number at the start of each TEXT line, for the editor
// gutter (v1.2.1): startBar plus the number of "|" markers in
// all previous lines ("|" = one bar, "||" = two, several "|"
// on one line advance that many bars). Lines without "|" do
// not advance the bar, so consecutive lines may repeat the
// same number; empty lines count as lines. A trailing newline
// yields a final empty line, matching the editor. Display
// only: parsing and sync are unchanged.
inline std::vector<int> lyricLineStartBars (const juce::String& text,
                                            int startBar)
{
    // Display only (v1.2.3): the gutter number is simply
    // Start bar + line index - one number per text line,
    // empty lines included, whether or not the line has a
    // "|". "|" is an OPTIONAL forced-reset / section-sync
    // marker for the singing stream, not something every
    // line must carry, so it does not enter the numbering
    // (the default lyrics therefore number 1, 2, 3, ...).
    std::vector<int> bars;
    int line = 0;
    bars.push_back (startBar);
    for (auto ptr = text.getCharPointer(); ! ptr.isEmpty();)
        if (ptr.getAndAdvance() == '\n')
            bars.push_back (startBar + ++line);
    return bars;
}

// Total bars the "|" sections span ("||" counts two).
inline int lyricTotalBarSpan (const ParsedLyrics& parsed)
{
    int totalSpan = 0;
    for (int i = 0; i < (int) parsed.lines.size(); ++i)
        totalSpan += i < (int) parsed.sectionBarSpans.size()
            ? juce::jmax (1, parsed.sectionBarSpans[(size_t) i]) : 1;
    return totalSpan;
}

// Section for a bar offset from the start bar, honouring
// "||" multi-bar sections and wrapping after the last
// section. headOnly returns -1 when the bar falls inside a
// multi-bar section (not at a section head). This is the
// exact mapping the processor's sync / bar-head alignment
// uses, shared here so the editor display cannot drift.
inline int lyricSectionForBarOffset (const ParsedLyrics& parsed,
                                     int barOffset, bool headOnly)
{
    const int numLines = (int) parsed.lines.size();
    const int totalSpan = lyricTotalBarSpan (parsed);
    if (totalSpan <= 0)
        return 0;
    int pos = ((barOffset % totalSpan) + totalSpan) % totalSpan;
    for (int i = 0; i < numLines; ++i)
    {
        const int span = i < (int) parsed.sectionBarSpans.size()
            ? juce::jmax (1, parsed.sectionBarSpans[(size_t) i]) : 1;
        if (pos < span)
            return headOnly && pos != 0 ? -1 : i;
        pos -= span;
    }
    return 0;
}

// Section to show as "current" in the editor (v1.2.2 follow
// scroll + gutter highlight), or -1 for none. While the DAW
// transport is playing, the current position is derived
// from the transport bar (so the view advances at bar heads
// even in rests, and loop / seek jumps are followed); before
// the start bar there is none. With "|" markers the explicit
// section sync wins; without them it is one line per bar
// from the start bar ("|" is an optional forced-reset
// marker). Past the last line / section the display stays
// on the last line in EVERY after-lyrics mode, Loop
// included (v1.3.0, user instruction: never jump back to
// an unrelated line number; only the singing wraps in
// Loop). Otherwise
// (no transport / stopped) it is the section of the last
// sung syllable, once anything has sung.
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
        if (parsed.hasBarMarkers)
        {
            // "|" present: the explicit section sync wins.
            if (barOffset >= lyricTotalBarSpan (parsed))
                return (int) parsed.lines.size() - 1;
            return lyricSectionForBarOffset (parsed, barOffset, false);
        }
        // No "|": one line per bar from the start bar, so
        // follow-scrolling and the gutter highlight advance
        // through rest bars too (v1.2.3). parsed.lines are
        // the text lines here.
        if (barOffset >= (int) parsed.lines.size())
            return (int) parsed.lines.size() - 1;
        return barOffset % (int) parsed.lines.size();
    }
    if (sungSyllableCount > 0)
        return juce::jlimit (0, (int) parsed.lines.size() - 1,
                             lastSungSection);
    return -1;
}

// Text line (0-based) a section starts on, clamped.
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
