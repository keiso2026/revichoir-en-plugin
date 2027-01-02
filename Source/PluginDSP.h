#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

// =====================================================================
// ReviChoir EN DSP core (SPEC.md sections 2-5).
//
// English formant-grain choir: instead of filtering a glottal
// source, each formant is generated directly as a train of short
// grains launched once per pitch period. Three classic engines
// share one vowel table and one phoneme-selection interface:
//
//   FOF   - decaying sinusoid grains with a raised-cosine attack;
//           decay rate sets the formant bandwidth, attack time sets
//           the skirt width. Grains overlap in a bounded pool.
//   VOSIM - trains of sin^2 pulses whose width is the formant
//           period, decaying pulse by pulse, then silence for the
//           rest of the pitch period. The theoretical mean of each
//           train is subtracted so the output carries no DC.
//   PAF   - a waveshaped pulse (one per pitch period) multiplied
//           by a carrier interpolated between the two harmonics
//           nearest the formant centre, so every formant peaks in
//           phase at the start of the period.
//
// Implementation is written from the published formulas of these
// 1970s-1990s methods; no existing implementation code is copied.
// No recorded material is used anywhere. The phoneme inventory is
// the general English (General American) set and the formant
// starting values are general published-range values, not data
// copied from any product.
//
// Polyphony: 16 pitch notes, each with up to 4 ensemble sub-voices
// (detune / pan / formant / vibrato spread, deterministic pseudo
// random from note number + onset count). Articulation is a global
// timeline: consonant selectors before a pitch note queue an onset
// cluster (max 3, compressed to about 180 ms), consonant selectors
// while a vowel sounds trigger the coda (word-final consonants,
// max 3) at that position, and y/w selectors while a vowel sounds
// glide the vowel (diphthong second half). The first note after
// silence articulates; notes added while others are held join the
// current syllable; a single overlapping melody note with no
// queued onset glides (legato).
// =====================================================================
namespace keisoplug
{

enum class Engine : int { FOF = 0, VOSIM, PAF };

// English consonants selectable from MIDI / GUI (SPEC 3.1), in
// MIDI selector order: notes 24-47 map to P..Y in this order.
enum class Cons : int
{
    P = 0, B, T, D, K, G, F, V, TH, DH, S, Z,
    SH, ZH, H, CH, J, M, N, NG, L, R, W, Y, Count, None = Count
};

inline bool isVoicelessStop (Cons c)
{ return c == Cons::P || c == Cons::T || c == Cons::K; }
inline bool isVoicedStop (Cons c)
{ return c == Cons::B || c == Cons::D || c == Cons::G; }
inline bool isAffricate (Cons c) { return c == Cons::CH || c == Cons::J; }
inline bool isFricative (Cons c)
{
    return c == Cons::F || c == Cons::V || c == Cons::TH || c == Cons::DH
        || c == Cons::S || c == Cons::Z || c == Cons::SH || c == Cons::ZH
        || c == Cons::H;
}
inline bool isNasal (Cons c)
{ return c == Cons::M || c == Cons::N || c == Cons::NG; }
inline bool isApproximant (Cons c)
{ return c == Cons::L || c == Cons::R || c == Cons::W || c == Cons::Y; }

// ASCII labels for GUI buttons (SPEC 8: ASCII fallback spelling).
inline const char* consonantLabel (Cons c)
{
    static const char* labels[24] = {
        "p", "b", "t", "d", "k", "g", "f", "v", "th", "dh", "s", "z",
        "sh", "zh", "h", "ch", "j", "m", "n", "ng", "l", "r", "w", "y"
    };
    const int i = (int) c;
    return (i >= 0 && i < 24) ? labels[i] : "";
}
// IPA for the syllable display (y is shown as "y", the familiar
// English spelling, rather than IPA j).
inline juce::String consonantIPA (Cons c)
{
    static const char* labels[24] = {
        "p", "b", "t", "d", "k", "g", "f", "v",
        "\xce\xb8", "\xc3\xb0", "s", "z",          // th, dh
        "\xca\x83", "\xca\x92", "h",               // sh, zh
        "t\xca\x83", "d\xca\x92",                  // ch, j
        "m", "n", "\xc5\x8b", "l", "r", "w", "y"   // ng
    };
    const int i = (int) c;
    return (i >= 0 && i < 24) ? juce::String::fromUTF8 (labels[i]) : juce::String();
}
// Vowels 0-11 in MIDI selector order (notes 12-23, SPEC 3.2).
inline juce::String vowelIPA (int vowel)
{
    static const char* labels[12] = {
        "i", "\xc9\xaa", "e\xc9\xaa", "\xc9\x9b", "\xc3\xa6", "\xc9\x91",
        "\xc9\x94", "o\xca\x8a", "\xca\x8a", "u", "\xca\x8c", "\xc9\x99"
    };
    return juce::String::fromUTF8 (labels[juce::jlimit (0, 11, vowel)]);
}
inline const char* vowelExample (int vowel)
{
    static const char* ex[12] = {
        "see", "sit", "say", "set", "sat", "father",
        "law", "go", "put", "too", "cup", "about"
    };
    return ex[juce::jlimit (0, 11, vowel)];
}

struct ChoirParams
{
    int   engine = 0;              // Engine enum, latched per note
    float formantPct = 0.0f;
    float bandwidthPct = 100.0f;
    float grain = 50.0f;
    float brightness = 50.0f;
    float breathPct = 20.0f;
    float consonantLevelDb = 0.0f;
    float consonantTimePct = 100.0f;
    float codaLevelDb = 0.0f;
    float diphthongPct = 70.0f;
    float glideMs = 60.0f;
    int   voices = 3;              // ensemble sub-voices, latched per note
    float detuneCents = 12.0f;
    float widthPct = 60.0f;
    float vibratoRateHz = 5.5f;
    float vibratoDepthCents = 25.0f;
    float velSensPct = 70.0f;
    float outputDb = 0.0f;
    // Portamento (v1.8.0): when on, an overlapping (legato)
    // melody note slides in pitch from the previous note
    // instead of only crossfading voices; the slide time is
    // set by the new note's velocity (see
    // portamentoTimeMs()). Default off = the v1.7.1
    // behaviour exactly.
    bool portamento = false;
    // Monophonic mode (v1.8.0): one pitch at a time,
    // last-note priority. Ensemble sub-voices still
    // detune around that pitch. Default off = polyphonic.
    bool mono = false;
};

class PluginDSP
{
public:
    static constexpr int maxVoices = 16;
    static constexpr int maxSubVoices = 4;
    static constexpr int grainPoolSize = 768;

    // Consonant formant locus for a following vowel (0-11, SPEC
    // 3.2). Exposed for tests; see locusFormants().
    static void consonantLocus (Cons cons, int vowel, float& f1, float& f2)
    {
        locusFormants (cons, vowel, f1, f2);
    }
    // Total segment duration (seconds, before Consonant Time and
    // cluster compression) for one consonant. Exposed for tests.
    static float consonantDuration (Cons cons, bool coda)
    {
        return segmentDuration (cons, coda);
    }
    // Burst / affricate-frication length and fitted cluster
    // segment lengths (v1.0.1 clarity work). Exposed for tests.
    static float burstLength (Cons cons, bool coda)
    {
        return consonantBurstDuration (cons, coda);
    }
    static float fittedClusterSegment (Cons a, Cons b, Cons c, int index)
    {
        return clusterSegmentDuration (a, b, c, index);
    }

    void prepare (double newSampleRate, int /*maxBlockSize*/)
    {
        sampleRate = newSampleRate > 0 ? newSampleRate : 44100.0;
        // Smoothing coefficients depend only on the sample rate
        // (v1.0.3 CPU work): computing exp() for them on every
        // sample was pure waste. Values are identical to the
        // per-sample formulas they replace.
        const float sr = (float) sampleRate;
        auto coeff = [sr] (float tau) { return 1.0f - std::exp (-1.0f / (tau * sr)); };
        coeffParam = coeff (0.005f);
        coeffGain = coeff (0.003f);
        coeffGate = coeff (0.0015f);
        coeffEnvAttack = coeff (0.005f);
        coeffEnvRelease = coeff (0.035f);
        coeffVoiceAttack = coeff (0.008f);
        coeffVoiceRelease = coeff (0.090f);
        cachedFormantTau = -1.0f; // force recompute
        cachedGlideMs = -1.0f;
        cachedOutputDb = 1.0e30f;
        setupFixedFilters();
        reset();
    }

    void reset()
    {
        for (auto& v : voices) v = NoteVoice {};
        for (auto& g : grains) { g.active = false; g.inActiveList = false; }
        activeGrainCount = 0;
        grainCursor = 0;
        heldCount = 0;
        stage = Stage::Idle;
        stageSamplesLeft = 0;
        onsetQueueCount = 0;
        codaActive = false;
        codaWindowSamplesLeft = 0;
        codaExtension = false;
        breathPending = false;
        glideCons = Cons::None;
        pendingCodaCount = 0;
        glidePending = Cons::None;
        codaDue = false;
        pendingArticulation = {};
        pendingChordCount = 0;
        codaCompressScale = 1.0f;
        codaAgeSamples = 0;
        shortVowelActive = false;
        currentSyllableGain = 1.0f;
        currentReduction = 0.0f;
        sampleCount = 0;
        lastSyllableArticulationSample = -1;
        seqCount = 0;
        seqIndex = 0;
        gains = {};
        gainTargets = {};
        globalEnv = 0.0f;
        pitchBend = pitchBendTarget = 0.0f;
        expression = expressionTarget = 1.0f;
        modWheel = 0.0f;
        noiseHp.reset(); noiseSh.reset(); noiseMid.reset(); noiseLow.reset();
        for (auto& f : noiseFormFilters) f.reset();
        noiseFormCoeffCountdown = 0;
        const auto vf = vowelFormants (selectedVowel.load());
        for (int i = 0; i < 5; ++i)
        {
            formantFreq[i] = formantTarget[i] = vf.f[i];
            formantGain[i] = formantGainTarget[i] = vf.g[i];
        }
        // Smoothed parameters start at the current targets.
        smFormantPct = params.formantPct;
        smBandwidthPct = params.bandwidthPct;
        smGrain = params.grain;
        smBrightness = params.brightness;
        smBreathPct = params.breathPct;
        smDetuneCents = params.detuneCents;
        smWidthPct = params.widthPct;
        smOutputGain = juce::Decibels::decibelsToGain (params.outputDb);
    }

    void setParams (const ChoirParams& p) { params = p; }
    int getLatencySamples() const { return 0; }

    // --- Selection (MIDI selectors and GUI buttons share this) ---
    // Consonant selector (SPEC 4): before a pitch note it queues
    // an onset cluster element (max 3); while a vowel sounds it
    // triggers the coda at that position (further selectors
    // within about 120 ms extend the coda cluster, later ones
    // queue the next onset); y/w while a vowel sounds glide the
    // vowel instead. NG has no onset in English, so an onset NG
    // is treated as N (SPEC 3.1).
    void selectConsonant (Cons c)
    {
        if (c == Cons::None) { clearSelection(); return; }
        if (codaActive)
        {
            if (codaWindowSamplesLeft > 0 && seqCount < 3)
            {
                seqCons[(size_t) seqCount++] = c;
                lastCodaCount = seqCount;
                lastCodaCons[(size_t) seqCount - 1] = c;
                lastCodaDurationSec += segmentDuration (c, true) * seqScale;
                return;
            }
            queueOnset (c);
            return;
        }
        if (heldCount > 0 && stage == Stage::Vowel)
        {
            if (c == Cons::Y || c == Cons::W)
            {
                glideCons = c;
                formantTau = 0.030f;
                updateVowelTarget();
                return;
            }
            startCoda (c);
            return;
        }
        queueOnset (c);
    }
    void queueOnset (Cons c)
    {
        if (c == Cons::NG) c = Cons::N; // no NG onset in English
        breathPending = false;
        if (onsetQueueCount < 3)
            onsetQueue[(size_t) onsetQueueCount++] = c;
    }
    void selectVowel (int v)
    {
        selectedVowel.store (juce::jlimit (0, 11, v));
        vowelMorphPending.store (true);
    }
    // Special selector 10: whispered vowel (noise only).
    void selectBreath()
    {
        if (heldCount > 0 && stage == Stage::Vowel && ! codaActive)
        {
            currentCons = Cons::None;
            enterStage (Stage::BreathSeg, 0.0f);
        }
        else
            breathPending = true;
    }
    // Special selector 11: clear the queued onset / breath.
    void clearSelection()
    {
        onsetQueueCount = 0;
        breathPending = false;
    }
    int getSelectedVowel() const { return selectedVowel.load(); }
    int getOnsetQueueCount() const { return onsetQueueCount; }
    bool isCodaActive() const { return codaActive; }
    int getCodaCount() const { return codaActive ? seqCount : 0; }
    bool isBreathPending() const { return breathPending; }
    float getLastOnsetDurationSec() const { return lastOnsetDurationSec; }
    float getLastCodaDurationSec() const { return lastCodaDurationSec; }
    float getFormantFreq (int i) const { return formantFreq[juce::jlimit (0, 4, i)]; }
    float getFormantTarget (int i) const { return formantTarget[juce::jlimit (0, 4, i)]; }
    juce::String getOnsetDisplay() const
    {
        juce::String out;
        if (onsetQueueCount > 0)
            for (int i = 0; i < onsetQueueCount; ++i)
                out += consonantIPA (onsetQueue[(size_t) i]);
        else
            for (int i = 0; i < lastOnsetCount; ++i)
                out += consonantIPA (lastOnsetCons[(size_t) i]);
        return out.isEmpty() ? juce::String ("-") : out;
    }
    juce::String getCodaDisplay() const
    {
        juce::String out;
        for (int i = 0; i < lastCodaCount; ++i)
            out += consonantIPA (lastCodaCons[(size_t) i]);
        return out.isEmpty() ? juce::String ("-") : out;
    }
    juce::String getSyllableDisplay() const
    {
        juce::String out;
        if (breathPending) out += "(";
        if (onsetQueueCount > 0)
            for (int i = 0; i < onsetQueueCount; ++i)
                out += consonantIPA (onsetQueue[(size_t) i]);
        else
            for (int i = 0; i < lastOnsetCount; ++i)
                out += consonantIPA (lastOnsetCons[(size_t) i]);
        out += vowelIPA (getSelectedVowel());
        if (glideCons == Cons::Y || glideCons == Cons::W)
            out += consonantIPA (glideCons);
        for (int i = 0; i < lastCodaCount; ++i)
            out += consonantIPA (lastCodaCons[(size_t) i]);
        if (breathPending) out += ")";
        return out;
    }
    bool isSounding() const { return heldCount > 0; }

    void panic()
    {
        heldCount = 0;
        for (auto& v : voices) { v.active = false; v.held = false; v.env = 0.0f; v.envTarget = 0.0f; }
        for (auto& g : grains) { g.active = false; g.inActiveList = false; }
        activeGrainCount = 0;
        stage = Stage::Idle;
        stageSamplesLeft = 0;
        onsetQueueCount = 0;
        codaActive = false;
        codaWindowSamplesLeft = 0;
        codaExtension = false;
        breathPending = false;
        glideCons = Cons::None;
        pendingCodaCount = 0;
        glidePending = Cons::None;
        codaDue = false;
        pendingArticulation = {};
        pendingChordCount = 0;
        codaCompressScale = 1.0f;
        shortVowelActive = false;
        currentSyllableGain = 1.0f;
        currentReduction = 0.0f;
        seqCount = 0;
        seqIndex = 0;
        gains = {};
        gainTargets = {};
        globalEnv = 0.0f;
    }

    void setPitchBendSemitones (float semis) { pitchBendTarget = juce::jlimit (-2.0f, 2.0f, semis); }
    void setModWheel (float v01) { modWheel = juce::jlimit (0.0f, 1.0f, v01); }
    void setExpression (float v01) { expressionTarget = juce::jlimit (0.0f, 1.0f, v01); }

    // --- Notes (pitch zone only; selectors handled by caller) ---
    void noteOn (int note, float velocity)
    {
        releaseVoiceForNote (note);
        removeHeld (note);

        const bool freshStart = heldCount == 0 || stage == Stage::Release
                                || stage == Stage::Idle;
        if (freshStart || onsetQueueCount > 0 || breathPending)
        {
            // Selector-path syllable: no stress gain /
            // reduction / fragment handling (v1.11.0).
            currentSyllableGain = 1.0f;
            currentReduction = 0.0f;
            shortVowelActive = false;
        }
        if (freshStart)
        {
            // First note after silence (or after a finished coda):
            // articulate the queued onset for the whole choir.
            // Release unconditionally: a voice whose held-list
            // entry was already removed (queued short note) can
            // still be sustaining with heldCount == 0, and
            // skipping the release leaked one voice per such
            // note (v1.7.1, voices accumulated to the 16 cap).
            releaseAllVoices();
            heldCount = 0;
            codaActive = false;
            codaExtension = false;
            articulateOnset();
            startVoice (note, velocity);
            pushHeld (note);
            return;
        }

        // New syllable overlapping the old one: an onset was queued
        // while notes were held (after the coda window). Release
        // the old syllable and articulate the new one.
        if (onsetQueueCount > 0 || breathPending)
        {
            releaseAllVoices();
            heldCount = 0;
            codaActive = false;
            articulateOnset();
            startVoice (note, velocity);
            pushHeld (note);
            return;
        }

        // Legato: a single held melody note with nothing queued
        // glides to the new pitch instead of re-articulating.
        if (heldCount == 1 && stage == Stage::Vowel && ! codaActive)
        {
            if (auto* v = findHeldVoice (heldNotes[0]))
            {
                removeHeld (heldNotes[0]);
                v->note = note;
                v->targetNote = (float) note;
                v->portaCoeff = portamentoCoeffFor (velocity, note,
                                                     v->noteFloat);
                if (v->portaCoeff <= 0.0f)
                {
                    v->velGain = velocityGainFor (velocity);
                    v->envTarget = v->velGain;
                }
                // else: velocity set the slide time only;
                // volume stays as the previous note's.
                pushHeld (note);
                applyVowelMorphIfPending();
                return;
            }
        }

        // Chord addition: join the current syllable without
        // repeating the onset. In mono mode the pitch
        // moves instead (last-note priority).
        if (params.mono)
        {
            monoRetargetVoice (note, velocity);
            return;
        }
        startVoice (note, velocity);
        pushHeld (note);
    }

    // --- Lyrics mode (v1.1.0): one syllable per melody note ---
    // The processor assigns syllables; the DSP articulates the
    // onset cluster, sustains the vowel (with an optional y/w
    // glide), and sings the coda when the note ends, when the
    // next syllable overlaps, or after a long hold (0.85 s), so
    // word-final consonants are heard without knowing the note
    // length in advance. If the next syllable arrives while a
    // coda is sounding, the remaining coda is time-compressed
    // into at most ~60 ms (burst preserved) so the next onset
    // is not pushed late by the full coda length.
    struct SungSyllable
    {
        std::array<Cons, 3> onset {};
        int onsetCount = 0;
        int vowel = 5;
        std::array<Cons, 3> coda {};
        int codaCount = 0;
        Cons glide = Cons::None;
        // Hyphen-split coda fragment (v1.6.0): the vowel
        // (a short schwa under the coda consonants) decays
        // quickly instead of sustaining, so the fragment
        // sounds like the word-final consonant itself.
        bool shortVowel = false;
        // Stress gain / vowel reduction (v1.11.0): direct
        // amplitude scale and schwa blend for unstressed
        // syllables, so weak syllables do not sing as
        // full morae. Kana / after-lyrics keep 1 / 0.
        float gain = 1.0f;
        float reduction = 0.0f;
    };
    // Portamento capture (v1.8.0): pitch to slide from,
    // captured while the previous note is still held.
    struct PortaInfo
    {
        bool valid = false;
        float fromNote = 60.0f;
        float coeff = 0.0f;
        float timeMs = 0.0f;
        // Volume inherited from the previous note: in a
        // portamento legato transition the new note's
        // velocity sets ONLY the slide time, never the
        // volume (user decision 2027-01-02). Non-legato
        // notes keep the usual Vel Sens behaviour.
        float velGain = 1.0f;
        float velBright = 0.0f;
    };
    void noteOnSyllable (int note, float velocity, const SungSyllable& syl)
    {
        // Portamento (v1.8.0): capture the pitch to slide
        // FROM now, while the previous note is still held;
        // by the time a queued articulation sounds (after
        // the compressed coda) that note may be released.
        const auto porta = capturePortamento (note, velocity);
        if (codaActive || pendingArticulation.valid)
        {
            queuePendingArticulation (note, velocity, syl, false, porta);
            return;
        }
        if (pendingCodaCount > 0 && heldCount > 0 && stage == Stage::Vowel)
        {
            // Overlapping next syllable: sing the previous coda
            // first, then articulate this syllable.
            triggerPendingCoda();
            queuePendingArticulation (note, velocity, syl, false, porta);
            return;
        }
        articulateSyllable (note, velocity, syl, porta);
    }
    void noteOnMelisma (int note, float velocity)
    {
        if (codaActive || pendingArticulation.valid)
        {
            queuePendingArticulation (note, velocity, SungSyllable {}, true,
                                      PortaInfo {});
            return;
        }
        if (params.mono && heldCount > 1 && stage == Stage::Vowel
            && ! codaActive)
        {
            // Mono switched on over a held chord, or a
            // chord held into a melisma: collapse to the
            // single new pitch.
            syllableAgeSamples = 0;
            monoRetargetVoice (note, velocity);
            return;
        }
        if (heldCount > 0 && stage == Stage::Vowel && ! codaActive)
        {
            // Extend the current vowel: single note glides in
            // pitch, extra notes join as a chord. The pending
            // coda stays for the end of the melisma.
            syllableAgeSamples = 0;
            if (heldCount == 1)
            {
                if (auto* v = findHeldVoice (heldNotes[0]))
                {
                    removeHeld (heldNotes[0]);
                    v->note = note;
                    v->targetNote = (float) note;
                    // Portamento on: the melisma pitch change
                    // uses the velocity slide time; off keeps
                    // the Glide knob exactly as before.
                    v->portaCoeff = portamentoCoeffFor (velocity, note,
                                                         v->noteFloat);
                    if (v->portaCoeff <= 0.0f)
                    {
                        v->velGain = velocityGainFor (velocity);
                        v->envTarget = v->velGain;
                    }
                    pushHeld (note);
                    return;
                }
            }
            startVoice (note, velocity);
            pushHeld (note);
            return;
        }
        // Fresh melisma after silence: plain vowel, no onset.
        SungSyllable syl;
        syl.vowel = selectedVowel.load();
        articulateSyllable (note, velocity, syl, PortaInfo {});
    }
    // Chord addition: same syllable, no re-articulation.
    void joinNote (int note, float velocity)
    {
        if (params.mono)
        {
            // Monophonic last-note priority (v1.8.0): a
            // note arriving inside the chord window does
            // not add a pitch and does not advance the
            // syllable; the single pitch moves to it
            // (slide if portamento is on, crossfade if
            // off). A queued syllable is retargeted the
            // same way.
            if (pendingArticulation.valid)
            {
                pendingArticulation.note = note;
                pendingArticulation.velocity = velocity;
                if (pendingArticulation.porta.valid)
                {
                    pendingArticulation.porta.coeff =
                        portamentoCoeffFor (
                            velocity, note,
                            pendingArticulation.porta.fromNote);
                    pendingArticulation.porta.timeMs =
                        lastPortamentoTimeMs;
                    if (pendingArticulation.porta.coeff <= 0.0f)
                        pendingArticulation.porta.valid = false;
                }
                return;
            }
            if (heldCount > 0 && stage != Stage::Idle
                && stage != Stage::Release)
            {
                monoRetargetVoice (note, velocity);
                return;
            }
        }
        if (pendingArticulation.valid)
        {
            if (pendingChordCount < (int) pendingChordNotes.size())
            {
                pendingChordNotes[(size_t) pendingChordCount] = note;
                pendingChordVels[(size_t) pendingChordCount] = velocity;
                ++pendingChordCount;
            }
            return;
        }
        if (heldCount > 0 && stage != Stage::Idle && stage != Stage::Release)
        {
            startVoice (note, velocity);
            pushHeld (note);
            return;
        }
        noteOnMelisma (note, velocity);
    }
    // Monophonic note-off return (v1.8.0): the current
    // note was released while an earlier note is still
    // held, so the pitch returns to that held note
    // (classic last-note-priority stack) without
    // advancing the syllable. Slide time, when
    // portamento is on, comes from the returning note's
    // original velocity; volume is unchanged either way
    // when sliding. If the next syllable is still queued
    // behind a coda, that syllable simply sounds at the
    // returning pitch instead.
    void monoReturnToNote (int note, float velocity)
    {
        if (pendingArticulation.valid)
        {
            pendingArticulation.note = note;
            pendingArticulation.velocity = velocity;
            pendingArticulation.released = false;
            pendingArticulation.porta = PortaInfo {};
            return;
        }
        if (heldCount > 0)
        {
            monoRetargetVoice (note, velocity);
            return;
        }
        // Nothing sounding (coda tail): start the held
        // note's voice under the current stage.
        startVoice (note, velocity);
        pushHeld (note);
    }
    int getPendingCodaCount() const { return pendingCodaCount; }
    bool hasPendingArticulation() const { return pendingArticulation.valid; }


    void noteOff (int note)
    {
        if (pendingArticulation.valid && note == pendingArticulation.note)
        {
            pendingArticulation.released = true;
            return;
        }
        for (int i = 0; i < pendingChordCount; ++i)
            if (pendingChordNotes[(size_t) i] == note)
            {
                for (int j = i + 1; j < pendingChordCount; ++j)
                {
                    pendingChordNotes[(size_t) j - 1] = pendingChordNotes[(size_t) j];
                    pendingChordVels[(size_t) j - 1] = pendingChordVels[(size_t) j];
                }
                --pendingChordCount;
                return;
            }
        removeHeld (note);
        if (heldCount > 0)
        {
            releaseVoiceForNote (note);
            return;
        }
        // Last note released: sing the pending coda now
        // (lyrics mode), or let a sounding coda finish
        // (SPEC 4.2: extension capped at about 400 ms by the coda
        // cluster compression) instead of cutting it off.
        if (codaActive)
        {
            codaExtension = true;
            return;
        }
        if (pendingCodaCount > 0)
        {
            if (stage == Stage::Vowel)
            {
                triggerPendingCoda();
                codaExtension = true;
            }
            else
                codaDue = true; // still in the onset: coda after vowel
            return;
        }
        releaseVoiceForNote (note);
        if (stage != Stage::Idle)
        {
            stage = Stage::Release;
            stageSamplesLeft = (int) (0.25 * sampleRate);
            gainTargets.voice = 0.0f;
            gainTargets.nasal = 0.0f;
            gainTargets.noiseForm = 0.0f;
            gainTargets.hp = gainTargets.sh = gainTargets.mid = gainTargets.low = 0.0f;
            // gate stays open so grain tails ring through the release.
        }
    }

    // Called at the start of each block so GUI vowel-button changes
    // morph a sounding vowel even without MIDI traffic.
    void applyPendingSelectionChanges() { applyVowelMorphIfPending(); }

    // --- Debug / test introspection (not used by the processor) ---
    int getArticulationCount() const { return articulationCount; }
    std::int64_t getSampleCount() const { return sampleCount; }
    std::int64_t getLastSyllableArticulationSample() const
    { return lastSyllableArticulationSample; }
    int getActiveVoiceCount() const
    {
        int n = 0;
        for (const auto& v : voices) if (v.active) ++n;
        return n;
    }
    float getActiveVoiceEnvSum() const
    {
        float sum = 0.0f;
        for (const auto& v : voices) if (v.active) sum += v.env;
        return sum;
    }
    int getHeldVoiceCount() const
    {
        int n = 0;
        for (const auto& v : voices) if (v.active && v.held) ++n;
        return n;
    }
    int getActiveGrainCount() const
    {
        int n = 0;
        for (const auto& g : grains) if (g.active) ++n;
        return n;
    }
    std::uint64_t getGrainLaunchCount() const { return grainLaunchCount; }
    int getHeldCount() const { return heldCount; }
    // Portamento slide time (v1.8.0) from the NEW note's
    // velocity: higher velocity = shorter slide. The time
    // is the ~95% arrival time of the exponential pitch
    // approach (tau = time / 3, same convention as Glide).
    // Curve: 30 ms at velocity 127, 120 ms at 64, 300 ms
    // at 1 (30 + 270 * ((127 - v) / 126) ^ 1.585).
    static float portamentoTimeMs (float velocity01)
    {
        const float v = juce::jlimit (1.0f, 127.0f,
                                      std::round (velocity01 * 127.0f));
        const float x = (127.0f - v) / 126.0f;
        return 30.0f + 270.0f * std::pow (x, 1.585f);
    }
    float getLastPortamentoTimeMs() const
    { return lastPortamentoTimeMs; }
    // Current pitch (fractional note) of the held melody
    // voice, for pitch-trajectory tests. -1 = none held.
    float getHeldVoiceNoteFloat() const
    {
        for (const auto& v : voices)
            if (v.active && v.held)
                return v.noteFloat;
        return -1.0f;
    }
    // VOSIM pulse count for one formant, as used by the renderer:
    // the grain knob caps the train length, the pitch period caps
    // how many whole pulses fit.
    static int vosimPulseCount (float grainKnob, double f0, double formantFreq)
    {
        if (formantFreq <= f0 || f0 <= 0.0)
            return 0;
        const int cap = (int) std::lround (2.0 + juce::jlimit (0.0f, 100.0f, grainKnob) * 0.14);
        const int fit = (int) std::floor (formantFreq / f0);
        return juce::jmax (1, juce::jmin (cap, fit));
    }

    void processSampleStereo (float& outL, float& outR)
    {
        ++sampleCount;
        const float sr = (float) sampleRate;
        // Parameter smoothing (~5 ms one-pole, cached coefficient).
        const float pc = coeffParam;
        auto smoothP = [pc] (float& cur, float target) { cur += (target - cur) * pc; };
        smoothP (smFormantPct, params.formantPct);
        smoothP (smBandwidthPct, params.bandwidthPct);
        smoothP (smGrain, params.grain);
        smoothP (smBrightness, params.brightness);
        smoothP (smBreathPct, params.breathPct);
        smoothP (smDetuneCents, params.detuneCents);
        smoothP (smWidthPct, params.widthPct);
        if (params.outputDb != cachedOutputDb)
        {
            cachedOutputDb = params.outputDb;
            cachedOutputGain = juce::Decibels::decibelsToGain (params.outputDb);
        }
        smoothP (smOutputGain, cachedOutputGain);
        pitchBend += (pitchBendTarget - pitchBend) * 0.002f;
        expression += (expressionTarget - expression) * pc;

        // Stage machine.
        if (stageSamplesLeft > 0 && --stageSamplesLeft == 0)
            advanceStage();
        if (codaWindowSamplesLeft > 0)
            --codaWindowSamplesLeft;
        if (codaActive)
            ++codaAgeSamples;
        if (diphthongTimerSamples > 0 && --diphthongTimerSamples == 0
            && stage == Stage::Vowel)
        {
            // Diphthong second half (SPEC 3.2): the glide starts
            // after the vowel has established itself, since the
            // note length is not known in advance.
            diphthongGlideStarted = true;
            // Slow continuous approach (v1.11.0): a fast
            // late jump read as two separate vowels.
            formantTau = 0.090f;
            updateVowelTarget();
        }

        // Lyrics-mode syllable timers: glide during the vowel,
        // coda after a long hold or when due (note already off).
        ++syllableAgeSamples;
        if (stage == Stage::Vowel)
        {
            ++vowelAgeSamples;
            if (glidePending == Cons::Y || glidePending == Cons::W)
            {
                // Start the y/w glide early and move
                // slowly (v1.11.0): waiting 180 ms then
                // jumping with tau 30 ms split aI/aU into
                // two vowels ("a-i", "a-u").
                if (vowelAgeSamples > (int) (0.07 * sampleRate))
                {
                    glideCons = glidePending;
                    glidePending = Cons::None;
                    formantTau = 0.055f;
                    updateVowelTarget();
                }
            }
            if (pendingCodaCount > 0 && ! codaActive
                && ((codaDue && vowelAgeSamples > (int) (0.08 * sampleRate))
                    || (heldCount > 0
                        && syllableAgeSamples > (int) (0.85 * sampleRate))))
                triggerPendingCoda();
            // Coda fragment (v1.6.0; tightened v1.11.0):
            // the schwa under the fragment consonants
            // decays after ~35 ms to near silence, so the
            // fragment ends on the consonant ("t", "d")
            // instead of a vowel ("tu", "du" - the user's
            // "soundo" report). The consonant onset has
            // already sounded by then.
            if (shortVowelActive
                && vowelAgeSamples > (int) (0.035 * sampleRate))
            {
                gainTargets.voice = 0.02f;
                gainTargets.nasal = 0.0f;
                gainTargets.noiseForm = 0.0f;
            }
        }

        // Gain smoothing (~3 ms, cached coefficient).
        const float gc = coeffGain;
        auto smoothG = [gc] (float& cur, float target) { cur += (target - cur) * gc; };
        smoothG (gains.voice, gainTargets.voice);
        smoothG (gains.nasal, gainTargets.nasal);
        smoothG (gains.noiseForm, gainTargets.noiseForm);
        smoothG (gains.hp, gainTargets.hp);
        smoothG (gains.sh, gainTargets.sh);
        smoothG (gains.mid, gainTargets.mid);
        smoothG (gains.low, gainTargets.low);
        // Gate moves faster (~1.5 ms) so stop closures stay silent
        // even though FOF grains launched earlier are still ringing.
        gains.gate += (gainTargets.gate - gains.gate) * coeffGate;
        if (stage == Stage::Burst || stage == Stage::FricationBurst)
        {
            gainTargets.hp *= burstDecayCoeff;
            gainTargets.sh *= burstDecayCoeff;
            gainTargets.mid *= burstDecayCoeff;
            gainTargets.low *= burstDecayCoeff;
        }
        if (aspirationSamplesLeft > 0)
        {
            --aspirationSamplesLeft;
            const float t = (float) aspirationSamplesLeft
                            / (float) juce::jmax (1, aspirationTotal);
            gainTargets.noiseForm = breathNoiseLevel()
                                    + (aspirationStart - breathNoiseLevel()) * t;
        }
        // Global envelope for the noise bus (attack 5 ms, release 35 ms).
        const float envTarget = (heldCount > 0 || codaActive) ? 1.0f : 0.0f;
        globalEnv += (envTarget - globalEnv)
                     * (envTarget > globalEnv ? coeffEnvAttack
                                              : coeffEnvRelease);

        // Formant trajectory slew (coefficient cached by tau).
        if (formantTau != cachedFormantTau)
        {
            cachedFormantTau = formantTau;
            coeffFormant = 1.0f - std::exp (-1.0f / (formantTau * sr));
        }
        const float fc = coeffFormant;
        for (int i = 0; i < 5; ++i)
        {
            formantFreq[i] += (formantTarget[i] - formantFreq[i]) * fc;
            formantGain[i] += (formantGainTarget[i] - formantGain[i]) * fc;
        }

        // Per-voice stereo accumulators (FOF grains mix into these).
        float accum[maxVoices][2] = {};

        const float formantScale = 1.0f + smFormantPct * 0.01f;
        const float bandwidthScale = juce::jlimit (0.5f, 2.0f, smBandwidthPct * 0.01f);
        if (params.glideMs != cachedGlideMs)
        {
            cachedGlideMs = params.glideMs;
            const float glideTau = juce::jmax (0.001f, params.glideMs * 0.001f / 3.0f);
            coeffGlide = 1.0f - std::exp (-1.0f / (glideTau * sr));
        }
        const float glideCoeff = coeffGlide;

        // Per-sample engine constants shared by every sub-voice
        // (v1.0.3): VOSIM decay powers and pulse cap, PAF skirt
        // multiplier. Previously recomputed with pow() for every
        // formant of every sub-voice.
        VosimConsts vosimConsts;
        {
            const float decayBase = 0.55f + 0.40f * (smGrain * 0.01f);
            vosimConsts.decay = std::pow (decayBase, bandwidthScale);
            vosimConsts.decayPow[0] = 1.0f;
            for (int i = 1; i <= 16; ++i)
                vosimConsts.decayPow[i] = vosimConsts.decayPow[i - 1]
                                          * vosimConsts.decay;
            vosimConsts.invOneMinusDecay =
                1.0f / juce::jmax (0.01f, 1.0f - vosimConsts.decay);
            vosimConsts.cap = (int) std::lround (
                2.0 + juce::jlimit (0.0f, 100.0f, smGrain) * 0.14);
        }
        const float pafBwMult = std::pow (2.0f, (smGrain - 50.0f) / 50.0f);

        for (int vi = 0; vi < maxVoices; ++vi)
        {
            auto& v = voices[(size_t) vi];
            if (! v.active)
                continue;
            // Envelope: always from the current level.
            v.env += (v.envTarget - v.env)
                     * (v.envTarget > v.env ? coeffVoiceAttack
                                            : coeffVoiceRelease);
            if (! v.held && v.env < 0.0005f)
            {
                v.active = false;
                v.env = 0.0f;
                continue;
            }
            if (stage == Stage::Vowel)
                v.vibRamp = juce::jmin (1.0f, v.vibRamp + 1.0f / (0.35f * sr));
            v.noteFloat += (v.targetNote - v.noteFloat)
                           * (v.portaCoeff > 0.0f ? v.portaCoeff
                                                  : glideCoeff);
            // Brightness multipliers depend on the voice (velocity
            // brightness), not the sub-voice: compute once here
            // instead of 3 pow() per sub-voice.
            const float bright = smBrightness + v.velBright * 30.0f;
            float brightMult[5];
            for (int i = 0; i < 5; ++i)
                brightMult[i] = brightnessMult (i, bright);

            for (int si = 0; si < v.subCount; ++si)
            {
                auto& sub = v.subs[(size_t) si];
                sub.vibPhase += params.vibratoRateHz * sub.vibRateFactor / sampleRate;
                if (sub.vibPhase >= 1.0) sub.vibPhase -= 1.0;
                const float depthCents = (params.vibratoDepthCents + modWheel * 100.0f)
                                         * v.vibRamp;
                const float vibSemis = depthCents * 0.01f
                    * std::sin (2.0f * juce::MathConstants<float>::pi * (float) sub.vibPhase);
                const float detuneSemis = sub.detunePattern * smDetuneCents * 0.01f;
                const double f0 = 440.0 * std::exp2 (
                    ((double) v.noteFloat + pitchBend + vibSemis + detuneSemis - 69.0) / 12.0);

                // Effective formants for this sub-voice.
                float effFreq[5], effAmp[5], effBw[5];
                for (int i = 0; i < 5; ++i)
                {
                    float f = formantFreq[i] * formantScale * sub.formantScale;
                    if (i == 0 && f0 > (double) f)
                        f = (float) (f0 * 1.03); // F1 resonance tuning
                    effFreq[i] = f;
                    const float nyqFade = juce::jlimit (0.0f, 1.0f,
                        (0.5f * sr - f) / (0.05f * sr));
                    effAmp[i] = formantGain[i] * brightMult[i] * nyqFade;
                    if (i == 0)
                        effAmp[i] *= 1.0f + gains.nasal;
                    effBw[i] = baseBandwidth[i] * bandwidthScale;
                }
                const float pan = sub.panPattern * smWidthPct * 0.01f;
                const float panL = std::sqrt (juce::jmax (0.0f, 0.5f * (1.0f - pan)));
                const float panR = std::sqrt (juce::jmax (0.0f, 0.5f * (1.0f + pan)));

                sub.phase += f0 / sampleRate;
                const bool periodStart = sub.phase >= 1.0;
                if (periodStart)
                    sub.phase -= std::floor (sub.phase);

                switch ((Engine) v.engine)
                {
                    case Engine::FOF:
                        if (periodStart && gains.voice > 0.001f)
                        {
                            // Fractional onset: the wrap happened
                            // sub.phase of a period ago (< 1 sample),
                            // so start the grains already aged by
                            // that fraction instead of quantising
                            // the launch to the sample grid (which
                            // would jitter the period audibly).
                            const float delaySamples = (float) (sub.phase * sampleRate / f0);
                            launchGrains (vi, f0, effFreq, effAmp, effBw,
                                          panL, panR, delaySamples);
                        }
                        break;
                    case Engine::VOSIM:
                    {
                        const float s = renderVosim (sub.phase, f0, effFreq, effAmp,
                                                     vosimConsts)
                                        * gains.voice;
                        accum[vi][0] += s * panL;
                        accum[vi][1] += s * panR;
                        break;
                    }
                    case Engine::PAF:
                    {
                        const float s = renderPaf (sub.phase, f0, effFreq, effAmp, effBw,
                                                   pafBwMult)
                                        * gains.voice;
                        accum[vi][0] += s * panL;
                        accum[vi][1] += s * panR;
                        break;
                    }
                }
            }
        }

        // FOF grain pool: iterate only the active grains
        // (v1.0.3). Scanning all 768 pool slots every sample --
        // including in VOSIM/PAF, where no grains exist -- was a
        // fixed cost on every engine. Summation order changes,
        // so output can differ in the last float bits only.
        for (int gi = 0; gi < activeGrainCount; )
        {
            auto& g = grains[(size_t) activeGrains[(size_t) gi]];
            float attackEnv = 1.0f;
            if (g.age < g.attackSamples)
            {
                attackEnv = 0.5f * (1.0f - g.atkCos);
                const float nc = g.atkCos * g.atkRotCos - g.atkSin * g.atkRotSin;
                const float ns = g.atkCos * g.atkRotSin + g.atkSin * g.atkRotCos;
                g.atkCos = nc; g.atkSin = ns;
            }
            const float s = g.zi * attackEnv;
            accum[g.voiceIdx][0] += s * g.panL;
            accum[g.voiceIdx][1] += s * g.panR;
            const float nzr = g.zr * g.rotR - g.zi * g.rotI;
            const float nzi = g.zr * g.rotI + g.zi * g.rotR;
            g.zr = nzr; g.zi = nzi;
            if (++g.age >= g.lifeSamples)
            {
                g.active = false;
                g.inActiveList = false;
                activeGrains[(size_t) gi] =
                    activeGrains[(size_t) --activeGrainCount];
                continue; // swapped-in grain still needs its sample
            }
            ++gi;
        }

        float mixL = 0.0f, mixR = 0.0f;
        const float voiceGate = gains.gate;
        for (int vi = 0; vi < maxVoices; ++vi)
        {
            const auto& v = voices[(size_t) vi];
            if (! v.active)
                continue;
            mixL += accum[vi][0] * v.env * voiceGate;
            mixR += accum[vi][1] * v.env * voiceGate;
        }

        // Noise bus: consonant colour channels + formant-coloured
        // breath / h noise.
        const float noise = nextNoise() * 0.5f;
        float noiseOut = noiseHp.process (noise * gains.hp) * 0.85f
                       + noiseSh.process (noise * gains.sh) * 0.85f
                       + noiseMid.process (noise * gains.mid) * 0.85f
                       + noiseLow.process (noise * gains.low) * 0.85f;
        if (--noiseFormCoeffCountdown <= 0)
        {
            noiseFormCoeffCountdown = 32;
            for (int i = 0; i < 3; ++i)
            {
                const float f = juce::jlimit (60.0f, sr * 0.45f,
                                              formantFreq[i] * formantScale);
                noiseFormFilters[(size_t) i].setResonator (f, baseBandwidth[i] * 1.6f, sampleRate);
            }
        }
        float noiseForm = 0.0f;
        for (int i = 0; i < 3; ++i)
            noiseForm += noiseFormFilters[(size_t) i].process (noise)
                         * formantGain[i] * (i == 0 ? 2.2f : 1.6f);
        noiseOut += noiseForm * gains.noiseForm * 0.55f;
        noiseOut *= globalEnv;

        // Internal master trim (-5.2 dB, not a preset value):
        // lyrics mode sustains the vowel to note-off and codas
        // overlap the next syllable, which measured peak ~0.95 /
        // RMS ~0.41 on the sample song at the old trim.
        constexpr float masterTrim = 0.55f;
        float l = (mixL + noiseOut) * expression * masterTrim;
        float r = (mixR + noiseOut) * expression * masterTrim;
        // Soft-clip ceiling 0.85 (was 0.95): with the trim
        // above the sample song peaks at the ceiling, so keep
        // clear headroom instead of riding 0.95.
        l = 0.85f * std::tanh (l / 0.85f) * smOutputGain;
        r = 0.85f * std::tanh (r / 0.85f) * smOutputGain;
        if (! std::isfinite (l) || ! std::isfinite (r))
        {
            panic();
            outL = outR = 0.0f;
            return;
        }
        outL = l;
        outR = r;
    }

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        float lastFreq = -1, lastQ = -1;
        void reset() { x1 = x2 = y1 = y2 = 0; }
        void setCoeffs (float nb0, float nb1, float nb2, float na1, float na2)
        { b0 = nb0; b1 = nb1; b2 = nb2; a1 = na1; a2 = na2; }
        // RBJ bandpass, constant 0 dB peak gain.
        void setResonator (float freq, float bandwidth, double sr)
        {
            const float q = juce::jmax (0.5f, freq / bandwidth);
            if (std::abs (freq - lastFreq) < 0.5f && std::abs (q - lastQ) < 0.01f)
                return;
            lastFreq = freq; lastQ = q;
            const float w = 2.0f * juce::MathConstants<float>::pi * freq / (float) sr;
            const float alpha = std::sin (w) / (2.0f * q);
            const float a0 = 1.0f + alpha;
            setCoeffs (alpha / a0, 0.0f, -alpha / a0, -2.0f * std::cos (w) / a0,
                       (1.0f - alpha) / a0);
        }
        float process (float x)
        {
            const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            if (std::abs (y1) < 1.0e-15f) y1 = 0.0f;
            if (std::abs (y2) < 1.0e-15f) y2 = 0.0f;
            return y;
        }
    };

    static void setButterworth (Biquad& f, int type, float freq, float q, double sr)
    {
        // type: 0 lowpass, 1 highpass, 2 bandpass (constant 0 dB peak)
        const float w = 2.0f * juce::MathConstants<float>::pi * freq / (float) sr;
        const float alpha = std::sin (w) / (2.0f * q);
        const float cw = std::cos (w);
        const float a0 = 1.0f + alpha;
        if (type == 0)
            f.setCoeffs ((1 - cw) * 0.5f / a0, (1 - cw) / a0, (1 - cw) * 0.5f / a0,
                         -2 * cw / a0, (1 - alpha) / a0);
        else if (type == 1)
            f.setCoeffs ((1 + cw) * 0.5f / a0, -(1 + cw) / a0, (1 + cw) * 0.5f / a0,
                         -2 * cw / a0, (1 - alpha) / a0);
        else
            f.setCoeffs (alpha / a0, 0.0f, -alpha / a0, -2 * cw / a0, (1 - alpha) / a0);
        f.lastFreq = freq; f.lastQ = q;
    }
    static void setBandpassEdges (Biquad& f, float lo, float hi, double sr)
    {
        const float centre = std::sqrt (lo * hi);
        const float q = centre / juce::jmax (1.0f, hi - lo);
        setButterworth (f, 2, centre, juce::jmax (0.4f, q), sr);
    }

    void setupFixedFilters()
    {
        // v1.0.1 consonant clarity: the high band used to be a
        // highpass running to Nyquist, which pushed fricative
        // spectral centroids above 10 kHz and blurred s/sh/th/f
        // together. All four colour bands are now bandpasses
        // with separated centres (s ~6.5 kHz, sh ~3.2 kHz).
        setBandpassEdges (noiseHp, 4500.0f, 9500.0f, sampleRate);
        setBandpassEdges (noiseSh, 1500.0f, 3500.0f, sampleRate);
        setBandpassEdges (noiseMid, 900.0f, 2800.0f, sampleRate);
        setBandpassEdges (noiseLow, 300.0f, 1200.0f, sampleRate);
        for (auto& f : noiseFormFilters)
            f.lastFreq = -1.0f;
    }

    struct VowelDef { float f[5]; float g[5]; };
    static VowelDef vowelFormants (int vowel)
    {
        // SPEC 3.2 initial table (F1/F2/F3 from the spec, F4/F5
        // carried over from the Japanese version) with starting
        // gains; both are expected to need one tuning round after
        // listening. Diphthongs eI (2) and oU (7) hold their
        // starting values here; diphthongEnd() gives the target.
        static const VowelDef table[12] = {
            { { 270, 2290, 3010, 3500, 4500 }, { 0.45f, 0.85f, 0.55f, 0.25f, 0.12f } }, // i  see
            { { 390, 1990, 2550, 3400, 4500 }, { 0.55f, 0.80f, 0.50f, 0.22f, 0.10f } }, // ih sit
            { { 500, 1900, 2600, 3400, 4500 }, { 0.70f, 0.75f, 0.45f, 0.20f, 0.10f } }, // eI say (start)
            { { 610, 1770, 2490, 3400, 4500 }, { 0.90f, 0.65f, 0.40f, 0.20f, 0.10f } }, // eh set
            { { 860, 1720, 2410, 3400, 4500 }, { 1.00f, 0.60f, 0.35f, 0.18f, 0.09f } }, // ae sat
            { { 730, 1090, 2440, 3400, 4500 }, { 1.00f, 0.55f, 0.30f, 0.16f, 0.08f } }, // ah father
            { { 570,  840, 2410, 3400, 4500 }, { 0.95f, 0.50f, 0.28f, 0.14f, 0.07f } }, // aw law
            { { 570,  840, 2410, 3400, 4500 }, { 0.95f, 0.50f, 0.28f, 0.14f, 0.07f } }, // oU go (start)
            { { 440, 1020, 2240, 3400, 4500 }, { 0.75f, 0.50f, 0.28f, 0.13f, 0.07f } }, // uh put
            { { 300,  870, 2240, 3400, 4500 }, { 0.70f, 0.50f, 0.25f, 0.12f, 0.06f } }, // oo too
            { { 640, 1190, 2390, 3400, 4500 }, { 0.95f, 0.50f, 0.30f, 0.15f, 0.08f } }, // u2 cup
            { { 500, 1400, 2500, 3400, 4500 }, { 0.80f, 0.50f, 0.30f, 0.15f, 0.08f } }, // schwa about
        };
        return table[juce::jlimit (0, 11, vowel)];
    }
    // Diphthong end points (SPEC 3.2): eI -> ih, oU -> uh.
    static bool diphthongEnd (int vowel, float endF[3])
    {
        if (vowel == 2) { endF[0] = 390; endF[1] = 1990; endF[2] = 2550; return true; }
        if (vowel == 7) { endF[0] = 440; endF[1] = 1020; endF[2] = 2240; return true; }
        return false;
    }
    static constexpr float baseBandwidth[5] = { 90.0f, 110.0f, 160.0f, 220.0f, 300.0f };

    // Consonant locus depends on the following vowel (lesson
    // carried over from the Japanese version v1.0.1): a fixed
    // high F2 locus sweeps down to a back vowel like a y-glide,
    // so plain-consonant loci are capped at the vowel's own F2
    // plus a consonant-specific margin. The cap only bites
    // before back vowels; before front vowels the original locus
    // stands. Velars move most with the following vowel, so k/g
    // get the widest margin but still track the vowel.
    static void locusFormants (Cons cons, int vowel, float& f1, float& f2)
    {
        switch (cons)
        {
            case Cons::K: case Cons::G:   f1 = 250; f2 = 2300; break;
            case Cons::T: case Cons::D:   f1 = 250; f2 = 1700; break;
            case Cons::P: case Cons::B:   f1 = 250; f2 = 800;  break;
            case Cons::F: case Cons::V:   f1 = 320; f2 = 1100; break;
            case Cons::TH: case Cons::DH: f1 = 300; f2 = 1400; break;
            case Cons::S: case Cons::Z:   f1 = 300; f2 = 1800; break;
            case Cons::SH: case Cons::ZH: f1 = 300; f2 = 2100; break;
            case Cons::H:                 f1 = 350; f2 = 1400; break;
            case Cons::CH: case Cons::J:  f1 = 280; f2 = 2100; break;
            case Cons::M:                 f1 = 280; f2 = 1000; break;
            case Cons::N:                 f1 = 280; f2 = 1600; break;
            case Cons::NG:                f1 = 280; f2 = 1100; break;
            case Cons::L:                 f1 = 350; f2 = 1350; break;
            case Cons::R:                 f1 = 350; f2 = 1100; break;
            case Cons::W:                 f1 = 300; f2 = 600;  break;
            case Cons::Y:                 f1 = 270; f2 = 2300; break;
            default:                      f1 = 400; f2 = 1400; break;
        }
        float margin = -1.0f; // <0: no cap (glide / already low)
        switch (cons)
        {
            case Cons::K: case Cons::G:   margin = 450.0f; break;
            case Cons::T: case Cons::D:   margin = 500.0f; break;
            case Cons::S: case Cons::Z:   margin = 550.0f; break;
            case Cons::SH: case Cons::ZH:
            case Cons::CH: case Cons::J:  margin = 500.0f; break;
            case Cons::TH: case Cons::DH: margin = 400.0f; break;
            case Cons::F: case Cons::V:   margin = 350.0f; break;
            case Cons::N:                 margin = 450.0f; break;
            case Cons::L:                 margin = 300.0f; break;
            case Cons::R:                 margin = 300.0f; break;
            case Cons::H:                 margin = 350.0f; break;
            default: break;
        }
        if (margin >= 0.0f)
            f2 = juce::jmin (f2, vowelFormants (vowel).f[1] + margin);
    }

    // One consonant segment's total duration in seconds (closure
    // + burst for stops/affricates), before Consonant Time and
    // cluster compression (SPEC 5).
    static float segmentDuration (Cons cons, bool coda)
    {
        // v1.0.1: longer closures / frication so word-initial
        // and word-final consonants survive as cues (Gemini
        // blind check 2026-12-30: sh/th/dh/ch/j onsets and
        // t/b/ng codas were mostly lost at v1.0.0 lengths).
        if (isVoicelessStop (cons) || isVoicedStop (cons))
            return coda ? 0.110f
                        : (cons == Cons::K || cons == Cons::G) ? 0.095f : 0.090f;
        if (isAffricate (cons))
            return coda ? 0.140f : 0.155f;
        if (cons == Cons::TH || cons == Cons::DH)
            return coda ? 0.130f : 0.155f; // weak frication: longest
        if (cons == Cons::S || cons == Cons::Z
            || cons == Cons::SH || cons == Cons::ZH)
            return coda ? 0.115f : 0.135f;
        if (cons == Cons::F || cons == Cons::V)
            return coda ? 0.110f : 0.120f;
        if (cons == Cons::H)
            return 0.110f;
        if (isNasal (cons))
            return coda ? 0.115f : 0.080f;
        if (cons == Cons::L || cons == Cons::R)
            return coda ? 0.105f : 0.085f;
        if (cons == Cons::W || cons == Cons::Y)
            return coda ? 0.070f : 0.060f;
        return 0.0f;
    }
    static float burstDuration (Cons cons, bool coda)
    {
        // v1.0.1: affricate frication 80/70 ms (was 55/50);
        // stop bursts longer and no longer near-inaudible in
        // coda position (was 14-18 ms there).
        if (isAffricate (cons))
            return coda ? 0.070f : 0.080f;
        if (isVoicedStop (cons))
            return coda ? 0.024f : 0.020f; // small but audible release
        if (cons == Cons::K)
            return coda ? 0.030f : 0.040f;
        return coda ? 0.028f : 0.032f;
    }

    // Minimum segment length inside a compressed cluster
    // (v1.0.1): fricatives keep enough noise to be identified,
    // stops keep a closure + burst, glides stay short.
    static float segmentFloor (Cons cons)
    {
        if (isAffricate (cons)) return 0.095f;
        if (isFricative (cons)) return 0.070f;
        if (isVoicelessStop (cons) || isVoicedStop (cons)) return 0.055f;
        if (isNasal (cons)) return 0.055f;
        return 0.045f; // l / r / w / y
    }
    // Fit the queued onset into capSec: floors first, then the
    // remaining time shared in proportion to the excess over
    // each floor. Single consonants keep their full length.
    void computeSeqDurations (bool coda, float capSec)
    {
        float total = 0.0f, floorTotal = 0.0f;
        for (int i = 0; i < seqCount; ++i)
        {
            seqDur[(size_t) i] = segmentDuration (seqCons[(size_t) i], coda);
            total += seqDur[(size_t) i];
            floorTotal += segmentFloor (seqCons[(size_t) i]);
        }
        if (total <= capSec || seqCount <= 1)
            return;
        const float spare = juce::jmax (0.0f, capSec - floorTotal);
        const float excess = juce::jmax (0.001f, total - floorTotal);
        for (int i = 0; i < seqCount; ++i)
        {
            const float fl = segmentFloor (seqCons[(size_t) i]);
            seqDur[(size_t) i] = fl + spare * (seqDur[(size_t) i] - fl) / excess;
        }
    }
    // Exposed for tests: fitted cluster segment durations.
    static float clusterSegmentDuration (Cons a, Cons b, Cons c, int index)
    {
        PluginDSP d;
        d.seqCount = 3;
        d.seqCons = { a, b, c };
        d.computeSeqDurations (false, 0.180f);
        return d.seqDur[(size_t) juce::jlimit (0, 2, index)];
    }
    static float consonantBurstDuration (Cons cons, bool coda)
    {
        return burstDuration (cons, coda);
    }

    static float brightnessMult (int formantIndex, float brightness)
    {
        if (formantIndex < 2)
            return 1.0f;
        const float t = juce::jlimit (-1.2f, 1.2f, (brightness - 50.0f) / 50.0f);
        return std::pow (2.0f, t * 0.55f * (float) (formantIndex - 1));
    }

    enum class Stage
    {
        Idle, Closure, Burst, FricationBurst, Frication, NasalMurmur,
        GlideSeg, Vowel, BreathSeg, Release
    };
    struct Gains
    {
        float voice = 0, nasal = 0, noiseForm = 0;
        float hp = 0, sh = 0, mid = 0, low = 0;
        float gate = 0;
    };

    struct SubVoice
    {
        double phase = 0.0;          // pitch period phase 0..1
        double vibPhase = 0.0;
        float vibRateFactor = 1.0f;
        float detunePattern = 0.0f;  // -1..1, scaled by Detune knob
        float panPattern = 0.0f;     // -1..1, scaled by Width knob
        float formantScale = 1.0f;
    };
    struct NoteVoice
    {
        bool active = false;
        bool held = false;
        int note = -1;
        int engine = 0;
        int subCount = 1;
        std::array<SubVoice, maxSubVoices> subs {};
        float noteFloat = 60.0f;
        float targetNote = 60.0f;
        // Portamento pitch-approach coefficient for this
        // voice (v1.8.0); 0 = use the Glide knob coefficient.
        float portaCoeff = 0.0f;
        float env = 0.0f;
        float envTarget = 0.0f;
        float velGain = 1.0f;
        // Velocity gain before stress scaling (v1.11.0):
        // portamento inherits this, so stress gain does
        // not compound syllable after syllable in legato.
        float baseVelGain = 1.0f;
        float velBright = 0.0f;
        float vibRamp = 0.0f;
        std::uint64_t age = 0;
    };
    struct Grain
    {
        bool active = false;
        bool inActiveList = false;
        int voiceIdx = 0;
        float panL = 0.7071f, panR = 0.7071f;
        float zr = 0, zi = 0;              // decaying complex sinusoid
        float rotR = 1, rotI = 0;          // per-sample rotation x decay
        float atkCos = 1, atkSin = 0;      // attack raised-cosine state
        float atkRotCos = 1, atkRotSin = 0;
        int age = 0;
        int attackSamples = 1;
        int lifeSamples = 1;
    };

    float breathNoiseLevel() const
    {
        return juce::jlimit (0.0f, 1.0f, smBreathPct * 0.01f) * 0.45f;
    }
    float consonantGain() const
    {
        return juce::Decibels::decibelsToGain (params.consonantLevelDb);
    }
    float codaGain() const
    {
        return juce::Decibels::decibelsToGain (params.codaLevelDb);
    }
    // Portamento capture (v1.8.0): valid only for a single
    // held melody note overlapped by a different pitch.
    // Chords (several held notes), same pitch, and
    // non-overlapping transitions never slide, so the
    // existing chord / crossfade behaviour is untouched.
    float portamentoCoeffFor (float velocity, int note,
                              float fromNote)
    {
        if (! params.portamento
            || std::abs ((float) note - fromNote) < 0.01f)
            return 0.0f;
        lastPortamentoTimeMs = portamentoTimeMs (velocity);
        const float tau = juce::jmax (0.001f,
                                      lastPortamentoTimeMs * 0.001f / 3.0f);
        return 1.0f - std::exp (-1.0f / (tau * (float) sampleRate));
    }
    PortaInfo capturePortamento (int note, float velocity)
    {
        PortaInfo info;
        if (! params.portamento || heldCount != 1
            || stage == Stage::Idle || stage == Stage::Release)
            return info;
        const auto* v = findHeldVoice (heldNotes[0]);
        if (v == nullptr)
            return info;
        info.coeff = portamentoCoeffFor (velocity, note, v->noteFloat);
        if (info.coeff <= 0.0f)
            return info;
        info.valid = true;
        info.fromNote = v->noteFloat;
        info.timeMs = lastPortamentoTimeMs;
        info.velGain = v->baseVelGain;
        info.velBright = v->velBright;
        return info;
    }
    // Move the single sounding pitch to a new note
    // (mono join / return / collapse). Portamento on +
    // one held voice: retarget that voice in place and
    // slide (velocity sets the time only, volume kept).
    // Otherwise crossfade: old voices release over
    // ~90 ms while the new voice attacks.
    void monoRetargetVoice (int note, float velocity)
    {
        float fromNote = -1.0f;
        float keepGain = 1.0f, keepBright = 0.0f;
        if (heldCount > 0)
            if (const auto* v = findHeldVoice (heldNotes[heldCount - 1]))
            {
                fromNote = v->noteFloat;
                keepGain = v->velGain;
                keepBright = v->velBright;
            }
        if (params.portamento && heldCount == 1 && fromNote >= 0.0f)
        {
            if (auto* v = findHeldVoice (heldNotes[0]))
            {
                const float coeff = portamentoCoeffFor (velocity, note,
                                                         fromNote);
                removeHeld (heldNotes[0]);
                v->note = note;
                v->targetNote = (float) note;
                v->portaCoeff = coeff;
                if (coeff <= 0.0f)
                {
                    v->velGain = velocityGainFor (velocity);
                    v->envTarget = v->velGain;
                }
                pushHeld (note);
                return;
            }
        }
        const float coeff = fromNote >= 0.0f
            ? portamentoCoeffFor (velocity, note, fromNote) : 0.0f;
        releaseAllVoices();
        heldCount = 0;
        startVoice (note, velocity);
        pushHeld (note);
        if (coeff > 0.0f)
            if (auto* v = findHeldVoice (note))
            {
                v->noteFloat = fromNote;
                v->targetNote = (float) note;
                v->portaCoeff = coeff;
                v->velGain = keepGain;
                v->envTarget = keepGain;
                v->velBright = keepBright;
            }
    }
    void releaseAllVoices()
    {
        for (auto& v : voices)
            if (v.active) { v.held = false; v.envTarget = 0.0f; }
    }
    float velocityGainFor (float velocity) const
    {
        const float sens = juce::jlimit (0.0f, 1.0f, params.velSensPct * 0.01f);
        const float curve = std::pow (juce::jlimit (0.0f, 1.0f, velocity), 1.2f);
        return (1.0f - sens) * 0.85f + sens * (0.30f + 0.70f * curve);
    }

    // Deterministic pseudo random in -1..1 from note/onset/sub.
    static float hashRand (int note, std::uint64_t onset, int sub, int salt)
    {
        std::uint32_t h = (std::uint32_t) (note * 2654435761u)
                        ^ (std::uint32_t) (onset * 2246822519u)
                        ^ (std::uint32_t) ((sub + 1) * 3266489917u)
                        ^ (std::uint32_t) ((salt + 1) * 668265263u);
        h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
        return (float) (h & 0xffffff) / (float) 0x800000 - 1.0f;
    }

    void startVoice (int note, float velocity)
    {
        // A same-pitch voice still marked held would lose its
        // held-list entry to pushHeld() below and sustain
        // forever; release it first (v1.7.1).
        for (auto& v : voices)
            if (v.active && v.held && v.note == note)
            {
                v.held = false;
                v.envTarget = 0.0f;
            }
        // Find a free voice, else steal the quietest / oldest.
        int idx = -1;
        for (int i = 0; i < maxVoices; ++i)
            if (! voices[(size_t) i].active) { idx = i; break; }
        if (idx < 0)
        {
            float bestScore = 1.0e30f;
            for (int i = 0; i < maxVoices; ++i)
            {
                const auto& v = voices[(size_t) i];
                const float score = v.env * 1000.0f
                                    + (float) (onsetCounter - v.age) * 0.001f
                                    + (v.held ? 100.0f : 0.0f);
                if (score < bestScore) { bestScore = score; idx = i; }
            }
        }
        auto& v = voices[(size_t) idx];
        const float keepEnv = v.active ? v.env : 0.0f; // steal/retrigger: no env reset
        v = NoteVoice {};
        v.active = true;
        v.held = true;
        v.note = note;
        v.engine = juce::jlimit (0, 2, params.engine);
        v.subCount = juce::jlimit (1, maxSubVoices, params.voices);
        v.noteFloat = v.targetNote = (float) note;
        v.env = keepEnv;
        v.baseVelGain = velocityGainFor (velocity);
        v.velGain = v.baseVelGain * currentSyllableGain;
        v.envTarget = v.velGain;
        v.velBright = juce::jlimit (0.0f, 1.0f, velocity)
                      * juce::jlimit (0.0f, 1.0f, params.velSensPct * 0.01f);
        v.vibRamp = 0.0f;
        v.age = onsetCounter;
        for (int si = 0; si < v.subCount; ++si)
        {
            auto& sub = v.subs[(size_t) si];
            const float spread = v.subCount > 1
                ? ((float) si / (float) (v.subCount - 1) * 2.0f - 1.0f) : 0.0f;
            sub.detunePattern = juce::jlimit (-1.0f, 1.0f,
                spread * 0.8f + hashRand (note, onsetCounter, si, 1) * 0.35f);
            sub.panPattern = juce::jlimit (-1.0f, 1.0f,
                spread * 0.85f + hashRand (note, onsetCounter, si, 2) * 0.25f);
            sub.formantScale = 1.0f + hashRand (note, onsetCounter, si, 3) * 0.025f;
            sub.vibRateFactor = 1.0f + hashRand (note, onsetCounter, si, 4) * 0.04f;
            sub.vibPhase = 0.5 + 0.5 * hashRand (note, onsetCounter, si, 5);
            sub.phase = v.subCount > 1
                ? 0.5 + 0.5 * hashRand (note, onsetCounter, si, 6) : 0.0;
        }
        ++onsetCounter;
    }

    NoteVoice* findHeldVoice (int note)
    {
        for (auto& v : voices)
            if (v.active && v.held && v.note == note)
                return &v;
        return nullptr;
    }
    void releaseVoiceForNote (int note)
    {
        if (auto* v = findHeldVoice (note))
        {
            v->held = false;
            v->envTarget = 0.0f;
        }
    }
    void pushHeld (int note)
    {
        removeHeld (note);
        if (heldCount < (int) heldNotes.size())
            heldNotes[(size_t) heldCount++] = note;
    }
    void removeHeld (int note)
    {
        for (int i = 0; i < heldCount; ++i)
            if (heldNotes[(size_t) i] == note)
            {
                for (int j = i + 1; j < heldCount; ++j)
                    heldNotes[(size_t) j - 1] = heldNotes[(size_t) j];
                --heldCount;
                return;
            }
    }

    // --- Engines ---
    void launchGrains (int voiceIdx, double f0,
                       const float effFreq[5], const float effAmp[5],
                       const float effBw[5], float panL, float panR,
                       float delaySamples)
    {
        const float sr = (float) sampleRate;
        // Grain knob: attack time 8 ms (soft) .. 0.7 ms (hard).
        const float attackSec = 0.008f * std::pow (0.0875f, smGrain * 0.01f);
        const int attackSamples = juce::jmax (1, (int) (attackSec * sr));
        const float atkStep = juce::MathConstants<float>::pi / (float) attackSamples;
        // Overlap grows as f0 rises; pull the launch level down so
        // the steady vowel level stays roughly pitch-independent.
        const float f0Norm = juce::jlimit (0.55f, 1.5f,
                                           std::sqrt (180.0f / (float) juce::jmax (40.0, f0)));
        for (int i = 0; i < 5; ++i)
        {
            if (effAmp[i] <= 0.0005f || effFreq[i] >= sr * 0.5f)
                continue;
            const int grainIdx = grainCursor;
            auto& g = grains[(size_t) grainIdx];
            grainCursor = (grainCursor + 1) % grainPoolSize;
            if (! g.inActiveList && activeGrainCount < grainPoolSize)
            {
                g.inActiveList = true;
                activeGrains[(size_t) activeGrainCount++] = grainIdx;
            }
            const float alpha = juce::MathConstants<float>::pi * effBw[i]; // decay rate /s
            const float omega = 2.0f * juce::MathConstants<float>::pi * effFreq[i] / sr;
            const float decay = std::exp (-alpha / sr);
            g.active = true;
            g.voiceIdx = voiceIdx;
            g.panL = panL; g.panR = panR;
            const float amp0 = effAmp[i] * fofLevel * f0Norm * gains.voice;
            // Age the grain by the fractional onset delay.
            const float startPhase = omega * delaySamples;
            const float startDecay = std::exp (-alpha * delaySamples / sr);
            g.zr = amp0 * startDecay * std::cos (startPhase);
            g.zi = amp0 * startDecay * std::sin (startPhase);
            g.rotR = decay * std::cos (omega);
            g.rotI = decay * std::sin (omega);
            const float atkPhase = atkStep * delaySamples;
            g.atkCos = std::cos (atkPhase);
            g.atkSin = std::sin (atkPhase);
            g.atkRotCos = std::cos (atkStep);
            g.atkRotSin = std::sin (atkStep);
            g.age = 0;
            g.attackSamples = attackSamples;
            // Life until the decay reaches about -70 dB, capped.
            const float lifeSec = juce::jmin (0.09f, 8.06f / juce::jmax (1.0f, alpha));
            g.lifeSamples = juce::jmax (attackSamples + 1, (int) (lifeSec * sr));
            ++grainLaunchCount;
        }
    }

    // VOSIM constants shared by all sub-voices within one sample.
    struct VosimConsts
    {
        float decay = 0.75f;
        float decayPow[17] = {}; // decay^0 .. decay^16 (cap max)
        float invOneMinusDecay = 4.0f;
        int cap = 9;
    };

    float renderVosim (double phase, double f0,
                       const float effFreq[5], const float effAmp[5],
                       const VosimConsts& vc) const
    {
        const double tInPeriod = phase / juce::jmax (20.0, f0); // seconds
        float sum = 0.0f;
        for (int i = 0; i < 5; ++i)
        {
            const double fc = effFreq[i];
            if (effAmp[i] <= 0.0005f || fc <= f0)
                continue;
            const int fit = (int) std::floor (fc / f0);
            const int count = juce::jmax (1, juce::jmin (vc.cap, fit));
            const double pulsePos = tInPeriod * fc; // in pulse widths
            const int k = (int) std::floor (pulsePos);
            float value = 0.0f;
            if (k < count)
            {
                const float frac = (float) (pulsePos - k);
                const float s = std::sin (juce::MathConstants<float>::pi * frac);
                value = s * s * vc.decayPow[k];
            }
            // Subtract the train's theoretical mean (DC removal):
            // integral of sin^2 over one pulse is half its width.
            const float mean = 0.5f * (float) (f0 / fc)
                * (1.0f - vc.decayPow[count]) * vc.invOneMinusDecay;
            sum += (value - mean) * effAmp[i];
        }
        return sum * vosimLevel;
    }

    float renderPaf (double phase, double f0,
                     const float effFreq[5], const float effAmp[5],
                     const float effBw[5], float bwMult) const
    {
        const float sr = (float) sampleRate;
        // Float cos() (v1.0.3): double cos() x10 per sub-voice
        // was the PAF bottleneck. The argument is still formed
        // in double so the phase stays accurate at large k.
        const double theta = 2.0 * juce::MathConstants<double>::pi * phase;
        const float sinHalf = (float) std::sin (theta * 0.5);
        float sum = 0.0f;
        for (int i = 0; i < 5; ++i)
        {
            const double fc = effFreq[i];
            if (effAmp[i] <= 0.0005f || fc >= sr * 0.5f)
                continue;
            const double ratio = fc / juce::jmax (20.0, f0);
            const int k = (int) std::floor (ratio);
            const float frac = (float) (ratio - k);
            // Carrier: interpolation between harmonics k and k+1,
            // both phase-aligned (cosine) at the period start.
            // Direct cos() (v1.0.3): the old repeated complex
            // multiplication ran k steps per formant per
            // sub-voice, and k reaches ~30 for low notes.
            const float cosK = std::cos ((float) ((double) k * theta));
            const float cosK1 = std::cos ((float) ((double) (k + 1) * theta));
            const float carrier = (1.0f - frac) * cosK + frac * cosK1;
            // Waveshaped pulse: 1 / (1 + (a sin(theta/2))^2),
            // peak 1 at theta = 0, width set by the bandwidth.
            const float bw = juce::jmax (10.0f, effBw[i] * bwMult);
            const float g = std::exp (-(float) f0 / bw);
            const float a = 2.0f * std::sqrt (g) / juce::jmax (0.01f, 1.0f - g);
            const float x = a * sinHalf;
            const float modulator = 1.0f / (1.0f + x * x);
            sum += modulator * carrier * effAmp[i];
        }
        return sum * pafLevel;
    }

    // --- Articulation timeline ---
    void setFormantTarget (const VowelDef& v)
    {
        for (int i = 0; i < 5; ++i)
        {
            formantTarget[i] = v.f[i];
            formantGainTarget[i] = v.g[i];
        }
    }
    void setFormantCurrent (float f1, float f2, const VowelDef& v)
    {
        formantFreq[0] = f1;
        formantFreq[1] = f2;
        for (int i = 2; i < 5; ++i)
            formantFreq[i] = v.f[i];
        for (int i = 0; i < 5; ++i)
            formantGain[i] = v.g[i];
    }

    void applyVowelMorphIfPending()
    {
        if (! vowelMorphPending.exchange (false))
            return;
        if (stage == Stage::Vowel || stage == Stage::BreathSeg
            || (stage == Stage::Frication && currentCons == Cons::H))
        {
            currentVowel = selectedVowel.load();
            glideCons = Cons::None;
            diphthongGlideStarted = false;
            float endF[3];
            diphthongTimerSamples = diphthongEnd (currentVowel, endF)
                ? (int) (0.08 * sampleRate) : 0;
            formantTau = 0.020f; // ~60 ms morph
            updateVowelTarget();
            if (stage == Stage::Vowel)
                gainTargets.noiseForm = breathNoiseLevel();
        }
        // During a consonant segment the new vowel is picked up
        // when the vowel stage starts (re-read there).
    }

    // Formant target for the sounding vowel, taking the
    // diphthong second half, a y/w glide, r-colouring (F3 drop
    // toward a following r) and dark l (low F2) into account.
    void updateVowelTarget()
    {
        const auto vf = vowelFormants (currentVowel);
        setFormantTarget (vf);
        // Cap the endpoint approach (v1.11.0): reaching
        // the full i/u endpoint made the second half a
        // separate vowel; English glides only part-way
        // on a sung note.
        const float amount = 0.85f * juce::jlimit (0.0f, 1.0f, params.diphthongPct * 0.01f);
        float endF[3];
        if (diphthongGlideStarted && diphthongEnd (currentVowel, endF))
            for (int i = 0; i < 3; ++i)
                formantTarget[i] += (endF[i] - formantTarget[i]) * amount;
        if (glideCons == Cons::Y || glideCons == Cons::W)
        {
            // Glide endpoints: y -> i-like, w -> u-like (SPEC 4.3).
            const float endY[3] = { 270.0f, 2290.0f, 3010.0f };
            const float endW[3] = { 300.0f, 870.0f, 2240.0f };
            const float* e = glideCons == Cons::Y ? endY : endW;
            for (int i = 0; i < 3; ++i)
                formantTarget[i] += (e[i] - formantTarget[i]) * amount;
        }
        if (currentReduction > 0.0f)
        {
            // Unstressed vowel reduction (v1.11.0): pull
            // the formants part-way to schwa so weak
            // syllables lose their full vowel quality.
            const auto schwa = vowelFormants (11);
            const float r = juce::jlimit (0.0f, 1.0f,
                                          currentReduction) * 0.7f;
            for (int i = 0; i < 5; ++i)
            {
                formantTarget[i] += (schwa.f[i] - formantTarget[i]) * r;
                formantGainTarget[i] += (schwa.g[i] - formantGainTarget[i]) * r;
            }
        }
        if (codaActive)
        {
            for (int i = 0; i < seqCount; ++i)
            {
                if (seqCons[(size_t) i] == Cons::R)
                    formantTarget[2] = juce::jmin (formantTarget[2], 1500.0f);
                if (seqCons[(size_t) i] == Cons::L)
                    formantTarget[1] = juce::jmin (formantTarget[1], 750.0f);
                if (seqCons[(size_t) i] == Cons::NG)
                {
                    // Velar pinch: F2/F3 converge before ng so it
                    // does not read as m/n (sing -> seem at v1.0.0).
                    formantTarget[1] = juce::jmax (formantTarget[1], 1850.0f);
                    formantTarget[2] = juce::jmin (formantTarget[2], 2250.0f);
                }
            }
        }
    }

    void articulateOnset()
    {
        currentVowel = selectedVowel.load();
        aspirationSamplesLeft = 0;
        glideCons = Cons::None;
        lastCodaCount = 0;
        seqIsCoda = false;
        seqCount = onsetQueueCount;
        for (int i = 0; i < seqCount; ++i)
            seqCons[(size_t) i] = onsetQueue[(size_t) i];
        onsetQueueCount = 0;
        lastOnsetCount = seqCount;
        for (int i = 0; i < seqCount; ++i)
            lastOnsetCons[(size_t) i] = seqCons[(size_t) i];
        if (seqCount > 0 || breathPending)
            ++articulationCount;
        if (breathPending && seqCount == 0)
        {
            breathPending = false;
            currentCons = Cons::None;
            enterStage (Stage::BreathSeg, 0.0f);
            return;
        }
        breathPending = false;
        if (seqCount == 0)
        {
            currentCons = Cons::None;
            lastOnsetDurationSec = 0.0f;
            enterStage (Stage::Vowel, 0.0f);
            return;
        }
        // Cluster compression (SPEC 4.1): the whole onset fits
        // in about 180 ms at Consonant Time 100%, but v1.0.1
        // gives each segment a floor so the first consonant of
        // str-/spr- is not compressed away (it vanished in the
        // Gemini check). Floors sum below 180 ms for any
        // 3-consonant cluster, so the cap still holds.
        float total = 0.0f;
        for (int i = 0; i < seqCount; ++i)
            total += segmentDuration (seqCons[(size_t) i], false);
        seqScale = 1.0f;
        // Coda fragments (v1.11.0) articulate faster:
        // a full-length cluster onset plus schwa read
        // as its own syllable ("n-du").
        computeSeqDurations (false, shortVowelActive ? 0.120f : 0.180f);
        if (shortVowelActive && seqCount == 1)
            seqDur[0] *= 0.75f;
        const float timeScale = juce::jlimit (0.5f, 2.0f,
                                              params.consonantTimePct * 0.01f);
        float fitted = 0.0f;
        for (int i = 0; i < seqCount; ++i)
            fitted += seqDur[(size_t) i];
        lastOnsetDurationSec = fitted * timeScale;
        seqIndex = 0;
        enterSegment();
    }

    void startCoda (Cons first)
    {
        seqIsCoda = true;
        codaActive = true;
        codaCompressScale = 1.0f;
        codaAgeSamples = 0;
        codaExtension = false;
        seqCount = 1;
        seqCons[0] = first;
        lastCodaCount = 1;
        lastCodaCons[0] = first;
        // Further selectors within about 120 ms extend the coda
        // cluster (SPEC 4.2); later ones queue the next onset.
        codaWindowSamplesLeft = (int) (0.120 * sampleRate);
        ++articulationCount;
        float total = segmentDuration (first, true);
        // Cap a full 3-consonant coda at about 400 ms even before
        // late additions are known: scale by the worst case only
        // when the first segment alone would exceed it (it never
        // does), so seqScale stays 1 and additions are capped in
        // enterSegment() by remaining time.
        seqScale = total > 0.400f ? 0.400f / total : 1.0f;
        seqDur[0] = total * seqScale;
        lastCodaDurationSec = total * seqScale;
        codaElapsedSec = 0.0f;
        seqIndex = 0;
        enterSegment();
    }

    void enterSegment()
    {
        currentCons = seqCons[(size_t) seqIndex];
        float dur;
        if (! seqIsCoda)
        {
            dur = seqDur[(size_t) seqIndex]
                * juce::jlimit (0.5f, 2.0f, params.consonantTimePct * 0.01f);
        }
        else
        {
            dur = segmentDuration (currentCons, true);
            // Keep the whole coda within about 400 ms (SPEC 4.2),
            // including consonants appended inside the window,
            // but keep a per-segment floor so a late cluster
            // element is not squeezed to nothing.
            const float remaining = 0.400f - codaElapsedSec;
            dur = juce::jmin (dur, juce::jmax (segmentFloor (currentCons),
                                               remaining));
            if (codaCompressScale < 1.0f)
                dur *= codaCompressScale;
            codaElapsedSec += dur;
            lastCodaDurationSec = codaElapsedSec;
        }
        if (isVoicelessStop (currentCons) || isVoicedStop (currentCons)
            || isAffricate (currentCons))
        {
            // Burst keeps its full length inside a cluster; the
            // closure absorbs the compression (min 25 ms).
            const float burst = burstDuration (currentCons, seqIsCoda)
                * (seqIsCoda ? codaCompressScale
                             : juce::jlimit (0.5f, 2.0f, params.consonantTimePct * 0.01f));
            enterStage (Stage::Closure,
                        juce::jmax (codaCompressScale < 1.0f ? 0.008f : 0.025f,
                                    dur - burst));
        }
        else if (isFricative (currentCons))
            enterStage (Stage::Frication, dur);
        else if (isNasal (currentCons))
            enterStage (Stage::NasalMurmur, dur);
        else
            enterStage (Stage::GlideSeg, dur);
    }

    void advanceSegment()
    {
        ++seqIndex;
        if (seqIndex < seqCount)
        {
            enterSegment();
            return;
        }
        if (seqIsCoda)
        {
            finishCoda();
            return;
        }
        enterStage (Stage::Vowel, 0.0f);
    }

    void finishCoda()
    {
        codaActive = false;
        codaCompressScale = 1.0f;
        codaExtension = false;
        if (pendingArticulation.valid)
        {
            const auto pending = pendingArticulation;
            pendingArticulation = {};
            const int chordCount = pendingChordCount;
            const auto chordNotes = pendingChordNotes;
            const auto chordVels = pendingChordVels;
            pendingChordCount = 0;
            if (pending.melisma)
            {
                SungSyllable syl;
                syl.vowel = selectedVowel.load();
                articulateSyllable (pending.note, pending.velocity, syl,
                                    pending.porta);
            }
            else
                articulateSyllable (pending.note, pending.velocity,
                                    pending.syllable, pending.porta);
            for (int i = 0; i < chordCount; ++i)
            {
                startVoice (chordNotes[(size_t) i], chordVels[(size_t) i]);
                pushHeld (chordNotes[(size_t) i]);
            }
            if (pending.released)
            {
                // Short queued note: coda right after the vowel,
                // and the note no longer counts as held (else
                // finishCoda would resume the vowel forever).
                removeHeld (pending.note);
                codaDue = true;
            }
            return;
        }
        if (heldCount > 0)
        {
            // Long hold: coda sung, vowel sustains again.
            enterStage (Stage::Vowel, 0.0f);
            return;
        }
        stage = Stage::Release;
        stageTotalSamples = stageSamplesLeft = (int) (0.25 * sampleRate);
        gainTargets = {};
        gainTargets.gate = 1.0f;
        releaseAllVoices();
    }

    void articulateSyllable (int note, float velocity,
                             const SungSyllable& syl,
                             PortaInfo porta)
    {
        lastSyllableArticulationSample = sampleCount;
        // Unconditional (v1.7.1): see noteOn() -- guarding on
        // heldCount leaked sustaining voices whose held-list
        // entry had been removed while queued behind a coda.
        releaseAllVoices();
        heldCount = 0;
        codaActive = false;
        codaExtension = false;
        codaDue = false;
        breathPending = false;
        onsetQueueCount = 0;
        for (int i = 0; i < syl.onsetCount; ++i)
            queueOnset (syl.onset[(size_t) i]);
        selectedVowel.store (juce::jlimit (0, 11, syl.vowel));
        vowelMorphPending.store (false);
        pendingCoda = syl.coda;
        pendingCodaCount = syl.codaCount;
        glidePending = syl.glide;
        shortVowelActive = syl.shortVowel;
        // Stress gain (v1.11.0). A coda fragment also
        // scales down overall, and - unlike a normal
        // legato syllable - its note velocity DOES set
        // its volume even under portamento: inheriting
        // the previous note's full volume left a loud
        // "du" however low the fragment velocity was
        // (user report 2027-01-02).
        currentSyllableGain = syl.gain
            * (syl.shortVowel ? 0.75f : 1.0f);
        currentReduction = syl.shortVowel ? 0.0f : syl.reduction;
        syllableAgeSamples = 0;
        vowelAgeSamples = 0;
        articulateOnset();
        startVoice (note, velocity);
        pushHeld (note);
        if (porta.valid)
        {
            // Start the new syllable's voice at the previous
            // pitch and slide to the new one; every ensemble
            // sub-voice shares noteFloat, so they slide
            // together. The old voice still releases over
            // ~90 ms underneath (consonant / coda cues stay).
            if (auto* v = findHeldVoice (note))
            {
                v->noteFloat = porta.fromNote;
                v->targetNote = (float) note;
                v->portaCoeff = porta.coeff;
                if (syl.shortVowel)
                {
                    // Fragment: velocity sets the volume
                    // (see above); startVoice already
                    // applied velocity x fragment gain.
                    // The inherited base is kept for the
                    // NEXT syllable, so a quiet fragment
                    // does not drag the following word
                    // down with it.
                    v->baseVelGain = porta.velGain;
                    v->velBright = porta.velBright;
                }
                else
                {
                    // Stress gain applies on top of the
                    // inherited base volume, so a weak
                    // syllable stays weak in legato too
                    // without compounding.
                    v->baseVelGain = porta.velGain;
                    v->velGain = porta.velGain * syl.gain;
                    v->envTarget = v->velGain;
                    v->velBright = porta.velBright;
                }
            }
            lastPortamentoTimeMs = porta.timeMs;
        }
    }
    void queuePendingArticulation (int note, float velocity,
                                   const SungSyllable& syl, bool melisma,
                                   PortaInfo porta)
    {
        if (pendingArticulation.valid)
        {
            // Only one queued syllable; further notes join it
            // as a chord (no portamento for chord joins).
            joinNote (note, velocity);
            return;
        }
        pendingArticulation.valid = true;
        pendingArticulation.melisma = melisma;
        pendingArticulation.released = false;
        pendingArticulation.note = note;
        pendingArticulation.velocity = velocity;
        pendingArticulation.syllable = syl;
        pendingArticulation.porta = porta;
        compressCodaForPending();
    }
    // The next syllable's onset must not wait for a full coda
    // (110-260 ms measured delay): time-compress the remaining
    // coda into at most ~60 ms, preserving its burst, so the
    // coda cue is heard overlapped/shortened instead of pushing
    // the next onset late.
    void compressCodaForPending()
    {
        if (! codaActive || codaCompressScale < 1.0f)
            return;
        float remainingSec = sampleRate > 0.0
            ? (float) stageSamplesLeft / (float) sampleRate : 0.0f;
        // A stop/affricate still in closure owes its burst too.
        if (stage == Stage::Closure)
            remainingSec += burstDuration (currentCons, true);
        for (int i = seqIndex + 1; i < seqCount; ++i)
            remainingSec += segmentDuration (seqCons[(size_t) i], true);
        // Cap the total coda (already-heard part + remaining)
        // at ~60 ms, so a coda started at note-off 50 ms ago
        // only owes a short tail to the next onset.
        const float ageSec = sampleRate > 0.0
            ? (float) codaAgeSamples / (float) sampleRate : 0.0f;
        const float capSec = juce::jlimit (0.015f, 0.060f,
                                           0.060f - ageSec);
        if (remainingSec <= capSec)
            return;
        codaCompressScale = juce::jmax (0.20f, capSec / remainingSec);
        stageSamplesLeft = juce::jmax (
            (int) (0.005 * sampleRate),
            (int) std::lround (stageSamplesLeft * codaCompressScale));
    }
    void triggerPendingCoda()
    {
        if (pendingCodaCount <= 0 || codaActive)
            return;
        if (glidePending == Cons::Y || glidePending == Cons::W)
        {
            glideCons = glidePending;
            glidePending = Cons::None;
            updateVowelTarget();
        }
        const auto coda = pendingCoda;
        const int count = pendingCodaCount;
        pendingCodaCount = 0;
        codaDue = false;
        startCoda (coda[0]);
        for (int i = 1; i < count && seqCount < 3; ++i)
        {
            seqCons[(size_t) seqCount] = coda[(size_t) i];
            lastCodaCons[(size_t) seqCount] = coda[(size_t) i];
            ++seqCount;
            lastCodaCount = seqCount;
        }
        codaWindowSamplesLeft = 0;
    }

    void advanceStage()
    {
        switch (stage)
        {
            case Stage::Closure:
                enterStage (isAffricate (currentCons) ? Stage::FricationBurst
                                                      : Stage::Burst,
                            burstDuration (currentCons, seqIsCoda)
                            * (seqIsCoda ? codaCompressScale
                                         : juce::jlimit (0.5f, 2.0f,
                                                         params.consonantTimePct * 0.01f)));
                break;
            case Stage::Burst:
            case Stage::FricationBurst:
            case Stage::Frication:
            case Stage::NasalMurmur:
            case Stage::GlideSeg:
                advanceSegment();
                break;
            case Stage::Release:
                stage = Stage::Idle;
                stageSamplesLeft = 0;
                gainTargets = {};
                break;
            default:
                break; // sustaining stages have no timer
        }
    }

    void enterStage (Stage newStage, float durationSec)
    {
        stage = newStage;
        stageTotalSamples = durationSec > 0.0f
            ? juce::jmax (1, (int) (durationSec * sampleRate)) : 0;
        stageSamplesLeft = stageTotalSamples;
        gainTargets = {};
        gainTargets.gate = 1.0f;
        // Weak syllables get quieter consonants too
        // (v1.11.0), but not as much as the vowel, so
        // the consonant cue survives.
        const float cg = (seqIsCoda ? codaGain() : consonantGain())
            * (0.5f + 0.5f * currentSyllableGain);
        const auto vf = vowelFormants (currentVowel);
        float locus1, locus2;
        locusFormants (currentCons, currentVowel, locus1, locus2);
        const bool voicedClosure = isVoicedStop (currentCons)
                                   || currentCons == Cons::J;

        switch (newStage)
        {
            case Stage::Closure:
                if (voicedClosure)
                {
                    // Voicing bar without much nasal colour:
                    // v1.0.0's nasal 0.5 made cab read as can.
                    gainTargets.voice = (seqIsCoda ? 0.30f : 0.50f) * cg;
                    gainTargets.nasal = 0.05f;
                    gainTargets.gate = 0.35f; // low voicing bar only
                }
                else
                {
                    gainTargets.gate = 0.0f; // true silence
                }
                setFormantCurrent (locus1, locus2, vf);
                formantTarget[0] = locus1;
                formantTarget[1] = locus2;
                break;
            case Stage::Burst:
            case Stage::FricationBurst:
            {
                // v1.0.1: bursts were 10-20 dB under the vowel
                // in RMS terms; raise them and give p/b a mid
                // component (low-only read as f/n).
                const float amp = (voicedClosure ? 0.65f : 1.10f) * cg;
                switch (currentCons)
                {
                    case Cons::K:
                        gainTargets.mid = 1.90f * cg;
                        gainTargets.hp = 0.90f * cg;
                        break;
                    case Cons::G:
                        gainTargets.mid = 1.20f * cg;
                        gainTargets.hp = 0.50f * cg;
                        break;
                    case Cons::T:
                        gainTargets.hp = amp; gainTargets.sh = 0.30f * cg; break;
                    case Cons::D:
                        gainTargets.hp = amp; gainTargets.sh = 0.20f * cg; break;
                    case Cons::P:
                        gainTargets.low = amp; gainTargets.mid = 0.45f * cg; break;
                    case Cons::B:
                        gainTargets.low = 1.45f * cg; gainTargets.mid = 0.70f * cg; break;
                    case Cons::CH:
                        gainTargets.sh = 1.35f * cg; gainTargets.mid = 0.25f * cg; break;
                    case Cons::J:
                        gainTargets.sh = 0.85f * cg; gainTargets.mid = 0.15f * cg;
                        gainTargets.voice = 0.45f;
                        setFormantCurrent (locus1, locus2, vf);
                        formantTarget[0] = locus1; formantTarget[1] = locus2;
                        break;
                    default: break;
                }
                burstDecayCoeff = std::pow (isAffricate (currentCons) ? 0.55f : 0.30f,
                    1.0f / (float) juce::jmax (1, stageTotalSamples));
                break;
            }
            case Stage::Frication:
            {
                auto voicedFric = [&] (float voiceLevel)
                {
                    gainTargets.voice = voiceLevel;
                    setFormantCurrent (locus1, locus2, vf);
                    formantTarget[0] = locus1; formantTarget[1] = locus2;
                };
                switch (currentCons)
                {
                    // v1.0.1 band separation: s/z live in the
                    // high band only, sh/zh in the sh band only,
                    // f/v/th/dh are flatter (high + mid) and
                    // exaggerated, th most of all (thin -> tin
                    // and fan -> than at v1.0.0).
                    case Cons::S:
                        gainTargets.hp = 1.30f * cg; gainTargets.sh = 0.08f * cg; break;
                    case Cons::Z:
                        gainTargets.hp = 0.80f * cg; gainTargets.sh = 0.05f * cg;
                        voicedFric (0.42f); break;
                    case Cons::SH:
                        gainTargets.sh = 1.45f * cg; gainTargets.mid = 0.30f * cg;
                        gainTargets.hp = 0.04f * cg; break;
                    case Cons::ZH:
                        gainTargets.sh = 0.85f * cg; gainTargets.mid = 0.12f * cg;
                        voicedFric (0.42f); break;
                    case Cons::F:
                        gainTargets.hp = 0.55f * cg; gainTargets.mid = 0.60f * cg; break;
                    case Cons::V:
                        gainTargets.hp = 0.42f * cg; gainTargets.mid = 0.28f * cg;
                        voicedFric (0.48f); break;
                    case Cons::TH:
                        // Flatter, less s-like (v1.11.0):
                        // the high band alone read as s/z.
                        gainTargets.hp = 0.65f * cg; gainTargets.mid = 0.45f * cg;
                        gainTargets.sh = 0.05f * cg; break;
                    case Cons::DH:
                        gainTargets.hp = 0.35f * cg; gainTargets.mid = 0.30f * cg;
                        voicedFric (0.45f); break;
                    case Cons::H:
                        gainTargets.noiseForm = 0.95f * cg;
                        setFormantTarget (vf);
                        formantTau = 0.010f;
                        break;
                    default: break;
                }
                break;
            }
            case Stage::NasalMurmur:
                gainTargets.voice = 0.55f * (seqIsCoda ? cg : 1.0f);
                gainTargets.nasal = 0.9f;
                // Place cues (v1.0.1): m low F2, n mid, ng high
                // F2 with F3 pulled down (velar pinch), so the
                // three nasals do not collapse into one murmur.
                setFormantCurrent (280.0f, currentCons == Cons::M ? 850.0f
                                           : currentCons == Cons::NG ? 1900.0f
                                                                     : 1400.0f, vf);
                if (currentCons == Cons::NG)
                    formantFreq[2] = 2250.0f;
                formantGain[0] = 1.0f;
                formantGain[1] = currentCons == Cons::M ? 0.25f : 0.45f;
                formantGain[2] = currentCons == Cons::NG ? 0.30f : 0.12f;
                formantGain[3] = 0.05f; formantGain[4] = 0.02f;
                formantTarget[0] = locus1;
                formantTarget[1] = locus2;
                formantTau = 0.025f;
                break;
            case Stage::GlideSeg:
            {
                gainTargets.voice = 0.90f * (seqIsCoda ? cg : 1.0f);
                if (seqIsCoda && currentCons == Cons::L)
                {
                    // Dark l: low F2 endpoint (SPEC 3.1).
                    setFormantCurrent (formantFreq[0], formantFreq[1], vf);
                    formantTarget[0] = 350.0f;
                    formantTarget[1] = 750.0f;
                    formantTarget[2] = vf.f[2];
                }
                else if (seqIsCoda && currentCons == Cons::R)
                {
                    // R-colouring: F3 drops toward about 1500 Hz
                    // (v1.0.1, was 1700; light/right collapsed).
                    setFormantCurrent (formantFreq[0], formantFreq[1], vf);
                    formantTarget[0] = 400.0f;
                    formantTarget[1] = 1100.0f;
                    formantTarget[2] = 1500.0f;
                }
                else if (currentCons == Cons::R)
                {
                    // Onset r is an approximant (not a tap): F3
                    // starts low (1450 Hz, v1.0.1) and rises
                    // slowly into the vowel; clear l keeps a
                    // high F3, which is the main l/r cue here.
                    setFormantCurrent (locus1, locus2, vf);
                    formantFreq[2] = 1450.0f;
                    setFormantTarget (vf);
                    formantTarget[2] = 1500.0f; // hold cue to vowel
                    gainTargets.voice = 1.0f * (seqIsCoda ? cg : 1.0f);
                }
                else if (currentCons == Cons::L)
                {
                    setFormantCurrent (locus1, locus2, vf);
                    formantFreq[2] = 2900.0f;
                    setFormantTarget (vf);
                    formantTarget[2] = 2900.0f; // hold cue to vowel
                }
                else
                {
                    setFormantCurrent (locus1, locus2, vf);
                    setFormantTarget (vf);
                }
                formantTau = juce::jmax (0.008f, durationSec / 3.0f);
                if (currentCons == Cons::R && ! seqIsCoda)
                    formantTau = 0.045f; // keep F3 low into the vowel
                break;
            }
            case Stage::Vowel:
            {
                vowelAgeSamples = 0;
                currentVowel = selectedVowel.load();
                const float breathNorm = juce::jlimit (0.0f, 1.0f, smBreathPct * 0.01f);
                gainTargets.voice = 1.0f - 0.40f * breathNorm * breathNorm;
                if (shortVowelActive)
                    // Fragment schwa starts low (v1.11.0),
                    // it is only there to carry the
                    // consonant release.
                    gainTargets.voice *= 0.30f;
                gainTargets.noiseForm = breathNoiseLevel()
                    * currentSyllableGain;
                diphthongGlideStarted = false;
                float endF[3];
                diphthongTimerSamples = diphthongEnd (currentVowel, endF)
                    ? (int) (0.08 * sampleRate) : 0;
                updateVowelTarget();
                formantTau = 0.018f;
                // Aspiration after a voiceless stop / affricate
                // onset (SPEC 3.1): strong word-initially, weak
                // after s in a cluster (spin vs pin).
                const Cons last = seqCount > 0 && ! seqIsCoda
                    ? seqCons[(size_t) seqCount - 1] : Cons::None;
                if (isVoicelessStop (last) || last == Cons::CH)
                {
                    const bool afterS = seqCount >= 2
                        && seqCons[(size_t) seqCount - 2] == Cons::S;
                    const bool velar = last == Cons::K;
                    aspirationStart = (afterS ? 0.10f
                                              : velar ? 0.60f : 0.35f) * cg;
                    gainTargets.noiseForm = aspirationStart;
                    aspirationTotal = aspirationSamplesLeft =
                        (int) ((afterS ? 0.015 : velar ? 0.045 : 0.035) * sampleRate);
                }
                break;
            }
            case Stage::BreathSeg:
                gainTargets.noiseForm = 1.15f;
                setFormantTarget (vf);
                formantTau = 0.015f;
                break;
            case Stage::Release:
            case Stage::Idle:
                break;
        }
        if (shortVowelActive && ! seqIsCoda
            && newStage != Stage::Vowel)
        {
            // Fragment onset (v1.11.0): keep the noise /
            // burst cue, cut the voiced murmur that made
            // "nd" sound like "n-du" before the schwa
            // even started.
            gainTargets.voice *= 0.45f;
            gainTargets.nasal *= 0.45f;
        }
    }

    float nextNoise()
    {
        // xorshift32 white noise, -1..1
        noiseState ^= noiseState << 13;
        noiseState ^= noiseState >> 17;
        noiseState ^= noiseState << 5;
        return (float) ((std::int32_t) noiseState) * (1.0f / 2147483648.0f);
    }

    // Engine level calibration (measured with the test harness:
    // single voice, vowel a, note 60, defaults; see PROGRESS.md).
    static constexpr float fofLevel = 0.85f;
    static constexpr float vosimLevel = 0.50f;
    static constexpr float pafLevel = 0.40f;

    double sampleRate = 44100.0;
    ChoirParams params;

    // Smoothed parameter copies.
    float smFormantPct = 0, smBandwidthPct = 100, smGrain = 50;
    float smBrightness = 50, smBreathPct = 20, smDetuneCents = 12;
    float smWidthPct = 60, smOutputGain = 1.0f;

    std::atomic<int> selectedVowel { 5 }; // ah (father)
    std::atomic<bool> vowelMorphPending { false };
    // Onset queue / articulation sequence / coda state (SPEC 4).
    // Written from MIDI/GUI selection and read on the audio
    // thread in the same call chain, like the Japanese version's
    // selection atomics; plain fields are used for the queues.
    std::array<Cons, 3> onsetQueue {};
    int onsetQueueCount = 0;
    std::array<Cons, 3> seqCons {};
    int seqCount = 0;
    int seqIndex = 0;
    bool seqIsCoda = false;
    float seqScale = 1.0f;
    std::array<float, 3> seqDur {}; // fitted cluster segment lengths
    bool codaActive = false;
    bool codaExtension = false;
    int codaWindowSamplesLeft = 0;
    float codaElapsedSec = 0.0f;
    float codaCompressScale = 1.0f; // <1 when next syllable waits
    int codaAgeSamples = 0;
    bool shortVowelActive = false; // hyphen-split coda fragment
    float currentSyllableGain = 1.0f; // stress gain (v1.11.0)
    float currentReduction = 0.0f;    // schwa blend (v1.11.0)
    bool breathPending = false;
    Cons glideCons = Cons::None;
    std::array<Cons, 3> lastOnsetCons {};
    int lastOnsetCount = 0;
    std::array<Cons, 3> lastCodaCons {};
    int lastCodaCount = 0;
    float lastOnsetDurationSec = 0.0f;
    float lastPortamentoTimeMs = 0.0f;
    float lastCodaDurationSec = 0.0f;
    int diphthongTimerSamples = 0;
    bool diphthongGlideStarted = false;
    // Lyrics-mode pending coda / glide / queued articulation.
    std::array<Cons, 3> pendingCoda {};
    int pendingCodaCount = 0;
    Cons glidePending = Cons::None;
    bool codaDue = false;
    int syllableAgeSamples = 0;
    int vowelAgeSamples = 0;
    struct PendingArticulation
    {
        bool valid = false;
        bool melisma = false;
        bool released = false;
        int note = -1;
        float velocity = 0.9f;
        SungSyllable syllable;
        PortaInfo porta;
    };
    PendingArticulation pendingArticulation;
    std::array<int, 15> pendingChordNotes {};
    std::array<float, 15> pendingChordVels {};
    int pendingChordCount = 0;

    std::array<NoteVoice, maxVoices> voices {};
    std::array<Grain, grainPoolSize> grains {};
    std::array<int, grainPoolSize> activeGrains {};
    int activeGrainCount = 0;
    int grainCursor = 0;
    // Cached smoothing coefficients (set in prepare()).
    float coeffParam = 0.0f, coeffGain = 0.0f, coeffGate = 0.0f;
    float coeffEnvAttack = 0.0f, coeffEnvRelease = 0.0f;
    float coeffVoiceAttack = 0.0f, coeffVoiceRelease = 0.0f;
    float coeffFormant = 0.0f, cachedFormantTau = -1.0f;
    float coeffGlide = 0.0f, cachedGlideMs = -1.0f;
    float cachedOutputDb = 1.0e30f, cachedOutputGain = 1.0f;
    std::uint64_t grainLaunchCount = 0;
    std::uint64_t onsetCounter = 0;
    int articulationCount = 0;
    std::int64_t sampleCount = 0;
    std::int64_t lastSyllableArticulationSample = -1;

    std::array<int, 32> heldNotes {};
    int heldCount = 0;

    Stage stage = Stage::Idle;
    Cons currentCons = Cons::None;
    int currentVowel = 5;
    int stageSamplesLeft = 0;
    int stageTotalSamples = 0;
    float burstDecayCoeff = 1.0f;
    int aspirationSamplesLeft = 0;
    int aspirationTotal = 1;
    float aspirationStart = 0.0f;
    
    Gains gains, gainTargets;
    float globalEnv = 0.0f;
    float formantFreq[5] = { 730, 1090, 2440, 3400, 4500 }; // ah
    float formantTarget[5] = { 730, 1090, 2440, 3400, 4500 };
    float formantGain[5] = { 1.0f, 0.55f, 0.30f, 0.16f, 0.08f };
    float formantGainTarget[5] = { 1.0f, 0.55f, 0.30f, 0.16f, 0.08f };
    float formantTau = 0.018f;

    float pitchBend = 0.0f, pitchBendTarget = 0.0f;
    float modWheel = 0.0f;
    float expression = 1.0f, expressionTarget = 1.0f;
    std::uint32_t noiseState = 0x12345678u;
    int noiseFormCoeffCountdown = 0;

    Biquad noiseHp, noiseSh, noiseMid, noiseLow;
    std::array<Biquad, 3> noiseFormFilters;
};

} // namespace keisoplug
