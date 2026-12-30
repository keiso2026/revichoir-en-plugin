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
        if (freshStart)
        {
            // First note after silence (or after a finished coda):
            // articulate the queued onset for the whole choir.
            if (heldCount > 0)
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
                v->velGain = velocityGainFor (velocity);
                v->envTarget = v->velGain;
                pushHeld (note);
                applyVowelMorphIfPending();
                return;
            }
        }

        // Chord addition: join the current syllable without
        // repeating the onset.
        startVoice (note, velocity);
        pushHeld (note);
    }

    void noteOff (int note)
    {
        removeHeld (note);
        if (heldCount > 0)
        {
            releaseVoiceForNote (note);
            return;
        }
        // Last note released. If a coda is sounding, let it finish
        // (SPEC 4.2: extension capped at about 400 ms by the coda
        // cluster compression) instead of cutting it off.
        if (codaActive)
        {
            codaExtension = true;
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
    int getActiveVoiceCount() const
    {
        int n = 0;
        for (const auto& v : voices) if (v.active) ++n;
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
        if (diphthongTimerSamples > 0 && --diphthongTimerSamples == 0
            && stage == Stage::Vowel)
        {
            // Diphthong second half (SPEC 3.2): the glide starts
            // after the vowel has established itself, since the
            // note length is not known in advance.
            diphthongGlideStarted = true;
            formantTau = 0.070f;
            updateVowelTarget();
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
            v.noteFloat += (v.targetNote - v.noteFloat) * glideCoeff;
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

        float l = (mixL + noiseOut) * expression;
        float r = (mixR + noiseOut) * expression;
        l = 0.95f * std::tanh (l / 0.95f) * smOutputGain;
        r = 0.95f * std::tanh (r / 0.95f) * smOutputGain;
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
        setButterworth (noiseHp, 1, 4500.0f, 0.7071f, sampleRate);
        setBandpassEdges (noiseSh, 2600.0f, 6800.0f, sampleRate);
        setBandpassEdges (noiseMid, 1100.0f, 3000.0f, sampleRate);
        setBandpassEdges (noiseLow, 350.0f, 1300.0f, sampleRate);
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
            case Cons::L:                 f1 = 350; f2 = 1200; break;
            case Cons::R:                 f1 = 350; f2 = 1300; break;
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
        if (isVoicelessStop (cons) || isVoicedStop (cons))
            return (cons == Cons::K || cons == Cons::G) ? 0.083f : 0.075f;
        if (isAffricate (cons))
            return coda ? 0.110f : 0.125f;
        if (cons == Cons::TH || cons == Cons::DH)
            return coda ? 0.110f : 0.130f; // weak frication: longer
        if (cons == Cons::S || cons == Cons::Z
            || cons == Cons::SH || cons == Cons::ZH)
            return coda ? 0.100f : 0.115f;
        if (cons == Cons::F || cons == Cons::V)
            return 0.100f;
        if (cons == Cons::H)
            return 0.110f;
        if (isNasal (cons))
            return coda ? 0.100f : 0.075f;
        if (cons == Cons::L || cons == Cons::R)
            return coda ? 0.090f : 0.065f;
        if (cons == Cons::W || cons == Cons::Y)
            return coda ? 0.070f : 0.060f;
        return 0.0f;
    }
    static float burstDuration (Cons cons, bool coda)
    {
        if (isAffricate (cons))
            return coda ? 0.050f : 0.055f;
        if (cons == Cons::K || cons == Cons::G)
            return coda ? 0.018f : 0.030f; // weaker release in coda
        return coda ? 0.014f : 0.022f;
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
        float env = 0.0f;
        float envTarget = 0.0f;
        float velGain = 1.0f;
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
        v.velGain = velocityGainFor (velocity);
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
                ? (int) (0.15 * sampleRate) : 0;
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
        const float amount = juce::jlimit (0.0f, 1.0f, params.diphthongPct * 0.01f);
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
        if (codaActive)
        {
            for (int i = 0; i < seqCount; ++i)
            {
                if (seqCons[(size_t) i] == Cons::R)
                    formantTarget[2] = juce::jmin (formantTarget[2], 1700.0f);
                if (seqCons[(size_t) i] == Cons::L)
                    formantTarget[1] = juce::jmin (formantTarget[1], 800.0f);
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
        // Cluster compression (SPEC 4.1): the whole onset fits in
        // about 180 ms at Consonant Time 100%.
        float total = 0.0f;
        for (int i = 0; i < seqCount; ++i)
            total += segmentDuration (seqCons[(size_t) i], false);
        seqScale = total > 0.180f ? 0.180f / total : 1.0f;
        const float timeScale = juce::jlimit (0.5f, 2.0f,
                                              params.consonantTimePct * 0.01f);
        lastOnsetDurationSec = total * seqScale * timeScale;
        seqIndex = 0;
        enterSegment();
    }

    void startCoda (Cons first)
    {
        seqIsCoda = true;
        codaActive = true;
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
        lastCodaDurationSec = total * seqScale;
        codaElapsedSec = 0.0f;
        seqIndex = 0;
        enterSegment();
    }

    void enterSegment()
    {
        currentCons = seqCons[(size_t) seqIndex];
        float dur = segmentDuration (currentCons, seqIsCoda) * seqScale;
        if (! seqIsCoda)
            dur *= juce::jlimit (0.5f, 2.0f, params.consonantTimePct * 0.01f);
        else
        {
            // Keep the whole coda within about 400 ms (SPEC 4.2),
            // including consonants appended inside the window.
            dur = juce::jmin (dur, juce::jmax (0.020f, 0.400f - codaElapsedSec));
            codaElapsedSec += dur;
        }
        if (isVoicelessStop (currentCons) || isVoicedStop (currentCons)
            || isAffricate (currentCons))
        {
            const float burst = burstDuration (currentCons, seqIsCoda) * seqScale
                * (seqIsCoda ? 1.0f
                             : juce::jlimit (0.5f, 2.0f, params.consonantTimePct * 0.01f));
            enterStage (Stage::Closure, juce::jmax (0.010f, dur - burst));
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
        codaExtension = false;
        stage = Stage::Release;
        stageTotalSamples = stageSamplesLeft = (int) (0.25 * sampleRate);
        gainTargets = {};
        gainTargets.gate = 1.0f;
        releaseAllVoices();
    }

    void advanceStage()
    {
        switch (stage)
        {
            case Stage::Closure:
                enterStage (isAffricate (currentCons) ? Stage::FricationBurst
                                                      : Stage::Burst,
                            burstDuration (currentCons, seqIsCoda) * seqScale
                            * (seqIsCoda ? 1.0f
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
        const float cg = seqIsCoda ? codaGain() : consonantGain();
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
                    gainTargets.voice = (seqIsCoda ? 0.35f : 0.45f) * cg;
                    gainTargets.nasal = 0.5f;
                    gainTargets.gate = 0.30f; // low voicing bar only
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
                const float amp = (voicedClosure ? 0.45f : 0.85f) * cg;
                switch (currentCons)
                {
                    case Cons::K:
                        gainTargets.mid = 1.60f * cg;
                        gainTargets.hp = 0.80f * cg;
                        break;
                    case Cons::G:
                        gainTargets.mid = 0.95f * cg;
                        gainTargets.hp = 0.40f * cg;
                        break;
                    case Cons::T: case Cons::D:
                        gainTargets.hp = amp; break;
                    case Cons::P: case Cons::B:
                        gainTargets.low = amp; break;
                    case Cons::CH:
                        gainTargets.sh = amp; gainTargets.hp = 0.35f * cg; break;
                    case Cons::J:
                        gainTargets.sh = 0.55f * cg; gainTargets.hp = 0.20f * cg;
                        gainTargets.voice = 0.40f;
                        setFormantCurrent (locus1, locus2, vf);
                        formantTarget[0] = locus1; formantTarget[1] = locus2;
                        break;
                    default: break;
                }
                burstDecayCoeff = std::pow (0.35f,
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
                    case Cons::S:
                        gainTargets.hp = 0.95f * cg; gainTargets.sh = 0.35f * cg; break;
                    case Cons::Z:
                        gainTargets.hp = 0.60f * cg; voicedFric (0.45f); break;
                    case Cons::SH:
                        gainTargets.sh = 1.00f * cg; gainTargets.hp = 0.30f * cg; break;
                    case Cons::ZH:
                        gainTargets.sh = 0.60f * cg; voicedFric (0.45f); break;
                    case Cons::F:
                        gainTargets.mid = 0.55f * cg; gainTargets.hp = 0.25f * cg; break;
                    case Cons::V:
                        gainTargets.mid = 0.40f * cg; gainTargets.hp = 0.15f * cg;
                        voicedFric (0.45f); break;
                    case Cons::TH:
                        // Weak frication in real speech; exaggerated
                        // a little so thin/this can be told apart.
                        gainTargets.hp = 0.55f * cg; gainTargets.sh = 0.25f * cg;
                        gainTargets.mid = 0.20f * cg; break;
                    case Cons::DH:
                        gainTargets.hp = 0.35f * cg; gainTargets.mid = 0.15f * cg;
                        voicedFric (0.50f); break;
                    case Cons::H:
                        gainTargets.noiseForm = 0.85f * cg;
                        setFormantTarget (vf);
                        formantTau = 0.010f;
                        break;
                    default: break;
                }
                break;
            }
            case Stage::NasalMurmur:
                gainTargets.voice = 0.55f * (seqIsCoda ? cg : 1.0f);
                gainTargets.nasal = 0.8f;
                setFormantCurrent (280.0f, currentCons == Cons::M ? 1000.0f
                                           : currentCons == Cons::NG ? 1100.0f
                                                                     : 1300.0f, vf);
                formantGain[0] = 1.0f; formantGain[1] = 0.35f;
                formantGain[2] = 0.12f; formantGain[3] = 0.05f; formantGain[4] = 0.02f;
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
                    formantTarget[1] = 800.0f;
                    formantTarget[2] = vf.f[2];
                }
                else if (seqIsCoda && currentCons == Cons::R)
                {
                    // R-colouring: F3 drops toward about 1700 Hz.
                    setFormantCurrent (formantFreq[0], formantFreq[1], vf);
                    formantTarget[0] = 400.0f;
                    formantTarget[1] = 1200.0f;
                    formantTarget[2] = 1700.0f;
                }
                else if (currentCons == Cons::R)
                {
                    // Onset r is an approximant (not a tap): F3
                    // starts low and rises into the vowel.
                    setFormantCurrent (locus1, locus2, vf);
                    formantFreq[2] = 1700.0f;
                    setFormantTarget (vf);
                }
                else
                {
                    setFormantCurrent (locus1, locus2, vf);
                    setFormantTarget (vf);
                }
                formantTau = juce::jmax (0.008f, durationSec / 3.0f);
                break;
            }
            case Stage::Vowel:
            {
                currentVowel = selectedVowel.load();
                const float breathNorm = juce::jlimit (0.0f, 1.0f, smBreathPct * 0.01f);
                gainTargets.voice = 1.0f - 0.40f * breathNorm * breathNorm;
                gainTargets.noiseForm = breathNoiseLevel();
                diphthongGlideStarted = false;
                float endF[3];
                diphthongTimerSamples = diphthongEnd (currentVowel, endF)
                    ? (int) (0.15 * sampleRate) : 0;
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
    bool codaActive = false;
    bool codaExtension = false;
    int codaWindowSamplesLeft = 0;
    float codaElapsedSec = 0.0f;
    bool breathPending = false;
    Cons glideCons = Cons::None;
    std::array<Cons, 3> lastOnsetCons {};
    int lastOnsetCount = 0;
    std::array<Cons, 3> lastCodaCons {};
    int lastCodaCount = 0;
    float lastOnsetDurationSec = 0.0f;
    float lastCodaDurationSec = 0.0f;
    int diphthongTimerSamples = 0;
    bool diphthongGlideStarted = false;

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
