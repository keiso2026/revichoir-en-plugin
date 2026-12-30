#pragma once
#include <JuceHeader.h>
#include "PluginDSP.h"
#include <array>
#include <vector>

// =====================================================================
// ReviChoir EN simple lyrics mode (v1.1.0 trial).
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
    bool hasBarMarkers = false;
    juce::StringArray unknownWords;
};

// Vowel indices (SPEC 3.2 order): i ih eI eh ae ah aw oU uh oo u2 schwa
namespace lyricvowel
{
enum { I, IH, EI, EH, AE, AH, AW, OU, UH, OO, U2, SCHWA };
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
} // namespace lyricdetail

inline ParsedLyrics parseLyrics (const juce::String& text)
{
    ParsedLyrics parsed;
    parsed.hasBarMarkers = text.containsChar ('|');
    juce::StringArray lines;
    if (parsed.hasBarMarkers)
    {
        // Sections between "|" markers map to successive bars.
        // A trailing "|" does not add an extra empty bar; an
        // empty middle section is an empty bar. Newlines inside
        // a section are just whitespace, so one bar may span
        // several display lines and vice versa.
        lines = juce::StringArray::fromTokens (text, "|", "");
        while (lines.size() > 1 && lines[lines.size() - 1].trim().isEmpty())
            lines.remove (lines.size() - 1);
    }
    else
    {
        lines = juce::StringArray::fromLines (text);
        // A trailing newline does not add an extra line.
        while (lines.size() > 1 && lines[lines.size() - 1].trim().isEmpty())
            lines.remove (lines.size() - 1);
    }
    for (const auto& lineText : lines)
    {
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
            if (token.containsChar ('-'))
            {
                // Hyphen-split: each chunk is one syllable chunk,
                // looked up on its own.
                auto chunks = juce::StringArray::fromTokens (token, "-", "");
                chunks.removeEmptyStrings();
                for (const auto& chunk : chunks)
                {
                    if (const auto* entry = lyricdetail::lookup (chunk))
                        lyricdetail::appendSyllables (line, *entry, token, wordIndex);
                    else
                    {
                        lyricdetail::appendFallback (line, token, wordIndex);
                        parsed.unknownWords.addIfNotAlreadyThere (chunk);
                    }
                }
            }
            else if (const auto* entry = lyricdetail::lookup (token))
            {
                lyricdetail::appendSyllables (line, *entry, token, wordIndex);
            }
            else
            {
                lyricdetail::appendFallback (line, token, wordIndex);
                parsed.unknownWords.addIfNotAlreadyThere (token);
            }
            ++wordIndex;
        }
        parsed.lines.push_back (std::move (line));
        parsed.sectionBarSpans.push_back (1);
    }
    if (parsed.lines.empty())
    {
        parsed.lines.push_back (LyricLine {});
        parsed.sectionBarSpans.push_back (1);
    }
    return parsed;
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
