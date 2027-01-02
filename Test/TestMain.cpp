// Headless tests for ReviChoir EN (lyrics mode, v1.1.0).
// Build with -DREVICHOIREN_BUILD_TESTS=ON and run from the project
// folder (the example-MIDI test reads examples/). With
// --render-samples [dir] it instead writes the listening WAVs
// (Amazing Grace melody + default lyrics, single notes and
// block chords). Phoneme-level measurements drive PluginDSP
// syllables directly, since keyswitch input is retired.
#include <JuceHeader.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/ParameterSnapshot.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

namespace
{
constexpr double SR = 48000.0;
int failures = 0;
int checks = 0;
void check (bool ok, const juce::String& what)
{
    ++checks;
    std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}
using P = ReviChoirENAudioProcessor;
void setParam (P& p, const char* id, float v)
{
    if (auto* pr = p.getValueTreeState().getParameter (id))
        pr->setValueNotifyingHost (pr->convertTo0to1 (v));
}
float getParam (P& p, const char* id)
{
    return p.getValueTreeState().getRawParameterValue (id)->load();
}
// The three performance switches (v1.10.0: default ON,
// preset-independent). Tests of pre-v1.10 behaviour set
// them explicitly instead of relying on the default.
void setSwitches (P& p, bool porta, bool mono, bool autoSplit)
{
    setParam (p, P::portamentoParameterID, porta ? 1.0f : 0.0f);
    setParam (p, P::monoParameterID, mono ? 1.0f : 0.0f);
    setParam (p, P::autoSplitParameterID, autoSplit ? 1.0f : 0.0f);
}
bool switchesAre (P& p, bool porta, bool mono, bool autoSplit)
{
    return getParam (p, P::portamentoParameterID) == (porta ? 1.0f : 0.0f)
        && getParam (p, P::monoParameterID) == (mono ? 1.0f : 0.0f)
        && getParam (p, P::autoSplitParameterID) == (autoSplit ? 1.0f : 0.0f);
}

struct Ev { int sample; juce::MidiMessage msg; };
Ev noteOnAt (double t, int note, float vel = 0.9f, double sr = SR)
{ return { (int) std::llround (t * sr), juce::MidiMessage::noteOn (1, note, vel) }; }
Ev noteOffAt (double t, int note, double sr = SR)
{ return { (int) std::llround (t * sr), juce::MidiMessage::noteOff (1, note) }; }
Ev ccAt (double t, int cc, int value, double sr = SR)
{ return { (int) std::llround (t * sr),
           juce::MidiMessage::controllerEvent (1, cc, value) }; }

// Renders scheduled MIDI events through the processor.
juce::AudioBuffer<float> renderEvents (P& proc, std::vector<Ev> events,
                                       double seconds, double sr = SR)
{
    std::stable_sort (events.begin(), events.end(),
                      [] (const Ev& a, const Ev& b) { return a.sample < b.sample; });
    const int total = (int) std::llround (seconds * sr);
    juce::AudioBuffer<float> out (2, juce::jmax (1, total));
    out.clear();
    const int bs = 512;
    juce::AudioBuffer<float> buf (2, bs);
    size_t ei = 0;
    for (int pos = 0; pos < total; pos += bs)
    {
        const int n = juce::jmin (bs, total - pos);
        buf.clear();
        juce::MidiBuffer midi;
        while (ei < events.size() && events[ei].sample < pos + n)
        {
            midi.addEvent (events[ei].msg,
                           juce::jlimit (0, n - 1, events[ei].sample - pos));
            ++ei;
        }
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
        proc.processBlock (view, midi);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, pos, view, ch, 0, n);
    }
    return out;
}

struct Stats { double peak = 0, rms = 0, mean = 0; bool finite = true; };
Stats statsOf (const juce::AudioBuffer<float>& buf, double t0 = 0.0,
               double t1 = -1.0, double sr = SR)
{
    const int a = juce::jlimit (0, buf.getNumSamples(), (int) (t0 * sr));
    const int b = t1 < 0 ? buf.getNumSamples()
                         : juce::jlimit (a, buf.getNumSamples(), (int) (t1 * sr));
    Stats s;
    double sum = 0, sumSq = 0;
    long long count = 0;
    for (int n = a; n < b; ++n)
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            const float v = buf.getSample (ch, n);
            if (! std::isfinite (v)) s.finite = false;
            s.peak = std::max (s.peak, (double) std::abs (v));
            sum += v; sumSq += (double) v * v; ++count;
        }
    if (count > 0)
    {
        s.mean = sum / (double) count;
        s.rms = std::sqrt (sumSq / (double) count);
    }
    return s;
}

// Mono mixdown segment for spectral analysis.
std::vector<float> monoSegment (const juce::AudioBuffer<float>& buf,
                                double t0, int numSamples, double sr = SR)
{
    std::vector<float> seg ((size_t) numSamples, 0.0f);
    const int a = (int) (t0 * sr);
    for (int n = 0; n < numSamples; ++n)
    {
        const int idx = a + n;
        if (idx >= 0 && idx < buf.getNumSamples())
            seg[(size_t) n] = 0.5f * (buf.getSample (0, idx) + buf.getSample (1, idx));
    }
    return seg;
}

// Iterative FFT magnitude spectrum (Hann window), size power of 2.
std::vector<double> magnitudeSpectrum (std::vector<float> x)
{
    const int n = (int) x.size();
    for (int i = 0; i < n; ++i)
        x[(size_t) i] *= 0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi
                                                   * (float) i / (float) (n - 1)));
    std::vector<std::complex<double>> a ((size_t) n);
    for (int i = 0; i < n; ++i)
        a[(size_t) i] = x[(size_t) i];
    // Bit-reversal permutation.
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[(size_t) i], a[(size_t) j]);
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * juce::MathConstants<double>::pi / len;
        const std::complex<double> wlen (std::cos (ang), std::sin (ang));
        for (int i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (int j = 0; j < len / 2; ++j)
            {
                const auto u = a[(size_t) (i + j)];
                const auto v = a[(size_t) (i + j + len / 2)] * w;
                a[(size_t) (i + j)] = u + v;
                a[(size_t) (i + j + len / 2)] = u - v;
                w *= wlen;
            }
        }
    }
    std::vector<double> mag ((size_t) (n / 2));
    for (int i = 0; i < n / 2; ++i)
        mag[(size_t) i] = std::abs (a[(size_t) i]);
    return mag;
}

// Peak frequency/magnitude inside [lo, hi] Hz.
std::pair<double, double> peakInBand (const std::vector<double>& mag,
                                      double lo, double hi, double sr = SR)
{
    const double binHz = sr / (2.0 * (double) mag.size());
    const int a = juce::jlimit (1, (int) mag.size() - 1, (int) (lo / binHz));
    const int b = juce::jlimit (a, (int) mag.size() - 1, (int) (hi / binHz));
    int best = a;
    for (int i = a; i <= b; ++i)
        if (mag[(size_t) i] > mag[(size_t) best])
            best = i;
    return { best * binHz, mag[(size_t) best] };
}

// Non-harmonic (aliasing + leakage) energy relative to harmonic
// energy, in dB. Bins within +-2 of a harmonic count as harmonic.
double aliasRatioDb (const std::vector<double>& mag, double f0, double sr = SR)
{
    const double binHz = sr / (2.0 * (double) mag.size());
    double harm = 0, other = 0;
    for (int i = 1; i < (int) mag.size(); ++i)
    {
        const double f = i * binHz;
        if (f < 80.0 || f > 20000.0)
            continue;
        const double k = std::round (f / f0);
        const bool isHarm = k >= 1 && std::abs (f - k * f0) <= 2.5 * binHz;
        const double e = mag[(size_t) i] * mag[(size_t) i];
        if (isHarm) harm += e; else other += e;
    }
    return 10.0 * std::log10 (juce::jmax (1.0e-20, other) / juce::jmax (1.0e-20, harm));
}

double spectralCentroid (const std::vector<double>& mag, double lo, double hi,
                         double sr = SR)
{
    const double binHz = sr / (2.0 * (double) mag.size());
    double num = 0, den = 0;
    for (int i = 1; i < (int) mag.size(); ++i)
    {
        const double f = i * binHz;
        if (f < lo || f > hi)
            continue;
        num += f * mag[(size_t) i];
        den += mag[(size_t) i];
    }
    return den > 0 ? num / den : 0.0;
}

// Fresh processor with measurement-friendly settings.
std::unique_ptr<P> makeProc (int engine, double sr = SR)
{
    auto p = std::make_unique<P>();
    p->prepareToPlay (sr, 512);
    setParam (*p, P::engineParameterID, (float) engine);
    setParam (*p, P::voicesParameterID, 1.0f);
    setParam (*p, P::detuneParameterID, 0.0f);
    setParam (*p, P::widthParameterID, 0.0f);
    setParam (*p, P::breathParameterID, 0.0f);
    setParam (*p, P::vibratoDepthParameterID, 0.0f);
    return p;
}
const char* engineName (int e) { return e == 0 ? "FOF" : e == 1 ? "VOSIM" : "PAF"; }
// Selector notes: consonant c -> 24+c (Cons enum order),
// vowel v -> 12+v. See SPEC 4.


bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buf)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::WavAudioFormat format;
    std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;
    std::unique_ptr<juce::AudioFormatWriter> writer (
        format.createWriterFor (stream.get(), SR, 2, 16, {}, 0));
    if (writer == nullptr)
        return false;
    stream.release();
    return writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
}

enum { cP, cB, cT, cD, cK, cG, cF, cV, cTH, cDH, cS, cZ,
       cSH, cZH, cH, cCH, cJ, cM, cN, cNG, cL, cR, cW, cY };
enum { vI, vIH, vEI, vEH, vAE, vAH, vAW, vOU, vUH, vOO, vU2, vSCHWA };

// --- Direct DSP syllable rendering (phoneme measurements) ---
using keisoplug::Cons;
using keisoplug::PluginDSP;
PluginDSP::SungSyllable syl (std::vector<int> onset, int vowel,
                             std::vector<int> coda, int glide = -1)
{
    PluginDSP::SungSyllable out;
    out.onsetCount = (int) onset.size();
    for (size_t i = 0; i < onset.size(); ++i) out.onset[i] = (Cons) onset[i];
    out.vowel = vowel;
    out.codaCount = (int) coda.size();
    for (size_t i = 0; i < coda.size(); ++i) out.coda[i] = (Cons) coda[i];
    out.glide = glide >= 0 ? (Cons) glide : Cons::None;
    return out;
}
std::unique_ptr<PluginDSP> makeDsp (int engine, double sr = SR)
{
    auto dsp = std::make_unique<PluginDSP>();
    keisoplug::ChoirParams cp;
    cp.engine = engine;
    cp.voices = 1;
    cp.detuneCents = 0.0f;
    cp.widthPct = 0.0f;
    cp.breathPct = 0.0f;
    cp.vibratoDepthCents = 0.0f;
    dsp->setParams (cp);
    dsp->prepare (sr, 512);
    return dsp;
}
struct DspEv
{
    double t;
    int kind; // 0 syllable, 1 noteOff, 2 join, 3 melisma
    int note;
    PluginDSP::SungSyllable syllable;
    float vel = 0.9f;
};
DspEv sylEv (double t, int note, PluginDSP::SungSyllable s)
{ return { t, 0, note, s, 0.9f }; }
DspEv offEv (double t, int note) { return { t, 1, note, {}, 0.0f }; }
DspEv joinEv (double t, int note) { return { t, 2, note, {}, 0.85f }; }
juce::AudioBuffer<float> renderDspEvents (PluginDSP& dsp,
                                          std::vector<DspEv> events,
                                          double seconds, double sr = SR)
{
    std::stable_sort (events.begin(), events.end(),
                      [] (const DspEv& a, const DspEv& b) { return a.t < b.t; });
    const int total = (int) std::llround (seconds * sr);
    juce::AudioBuffer<float> out (2, juce::jmax (1, total));
    out.clear();
    size_t ei = 0;
    for (int n = 0; n < total; ++n)
    {
        while (ei < events.size() && events[ei].t * sr <= n)
        {
            const auto& e = events[ei++];
            if (e.kind == 0) dsp.noteOnSyllable (e.note, e.vel, e.syllable);
            else if (e.kind == 1) dsp.noteOff (e.note);
            else if (e.kind == 2) dsp.joinNote (e.note, e.vel);
            else dsp.noteOnMelisma (e.note, e.vel);
        }
        float l, r;
        dsp.processSampleStereo (l, r);
        out.setSample (0, n, l);
        out.setSample (1, n, r);
    }
    return out;
}

// Amazing Grace melody (3/4, 90 BPM, C major), one lyric line
// per bar starting at bar 1. (bar, beat in bar, pitch, beats)
struct MelodyNote { int bar; double beat; int pitch; double beats; };
const MelodyNote amazingMelody[] = {
    { 1, 2, 55, 1 },                                     // A-
    { 2, 0, 60, 2 }, { 2, 2, 64, 1 },                    // -ma-zing
    { 3, 0, 60, 2 }, { 3, 2, 64, 1 },                    // grace how
    { 4, 0, 62, 2 }, { 4, 2, 60, 1 },                    // sweet the
    { 5, 0, 57, 2 }, { 5, 2, 55, 1 },                    // sound that
    { 6, 0, 60, 2 }, { 6, 2, 64, 1 },                    // saved a
    { 7, 0, 67, 2 }, { 7, 2, 64, 1 },                    // wretch like
    { 8, 0, 62, 2 }, { 8, 2, 55, 1 },                    // me I
    { 9, 0, 60, 2 }, { 9, 2, 64, 1 },                    // once was
    { 10, 0, 60, 2 }, { 10, 2, 64, 1 },                  // lost but
    { 11, 0, 62, 2 }, { 11, 2, 60, 1 },                  // now am
    { 12, 0, 57, 2 }, { 12, 2, 55, 1 },                  // found was
    { 13, 0, 60, 2 }, { 13, 2, 64, 1 },                  // blind but
    { 14, 0, 67, 2 }, { 14, 2, 64, 1 },                  // now I
    { 15, 0, 62, 2 }, { 15, 2, 60, 1 },                  // see (melisma)
};
// Renders the melody through the processor with the default
// lyrics, feeding bar positions via the transport override.
// Playback starts at bar 1 beat 3 (the pickup), t = 0.10 s.
juce::AudioBuffer<float> renderAmazing (bool blockChord,
                                        const juce::String& lyrics = {})
{
    P p; p.prepareToPlay (SR, 512);
    if (lyrics.isNotEmpty())
        p.setLyricsText (lyrics);
    const double secPerBeat = 60.0 / 90.0;
    std::vector<Ev> ev;
    for (const auto& n : amazingMelody)
    {
        const double ppq = (n.bar - 1) * 3.0 + n.beat;
        // Playback starts at the bar-1 head (ppq 0); the
        // first note is the beat-3 pickup.
        const double t = 0.10 + ppq * secPerBeat;
        const double dur = n.beats * secPerBeat - 0.05;
        ev.push_back (noteOnAt (t, n.pitch, 0.9f));
        ev.push_back (noteOffAt (t + dur, n.pitch));
        if (blockChord)
        {
            ev.push_back (noteOnAt (t, n.pitch + 4, 0.8f));
            ev.push_back (noteOnAt (t, n.pitch + 7, 0.8f));
            ev.push_back (noteOffAt (t + dur, n.pitch + 4));
            ev.push_back (noteOffAt (t + dur, n.pitch + 7));
        }
    }
    std::stable_sort (ev.begin(), ev.end(),
                      [] (const Ev& a, const Ev& b) { return a.sample < b.sample; });
    const double seconds = 0.10 + 45.0 * secPerBeat + 0.8;
    const int total = (int) std::llround (seconds * SR);
    juce::AudioBuffer<float> out (2, total);
    out.clear();
    const int bs = 512;
    juce::AudioBuffer<float> buf (2, bs);
    size_t ei = 0;
    for (int pos = 0; pos < total; pos += bs)
    {
        const int n = juce::jmin (bs, total - pos);
        const double t = pos / SR;
        p.setTransportOverride ((t - 0.10) / secPerBeat, 3, 4, true);
        buf.clear();
        juce::MidiBuffer midi;
        while (ei < ev.size() && ev[ei].sample < pos + n)
        {
            midi.addEvent (ev[ei].msg,
                           juce::jlimit (0, n - 1, ev[ei].sample - pos));
            ++ei;
        }
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
        p.processBlock (view, midi);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, pos, view, ch, 0, n);
    }
    const auto st = statsOf (out);
    std::printf ("INFO amazing render chord=%d sung syllables %d "
                 "peak %.3f rms %.3f\n",
                 blockChord ? 1 : 0, p.getDebugSungSyllableCount(),
                 st.peak, st.rms);
    return out;
}

int renderSamples (const juce::File& dir)
{
    dir.createDirectory();
    int written = 0;
    auto write = [&] (const char* name, const juce::AudioBuffer<float>& buf)
    {
        if (writeWav (dir.getChildFile (name), buf)) ++written;
        std::printf ("wrote %s (%.1f s)\n", name, buf.getNumSamples() / SR);
    };
    write ("amazing-grace-lyrics.wav", renderAmazing (false));
    write ("amazing-grace-lyrics-chords.wav", renderAmazing (true));
    // Kana version of the same song (v1.2.0): same melody,
    // lyrics written in kana for position checks. 1 mora per
    // note, one line per bar with an empty carry line after
    // the first (3 notes over bars 1-2, then 2 per bar).
    const auto kanaLyrics = juce::String::fromUTF8 (
        "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f\n\n"
        "\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xbd\n"
        "\xe3\x83\xa9\xe3\x82\xb7\n"
        "\xe3\x83\x89\xe3\x83\xac\n"
        "\xe3\x83\x9f\xe3\x83\x95\xe3\x82\xa1\n"
        "\xe3\x82\xbd\xe3\x83\xa9\n"
        "\xe3\x82\xb7\xe3\x83\x89\n"
        "\xe3\x83\xac\xe3\x83\x9f\n"
        "\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xbd\n"
        "\xe3\x83\xa9\xe3\x82\xb7\n"
        "\xe3\x83\x89\xe3\x83\xac\n"
        "\xe3\x83\x9f\xe3\x83\x95\xe3\x82\xa1\n"
        "\xe3\x82\xbd\xe3\x83\xa9\n"
        "\xe3\x82\xb7\xe3\x83\xbc");
    write ("amazing-grace-kana.wav", renderAmazing (false, kanaLyrics));
    write ("amazing-grace-kana-chords.wav", renderAmazing (true, kanaLyrics));
    // Hyphen manual split comparison (v1.6.0): same phrase,
    // same total timing and pitches; the split version
    // subdivides the long grace / sweet notes so the coda
    // fragment gets its own pitch and timing.
    auto renderHyphenCompare = [] (bool split)
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText (split ? "gra-ce how swee-t the sound"
                               : "grace how sweet the sound");
        struct N { double t, dur; int pitch; };
        const std::vector<N> notes = split
            ? std::vector<N> { { 0.10, 0.65, 60 }, { 0.80, 0.65, 64 },
                               { 1.50, 0.65, 62 }, { 2.20, 0.65, 60 },
                               { 2.90, 0.65, 64 }, { 3.60, 0.65, 62 },
                               { 4.30, 1.05, 57 } }
            : std::vector<N> { { 0.10, 1.35, 60 }, { 1.50, 0.65, 62 },
                               { 2.20, 1.35, 60 }, { 3.60, 0.65, 62 },
                               { 4.30, 1.05, 57 } };
        std::vector<Ev> ev;
        for (const auto& n : notes)
        {
            ev.push_back (noteOnAt (n.t, n.pitch, 0.9f));
            ev.push_back (noteOffAt (n.t + n.dur, n.pitch));
        }
        auto buf = renderEvents (p, ev, 5.8);
        const auto st = statsOf (buf);
        std::printf ("INFO hyphen compare split=%d sung %d "
                     "peak %.3f rms %.3f\n",
                     split ? 1 : 0, p.getDebugSungSyllableCount(),
                     st.peak, st.rms);
        return buf;
    };
    write ("grace-one-note.wav", renderHyphenCompare (false));
    write ("grace-hyphen-split.wav", renderHyphenCompare (true));
    // CMUdict phrase (v1.7.0): general dictionary words,
    // one note per syllable, single notes.
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("beautiful yesterday hello world");
        const int pitches[] = { 60, 64, 67, 65, 64, 62, 60, 62, 60 };
        std::vector<Ev> ev;
        for (int i = 0; i < 9; ++i)
        {
            ev.push_back (noteOnAt (0.10 + i * 0.70, pitches[i], 0.9f));
            ev.push_back (noteOffAt (0.10 + i * 0.70 + 0.65, pitches[i]));
        }
        auto buf = renderEvents (p, ev, 6.8);
        const auto st = statsOf (buf);
        std::printf ("INFO cmudict phrase sung %d peak %.3f rms %.3f\n",
                     p.getDebugSungSyllableCount(), st.peak, st.rms);
        write ("beautiful-yesterday.wav", buf);
    }
    // Portamento comparison (v1.8.0): same phrase, same
    // overlapping single-note performance (100 ms overlap),
    // same first-note velocity. In the portamento renders
    // the following notes' velocity sets only the slide
    // time (volume is inherited), so the three files are
    // directly comparable in level.
    auto renderPorta = [] (bool porta, bool mono, float vel)
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("la la la la la la");
        setParam (p, P::portamentoParameterID, porta ? 1.0f : 0.0f);
        setParam (p, P::monoParameterID, mono ? 1.0f : 0.0f);
        const int pitches[] = { 60, 64, 67, 64, 60, 57 };
        std::vector<Ev> ev;
        for (int i = 0; i < 6; ++i)
        {
            ev.push_back (noteOnAt (0.10 + i * 0.65, pitches[i],
                                    i == 0 ? 0.9f : vel));
            ev.push_back (noteOffAt (0.10 + i * 0.65 + 0.75, pitches[i]));
        }
        auto buf = renderEvents (p, ev, 4.6);
        const auto st = statsOf (buf);
        std::printf ("INFO porta=%d mono=%d vel=%.2f sung %d "
                     "peak %.3f rms %.3f\n",
                     porta ? 1 : 0, mono ? 1 : 0, (double) vel,
                     p.getDebugSungSyllableCount(), st.peak, st.rms);
        return buf;
    };
    write ("portamento-off.wav", renderPorta (false, false, 0.9f));
    write ("portamento-on-fast.wav", renderPorta (true, false, 1.0f));
    write ("portamento-on-slow.wav",
           renderPorta (true, false, 1.0f / 127.0f));
    // Mono + portamento: hold the lower note, overlap the
    // upper, release the upper and hear the pitch return
    // to the still-held lower note (no new syllable).
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("la la la la");
        setParam (p, P::portamentoParameterID, 1.0f);
        setParam (p, P::monoParameterID, 1.0f);
        std::vector<Ev> ev = {
            noteOnAt (0.10, 60, 0.9f), noteOnAt (0.75, 67, 0.9f),
            noteOffAt (1.30, 67),      noteOffAt (1.90, 60),
            noteOnAt (2.05, 64, 0.9f), noteOnAt (2.70, 69, 0.9f),
            noteOffAt (3.25, 69),      noteOffAt (3.85, 64),
        };
        auto buf = renderEvents (p, ev, 4.5);
        const auto st = statsOf (buf);
        std::printf ("INFO mono-porta sung %d peak %.3f rms %.3f\n",
                     p.getDebugSungSyllableCount(), st.peak, st.rms);
        write ("mono-portamento.wav", buf);
    }
    // Auto Split comparison (v1.9.0): "how sweet the
    // sound" with long notes. Manual hyphen and Auto Split
    // use the identical six-note performance (how / swee /
    // t / the / soun / d) and should sound the same; the
    // OFF render sings one long note per word, where the
    // coda lands mid-note ("swee tee").
    auto renderAutoSplit = [] (int mode) // 0 hyphen, 1 auto, 2 off
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText (mode == 0 ? "how swee-t the soun-d"
                                   : "how sweet the sound");
        if (mode == 1)
            setParam (p, P::autoSplitParameterID, 1.0f);
        struct N { double t, dur; int pitch; };
        const std::vector<N> notes = mode == 2
            ? std::vector<N> { { 0.10, 1.15, 62 }, { 1.30, 1.55, 64 },
                               { 2.90, 0.75, 62 }, { 3.70, 1.55, 60 } }
            : std::vector<N> { { 0.10, 1.15, 62 }, { 1.30, 1.15, 64 },
                               { 2.50, 0.35, 64 }, { 2.90, 0.75, 62 },
                               { 3.70, 1.15, 60 }, { 4.90, 0.35, 60 } };
        std::vector<Ev> ev;
        for (const auto& n : notes)
        {
            ev.push_back (noteOnAt (n.t, n.pitch, 0.9f));
            ev.push_back (noteOffAt (n.t + n.dur, n.pitch));
        }
        auto buf = renderEvents (p, ev, 5.9);
        const auto st = statsOf (buf);
        std::printf ("INFO auto-split mode %d sung %d "
                     "peak %.3f rms %.3f\n",
                     mode, p.getDebugSungSyllableCount(),
                     st.peak, st.rms);
        return buf;
    };
    write ("autosplit-hyphen-manual.wav", renderAutoSplit (0));
    write ("autosplit-on-plain.wav", renderAutoSplit (1));
    write ("autosplit-off-long.wav", renderAutoSplit (2));
    // Accent-reduction comparison (v1.11.0): Amazing Grace
    // opening, Auto Split / Mono / Portamento ON, fragment
    // notes at low velocity and notes overlapping by 70 ms
    // (the user's DAW performance style). The same render
    // code produced accent-amazing-old.wav before the
    // v1.11.0 changes; this writes the new one.
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("amazing\n\ngrace how\nsweet the\n"
                         "sound that\nsaved a\nwretch like\nme I");
        setSwitches (p, true, true, true);
        const double beat = 60.0 / 90.0;
        struct N { double ppq, beats; int pitch; float vel; };
        const std::vector<N> notes = {
            { 2.0, 1.0, 55, 0.85f },                    // A-
            { 3.0, 2.0, 60, 0.9f }, { 5.0, 1.0, 64, 0.85f },
            { 6.0, 2.0, 60, 0.9f }, { 8.0, 1.0, 64, 0.85f },
            { 9.0, 1.6, 62, 0.9f }, { 10.6, 0.4, 62, 0.25f },
            { 11.0, 1.0, 60, 0.8f },
            { 12.0, 1.6, 57, 0.9f }, { 13.6, 0.4, 57, 0.2f },
            { 14.0, 0.6, 55, 0.85f }, { 14.6, 0.4, 55, 0.25f },
            { 15.0, 1.6, 60, 0.9f }, { 16.6, 0.4, 60, 0.25f },
            { 17.0, 1.0, 64, 0.8f },
            { 18.0, 1.6, 67, 0.9f }, { 19.6, 0.4, 67, 0.25f },
            { 20.0, 0.6, 64, 0.85f }, { 20.6, 0.4, 64, 0.25f },
            { 21.0, 2.0, 62, 0.9f }, { 23.0, 1.0, 55, 0.85f },
        };
        std::vector<Ev> ev;
        for (const auto& n : notes)
        {
            const double t = 0.10 + n.ppq * beat;
            ev.push_back (noteOnAt (t, n.pitch, n.vel));
            // 70 ms overlap into the next note (legato).
            ev.push_back (noteOffAt (t + n.beats * beat + 0.07,
                                     n.pitch));
        }
        std::stable_sort (ev.begin(), ev.end(),
                          [] (const Ev& a, const Ev& b)
                          { return a.sample < b.sample; });
        const double seconds = 0.10 + 24.0 * beat + 0.8;
        const int total = (int) std::llround (seconds * SR);
        juce::AudioBuffer<float> out (2, total);
        out.clear();
        const int bs = 512;
        juce::AudioBuffer<float> buf (2, bs);
        size_t ei = 0;
        for (int pos = 0; pos < total; pos += bs)
        {
            const int n = juce::jmin (bs, total - pos);
            p.setTransportOverride ((pos / SR - 0.10) / beat,
                                    3, 4, true);
            buf.clear();
            juce::MidiBuffer midi;
            while (ei < ev.size() && ev[ei].sample < pos + n)
            {
                midi.addEvent (ev[ei].msg,
                               juce::jlimit (0, n - 1,
                                             ev[ei].sample - pos));
                ++ei;
            }
            juce::AudioBuffer<float> view (
                buf.getArrayOfWritePointers(), 2, n);
            p.processBlock (view, midi);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, pos, view, ch, 0, n);
        }
        const auto st = statsOf (out);
        std::printf ("INFO accent amazing sung %d peak %.3f "
                     "rms %.3f\n", p.getDebugSungSyllableCount(),
                     st.peak, st.rms);
        write ("accent-amazing-new.wav", out);
    }
    std::printf ("%d sample files written\n", written);
    return written == 15 ? 0 : 1;
}

// Renders a slice of an example MIDI file (melody only; lyrics
// come from the default text, bar positions from the file):
// --render-midi in.mid out.wav bpm skipBars bars beatsPerBar.
int renderMidiFile (const juce::File& in, const juce::File& out,
                    double bpm, int skipBars, int bars, int beatsPerBar,
                    const juce::File& lyricsFile = {})
{
    juce::FileInputStream stream (in);
    juce::MidiFile midi;
    if (! stream.openedOk() || ! midi.readFrom (stream))
    {
        std::printf ("FAILED to read %s\n", in.getFullPathName().toRawUTF8());
        return 1;
    }
    const int ppq = midi.getTimeFormat();
    if (ppq <= 0)
    {
        std::printf ("FAILED: SMPTE time format not supported\n");
        return 1;
    }
    const double secPerTick = 60.0 / bpm / (double) ppq;
    const double startTick = (double) skipBars * beatsPerBar * ppq;
    const double endTick = startTick + (double) bars * beatsPerBar * ppq;
    std::vector<Ev> ev;
    for (int t = 0; t < midi.getNumTracks(); ++t)
    {
        const auto* seq = midi.getTrack (t);
        for (int i = 0; i < seq->getNumEvents(); ++i)
        {
            const auto& msg = seq->getEventPointer (i)->message;
            const double tick = msg.getTimeStamp();
            if (tick < startTick || tick >= endTick)
                continue;
            if (! (msg.isNoteOn() || msg.isNoteOff()))
                continue;
            const double sec = (tick - startTick) * secPerTick;
            ev.push_back ({ (int) std::llround ((sec + 0.05) * SR), msg });
        }
    }
    std::stable_sort (ev.begin(), ev.end(),
                      [] (const Ev& a, const Ev& b) { return a.sample < b.sample; });
    P p; p.prepareToPlay (SR, 512);
    if (lyricsFile.existsAsFile())
        p.setLyricsText (lyricsFile.loadFileAsString());
    const double seconds = (endTick - startTick) * secPerTick + 0.8;
    const int total = (int) std::llround (seconds * SR);
    juce::AudioBuffer<float> outBuf (2, total);
    outBuf.clear();
    const int bs = 512;
    juce::AudioBuffer<float> buf (2, bs);
    size_t ei = 0;
    for (int pos = 0; pos < total; pos += bs)
    {
        const int n = juce::jmin (bs, total - pos);
        const double t = pos / SR;
        p.setTransportOverride (
            (double) skipBars * beatsPerBar
                + juce::jmax (0.0, t - 0.05) * bpm / 60.0,
            beatsPerBar, 4, true);
        buf.clear();
        juce::MidiBuffer midiBuf;
        while (ei < ev.size() && ev[ei].sample < pos + n)
        {
            midiBuf.addEvent (ev[ei].msg,
                              juce::jlimit (0, n - 1, ev[ei].sample - pos));
            ++ei;
        }
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
        p.processBlock (view, midiBuf);
        for (int ch = 0; ch < 2; ++ch)
            outBuf.copyFrom (ch, pos, view, ch, 0, n);
    }
    const bool ok = writeWav (out, outBuf);
    std::printf ("%s %s (%.1f s, %d events, sung %d)\n",
                 ok ? "wrote" : "FAILED", out.getFullPathName().toRawUTF8(),
                 seconds, (int) ev.size(), p.getDebugSungSyllableCount());
    return ok ? 0 : 1;
}

// Diagnostic probe (--probe-lyrics): feeds one note per beat
// at successive ppq positions and prints what each note sang.
int probeLyrics()
{
    auto run = [] (const char* name, const juce::String& lyrics,
                   int startBar, double startPpq, int beatsPerBar,
                   int numNotes, double ppqStep = 1.0,
                   bool silentIntroToPpq = false)
    {
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText (lyrics);
        p.setLyricsStartBar (startBar);
        auto parsed = keisoplug::parseLyrics (lyrics);
        std::printf ("PROBE %s: lines=%d syllables=[", name,
                     (int) parsed.lines.size());
        for (size_t i = 0; i < parsed.lines.size(); ++i)
            std::printf ("%s%d", i ? "," : "",
                         (int) parsed.lines[i].syllables.size());
        std::printf ("]\n");
        if (silentIntroToPpq)
        {
            // Playback from ppq 0, no notes until startPpq:
            // advance transport in <=1 beat steps, rendering
            // empty blocks, as continuous playback would.
            for (double q = 0.0; q < startPpq; q += 0.5)
            {
                p.setTransportOverride (q, beatsPerBar, 4, true);
                renderEvents (p, {}, 0.05);
            }
        }
        for (int n = 0; n < numNotes; ++n)
        {
            const double ppq = startPpq + n * ppqStep;
            p.setTransportOverride (ppq, beatsPerBar, 4, true);
            const int before = p.getDebugSungSyllableCount();
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.4, 60) }, 0.45);
            std::printf ("  ppq %.1f bar %d: %s (sung %+d, line %d, "
                         "sylIdx %d, beyond %d)\n",
                         ppq, (int) (ppq / beatsPerBar) + 1,
                         p.getDebugLastSungWord().toRawUTF8(),
                         p.getDebugSungSyllableCount() - before,
                         p.getDebugLyricLine(),
                         p.getDebugLyricSyllableIndex(),
                         p.getDebugBeyondLyrics() ? 1 : 0);
        }
    };
    const auto userLyrics = juce::String::fromUTF8 (
        "\n\n\n\n"
        "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae\n"          // usagi
        "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97\n"          // oishi
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe\n" // kano yama
        "\n"
        "\xe3\x81\x93\xe3\x81\xb6\xe3\x81\xaa\n"          // kobuna
        "\xe3\x81\xa4\xe3\x82\x8a\xe3\x81\x97\n"          // tsurishi
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x81\x8b\xe3\x82\x8f\n"); // kano kawa
    run ("user exact, start ppq12", userLyrics, 1, 12.0, 3, 12);
    run ("user exact, play from ppq0 silent intro", userLyrics,
         1, 12.0, 3, 12, 1.0, true);
    run ("user exact, start ppq0", userLyrics, 1, 0.0, 3, 15);
    const auto userBar = juce::String::fromUTF8 (
        "\n\n\n |\n"
        "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae |\n"
        "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97 |\n"
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe |\n"
        " |\n"
        "\xe3\x81\x93\xe3\x81\xb6\xe3\x81\xaa |\n"
        "\xe3\x81\xa4\xe3\x82\x8a\xe3\x81\x97 |\n"
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x81\x8b\xe3\x82\x8f |\n");
    run ("user + | each lyric line, start ppq12", userBar,
         1, 12.0, 3, 12);
    const auto userBarAll = juce::String::fromUTF8 (
        "|\n|\n|\n|\n"
        "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae |\n"
        "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97 |\n"
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe |\n"
        "|\n"
        "\xe3\x81\x93\xe3\x81\xb6\xe3\x81\xaa |\n"
        "\xe3\x81\xa4\xe3\x82\x8a\xe3\x81\x97 |\n"
        "\xe3\x81\x8b\xe3\x81\xae\xe3\x81\x8b\xe3\x82\x8f |\n");
    run ("user + | every line incl empty, start ppq12",
         userBarAll, 1, 12.0, 3, 12);
    run ("default lyrics start ppq0", keisoplug::defaultLyricsText(),
         1, 0.0, 3, 12);
    run ("kana legacy | each line start ppq0",
         juce::String::fromUTF8 (
             "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\n"
             "\xe3\x81\x88\xe3\x81\x8a\n"
             "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\n"),
         1, 0.0, 3, 9);
    run ("kana legacy sparse | one line start ppq0",
         juce::String::fromUTF8 (
             "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a"
             "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f | "
             "\xe3\x81\x95\xe3\x81\x97\xe3\x81\x99\xe3\x81\x9b\xe3\x81\x9d"
             "\xe3\x81\x9f\xe3\x81\xa1\xe3\x81\xa4 |"),
         1, 0.0, 3, 12);
    run ("mid-bar start ppq13 user lyrics", userLyrics, 1, 13.0, 3, 9);
    run ("carry: long line + empty + next", juce::String::fromUTF8 (
             "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n"
             "\n"
             "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\n"),
         1, 0.0, 3, 9);
    run ("discard: long line + lyric line", juce::String::fromUTF8 (
             "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n"
             "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\n"),
         1, 0.0, 3, 9);
    run ("trailing empty lines", juce::String::fromUTF8 (
             "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n\n\n"),
         1, 0.0, 3, 12);
    return 0;
}

} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI init;
    for (int i = 1; i < argc; ++i)
        if (juce::String (argv[i]) == "--probe-lyrics")
            return probeLyrics();
    for (int i = 1; i < argc; ++i)
        if (juce::String (argv[i]) == "--render-samples")
        {
            const auto dir = i + 1 < argc
                ? juce::File (argv[i + 1])
                : juce::File::getCurrentWorkingDirectory().getChildFile ("samples");
            return renderSamples (dir);
        }
    for (int i = 1; i < argc; ++i)
        if (juce::String (argv[i]) == "--render-midi" && i + 6 < argc)
            return renderMidiFile (juce::File (argv[i + 1]),
                                   juce::File (argv[i + 2]),
                                   juce::String (argv[i + 3]).getDoubleValue(),
                                   juce::String (argv[i + 4]).getIntValue(),
                                   juce::String (argv[i + 5]).getIntValue(),
                                   juce::String (argv[i + 6]).getIntValue(),
                                   i + 7 < argc ? juce::File (argv[i + 7])
                                                : juce::File {});


    // --- Factory preset count and defaults (SPEC 7) ---
    {
        P p;
        int count = 0;
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
                p.getValueTreeState().getParameter (P::presetParameterID)))
            count = choice->choices.size();
        check (count == 14, "factory presets == 14");
        check (getParam (p, P::engineParameterID) == 0.0f
               && getParam (p, P::voicesParameterID) == 3.0f
               && getParam (p, P::codaLevelParameterID) == 0.0f
               && getParam (p, P::diphthongParameterID) == 70.0f
               && getParam (p, P::presetParameterID) == 0.0f,
               "startup defaults == 001 FOF Choir");
    }

    // --- Vowel-dependent locus cap (SPEC 5): plain k before a
    // back vowel must not sweep down from palatal height. ---
    {
        auto locusF2 = [] (Cons c, int vowel)
        {
            float f1 = 0, f2 = 0;
            PluginDSP::consonantLocus (c, vowel, f1, f2);
            return f2;
        };
        check (locusF2 (Cons::K, vAH) <= 1600.0f
               && locusF2 (Cons::K, vOO) <= 1400.0f
               && locusF2 (Cons::K, vI) == 2300.0f,
               "k locus F2 capped before back vowels, high before i");
        check (locusF2 (Cons::Y, vAH) == 2300.0f,
               "y locus F2 stays high (glide is intentional)");
        check (locusF2 (Cons::T, vAH) < 1700.0f
               && locusF2 (Cons::S, vAH) < 1800.0f
               && locusF2 (Cons::N, vAH) < 1600.0f,
               "t/s/n locus F2 capped before ah");
    }

    // --- Vowel formant peaks, 12 vowels x 3 engines (FFT) ---
    // Diphthongs are measured after the glide (end values).
    {
        const double formants[12][2] = {
            { 270, 2290 }, { 390, 1990 }, { 390, 1990 }, { 610, 1770 },
            { 860, 1720 }, { 730, 1090 }, { 570, 840 }, { 440, 1020 },
            { 440, 1020 }, { 300, 870 }, { 640, 1190 }, { 500, 1400 } };
        const char* vnames[12] = { "i", "ih", "eI(end)", "eh", "ae", "ah",
                                   "aw", "oU(end)", "uh", "oo", "u2", "schwa" };
        for (int engine = 0; engine < 3; ++engine)
            for (int v = 0; v < 12; ++v)
            {
                auto dsp = makeDsp (engine);
                auto buf = renderDspEvents (*dsp,
                    { sylEv (0.02, 48, syl ({}, v, {})) }, 1.4);
                auto mag = magnitudeSpectrum (monoSegment (buf, 0.9, 16384));
                const double globalPeak = *std::max_element (mag.begin(), mag.end());
                bool ok = true;
                juce::String detail;
                for (int f = 0; f < 2; ++f)
                {
                    const double target = formants[v][f];
                    // F1 band starts at 0.78x for low F1: at
                    // f0 131 Hz the harmonic spacing alone puts
                    // the nearest strong harmonic (262 Hz) inside
                    // a 0.6x band for F1 390, which measures the
                    // harmonic grid, not the formant.
                    const double lo = f == 1
                        ? std::sqrt (formants[v][0] * formants[v][1])
                        : target * (target < 500.0 ? 0.78 : 0.6);
                    auto [peakFreq, peakMag] = peakInBand (mag, lo, target * 1.45);
                    const double ratio = peakFreq / target;
                    const double relDb = 20.0 * std::log10 (
                        juce::jmax (1.0e-12, peakMag)
                        / juce::jmax (1.0e-12, globalPeak));
                    detail += juce::String::formatted (" F%d %.0f->%.0fHz %.1fdB",
                                                       f + 1, target, peakFreq, relDb);
                    if (ratio < 0.72 || ratio > 1.35 || relDb < -32.0)
                        ok = false;
                }
                check (ok, juce::String (engineName (engine)) + " vowel " + vnames[v]
                           + " formant peaks:" + detail);
            }
    }

    // --- Engine level / FOF grains / VOSIM / PAF (carried over) ---
    for (int engine = 0; engine < 3; ++engine)
    {
        auto p = makeProc (engine);
        p->setLyricsText ("grace"); // stressed syllable
        auto buf = renderEvents (*p, { noteOnAt (0.02, 60, 0.9f) }, 1.2);
        auto s = statsOf (buf, 0.6, 1.1);
        std::printf ("INFO level %s note60 vowel ah peak %.3f rms %.3f mean %.5f\n",
                     engineName (engine), s.peak, s.rms, s.mean);
        check (s.finite && s.peak > 0.08 && s.peak < 1.2,
               juce::String (engineName (engine)) + " single-voice level sane");
    }
    {
        auto p = makeProc (0);
        renderEvents (*p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        const auto before = p->getDebugGrainLaunchCount();
        renderEvents (*p, {}, 1.0);
        const auto launched = p->getDebugGrainLaunchCount() - before;
        const double expected = 5.0 * 261.63;
        check (std::abs ((double) launched - expected) < expected * 0.06,
               "FOF grain launch rate == 5 formants x f0");
        check (p->getDebugActiveGrainCount() <= PluginDSP::grainPoolSize,
               "FOF grain pool bounded");
    }
    {
        check (PluginDSP::vosimPulseCount (50.0f, 261.63, 730.0) == 2,
               "VOSIM pulse count fits period");
        check (PluginDSP::vosimPulseCount (100.0f, 130.81, 4500.0) == 16,
               "VOSIM pulse count cap at Grain 100");
        auto p = makeProc (1);
        auto buf = renderEvents (*p, { noteOnAt (0.02, 60, 0.9f) }, 1.2);
        check (std::abs (statsOf (buf, 0.6, 1.1).mean) < 0.01,
               "VOSIM DC removed (|mean| < 0.01)");
    }
    for (int engine = 0; engine < 3; ++engine)
    {
        auto p = makeProc (engine);
        setParam (*p, P::grainParameterID, 100.0f);
        setParam (*p, P::bandwidthParameterID, 200.0f);
        setParam (*p, P::brightnessParameterID, 100.0f);
        auto buf = renderEvents (*p, { noteOnAt (0.02, 84, 0.95f) }, 1.2);
        auto mag = magnitudeSpectrum (monoSegment (buf, 0.7, 16384));
        const double ratio = aliasRatioDb (mag, 1046.50);
        std::printf ("INFO alias %s note84 grain100 bw200 bright100: %.1f dB\n",
                     engineName (engine), ratio);
        check (ratio < -30.0,
               juce::String (engineName (engine)) + " aliasing below -30 dB at note 84");
    }

    // --- Onset cluster compression (DSP syllable) ---
    {
        auto dsp = makeDsp (0);
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.0, 62, syl ({ cS, cT, cR }, vI, { cT })) }, 0.8);
        std::printf ("INFO str onset duration %.0f ms\n",
                     dsp->getLastOnsetDurationSec() * 1000.0f);
        check (dsp->getLastOnsetDurationSec() <= 0.185f
               && dsp->getLastOnsetDurationSec() > 0.10f,
               "str cluster compressed to about 180 ms");
        check (statsOf (buf, 0.3, 0.7).rms > 0.03, "street vowel sounds after cluster");
    }
    {
        // Closure silence for a single stop onset (ka).
        auto dsp = makeDsp (0);
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.10, 60, syl ({ cK }, vAH, {})) }, 0.8);
        check (statsOf (buf, 0.115, 0.145).rms < 0.02, "ka closure is (near) silent");
        check (statsOf (buf, 0.35, 0.6).rms > 0.05, "ka vowel follows closure");
    }
    {
        // s frication is brighter than sh frication.
        double centroid[2] = {};
        const int cons[2] = { cS, cSH };
        for (int i = 0; i < 2; ++i)
        {
            auto dsp = makeDsp (0);
            auto buf = renderDspEvents (*dsp,
                { sylEv (0.10, 60, syl ({ cons[i] }, vAH, {})) }, 0.6);
            auto mag = magnitudeSpectrum (monoSegment (buf, 0.13, 4096));
            centroid[i] = spectralCentroid (mag, 1000.0, 16000.0);
        }
        std::printf ("INFO frication centroid s %.0f Hz sh %.0f Hz\n",
                     centroid[0], centroid[1]);
        check (centroid[0] > centroid[1] + 500.0, "s brighter than sh");
    }

    // --- v1.0.1 consonant clarity measurements ---
    {
        check (PluginDSP::burstLength (Cons::CH, false) >= 0.075f
               && PluginDSP::burstLength (Cons::J, true) >= 0.065f,
               "affricate frication >= 70 ms");
        check (PluginDSP::burstLength (Cons::B, true) >= 0.020f
               && PluginDSP::burstLength (Cons::T, true) >= 0.025f,
               "coda stop burst audible length");
        check (PluginDSP::consonantDuration (Cons::TH, false) >= 0.150f
               && PluginDSP::consonantDuration (Cons::SH, false) >= 0.130f,
               "th/sh onset lengthened");
        const float s0 = PluginDSP::fittedClusterSegment (Cons::S, Cons::T, Cons::R, 0);
        const float s1 = PluginDSP::fittedClusterSegment (Cons::S, Cons::T, Cons::R, 1);
        const float s2 = PluginDSP::fittedClusterSegment (Cons::S, Cons::T, Cons::R, 2);
        std::printf ("INFO str fitted %.0f/%.0f/%.0f ms\n",
                     s0 * 1000.0f, s1 * 1000.0f, s2 * 1000.0f);
        check (s0 >= 0.070f && s1 >= 0.055f && s2 >= 0.045f
               && s0 + s1 + s2 <= 0.1805f,
               "str cluster floors inside 180 ms");
        const float p0 = PluginDSP::fittedClusterSegment (Cons::S, Cons::P, Cons::R, 0);
        check (p0 >= 0.070f, "spr first consonant keeps 70 ms");
    }
    {
        // Fricative band separation: centroids of s / sh / th / f.
        const int cons[4] = { cS, cSH, cTH, cF };
        const char* names[4] = { "s", "sh", "th", "f" };
        double cent[4] = {}; double rms[4] = {};
        for (int i = 0; i < 4; ++i)
        {
            auto dsp = makeDsp (0);
            auto buf = renderDspEvents (*dsp,
                { sylEv (0.10, 60, syl ({ cons[i] }, vAH, {})) }, 0.6);
            auto mag = magnitudeSpectrum (monoSegment (buf, 0.13, 4096));
            cent[i] = spectralCentroid (mag, 1000.0, 16000.0);
            rms[i] = statsOf (buf, 0.12, 0.22).rms;
            std::printf ("INFO fricative %s centroid %.0f Hz rms %.3f\n",
                         names[i], cent[i], rms[i]);
        }
        check (cent[0] > cent[1] + 1500.0, "s centroid well above sh");
        check (cent[1] < 5500.0 && cent[0] < 9500.0,
               "fricative centroids in speech range (not >10 kHz)");
        check (rms[2] > rms[3], "th still above f level (v1.11 flatter)");
        check (rms[1] > 0.05, "sh onset noise audible level"); // after -5.2 dB master trim
    }
    {
        // Coda stop burst at note-off: cab / cat shape. Note-off
        // at 0.45 s starts the coda closure; burst follows.
        for (int codaCons : { cB, cT })
        {
            auto dsp = makeDsp (0);
            auto buf = renderDspEvents (*dsp,
                { sylEv (0.05, 60, syl ({}, vAE, { codaCons })),
                  offEv (0.45, 60) }, 1.0);
            const double closureRms = statsOf (buf, 0.48, 0.52).rms;
            const double burstRms = statsOf (buf, 0.54, 0.58).rms;
            std::printf ("INFO coda %s closure rms %.3f burst rms %.3f\n",
                         codaCons == cB ? "b" : "t", closureRms, burstRms);
            check (burstRms > 0.025 && burstRms > closureRms * 1.8,
                   codaCons == cB ? "coda b burst audible"
                                  : "coda t burst audible");
        }
    }
    {
        // Onset l/r F3 separation mid-glide.
        float f3[2] = {};
        const int cons[2] = { cL, cR };
        for (int i = 0; i < 2; ++i)
        {
            auto dsp = makeDsp (0);
            renderDspEvents (*dsp,
                { sylEv (0.10, 60, syl ({ cons[i] }, vAH, {})) }, 0.17);
            f3[i] = dsp->getFormantFreq (2);
        }
        std::printf ("INFO onset l F3 %.0f Hz r F3 %.0f Hz\n", f3[0], f3[1]);
        check (f3[1] < 1950.0f && f3[0] > f3[1] + 500.0f,
               "onset r F3 low, clear l F3 high");
    }

    // --- Coda at note-off, extension, queued articulation ---
    {
        auto dsp = makeDsp (0);
        // sing: coda ng sung from note-off, then ends.
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.05, 60, syl ({ cS }, vIH, { cNG })),
              offEv (0.45, 60) }, 1.1);
        check (dsp->getLastCodaDurationSec() > 0.05f
               && dsp->getLastCodaDurationSec() <= 0.40f,
               "coda duration recorded and capped");
        check (statsOf (buf, 0.47, 0.58).rms > 0.01,
               "coda keeps sounding after note-off (extension)");
        check (statsOf (buf, 0.95, 1.05).rms < 0.01,
               "coda extension ends (no stuck note)");
    }
    {
        // text: 3-consonant coda within about 400 ms.
        auto dsp = makeDsp (0);
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.05, 62, syl ({ cT }, vEH, { cK, cS, cT })),
              offEv (0.45, 62) }, 1.3);
        std::printf ("INFO text coda duration %.0f ms\n",
                     dsp->getLastCodaDurationSec() * 1000.0f);
        check (dsp->getLastCodaDurationSec() <= 0.40f,
               "3-consonant coda within about 400 ms");
        check (statsOf (buf, 1.15, 1.28).rms < 0.01,
               "coda cluster extension ends");
    }
    {
        // Next syllable during a coda is queued, not lost:
        // sound (nd coda) then that, overlapping the coda.
        auto dsp = makeDsp (0);
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.05, 57, syl ({ cS }, vAH, { cN, cD }, cW)),
              offEv (0.55, 57),
              sylEv (0.60, 55, syl ({ cDH }, vAE, { cT })),
              offEv (1.30, 55) }, 1.9);
        check (dsp->getArticulationCount() >= 3,
               "queued syllable articulates after coda");
        check (statsOf (buf, 1.0, 1.25).rms > 0.02,
               "queued syllable vowel sounds");
        check (statsOf (buf, 1.75, 1.88).rms < 0.01,
               "queued syllable coda ends");
    }
    {
        // Long hold: coda after 0.85 s, vowel sustains again.
        auto dsp = makeDsp (0);
        auto buf = renderDspEvents (*dsp,
            { sylEv (0.05, 60, syl ({ cS }, vIH, { cNG })),
              offEv (1.60, 60) }, 2.0);
        check (statsOf (buf, 1.25, 1.55).rms > 0.02,
               "long hold sustains vowel after coda");
        check (statsOf (buf, 1.85, 1.98).rms < 0.01,
               "long hold ends after note-off");
    }

    // --- Glide and diphthong trajectory ---
    {
        auto dsp = makeDsp (0);
        renderDspEvents (*dsp,
            { sylEv (0.05, 62, syl ({ cM }, vAH, {}, cY)) }, 0.20);
        const float f2Before = dsp->getFormantFreq (1);
        renderDspEvents (*dsp, {}, 0.45);
        const float f2After = dsp->getFormantFreq (1);
        std::printf ("INFO glide ah+y F2 %.0f -> %.0f Hz\n", f2Before, f2After);
        check (f2After > f2Before + 500.0f, "y glide raises F2 (ah -> aI)");
    }
    {
        auto dsp = makeDsp (0);
        renderDspEvents (*dsp,
            { sylEv (0.05, 60, syl ({}, vOU, {})) }, 0.12);
        const float f2Start = dsp->getFormantFreq (1);
        renderDspEvents (*dsp, {}, 0.7);
        const float f2End = dsp->getFormantFreq (1);
        std::printf ("INFO diphthong oU F2 %.0f -> %.0f Hz\n", f2Start, f2End);
        check (f2End > f2Start + 80.0f, "oU diphthong glides toward uh");
    }

    // --- Dark l and r-colouring in coda ---
    {
        auto dsp = makeDsp (0);
        renderDspEvents (*dsp,
            { sylEv (0.05, 60, syl ({}, vAH, { cL })), offEv (0.45, 60) },
            0.57);
        std::printf ("INFO dark l F2 target %.0f Hz\n", dsp->getFormantTarget (1));
        check (dsp->getFormantTarget (1) <= 850.0f, "coda l is dark (low F2)");
    }
    {
        auto dsp = makeDsp (0);
        renderDspEvents (*dsp,
            { sylEv (0.05, 60, syl ({}, vAH, { cR })), offEv (0.45, 60) },
            0.57);
        std::printf ("INFO r-colour F3 target %.0f Hz\n", dsp->getFormantTarget (2));
        check (dsp->getFormantTarget (2) <= 1750.0f, "coda r drops F3");
    }

    // --- Lyrics assignment (processor level) ---
    {
        // Sequential (no transport): syllables in order, hyphen
        // fragments across lines, wrap at the end.
        P p; p.prepareToPlay (SR, 512);
        std::vector<Ev> ev;
        const char* expected[] = { "amazing", "amazing", "amazing",
                                   "grace", "how" };
        bool wordsOk = true;
        double t = 0.05;
        for (int i = 0; i < 5; ++i)
        {
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.35, 60) }, 0.45);
            if (p.getDebugLastSungWord() != expected[i])
                wordsOk = false;
            t += 0.45;
        }
        check (wordsOk, "lyrics: sequential assignment, amazing = 3 syllables");
        check (p.getDebugSungSyllableCount() == 5,
               "lyrics: sung syllable count");
    }
    {
        // Same pitch repeated (overlap) advances to next syllable.
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("amazing grace");
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        check (p.getDebugSungSyllableCount() == 3
               && p.getDebugLastSungWord() == "amazing",
               "lyrics: same-pitch repeats advance syllables");
        renderEvents (p, { noteOnAt (0.0, 62, 0.9f) }, 0.5);
        check (p.getDebugLastSungWord() == "grace",
               "lyrics: next note after multi-syllable word is next word");
    }
    {
        // Gap over 300 ms skips the rest of the word.
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("amazing grace");
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.3, 60) }, 0.8); // gap 500 ms
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        check (p.getDebugLastSungWord() == "grace",
               "lyrics: gap over 300 ms skips to next word");
        // Short gap keeps the next syllable of the same word.
        P p2; p2.prepareToPlay (SR, 512);
        p2.setLyricsText ("amazing grace");
        renderEvents (p2, { noteOnAt (0.0, 60, 0.9f),
                            noteOffAt (0.3, 60) }, 0.45); // gap 150 ms
        renderEvents (p2, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        check (p2.getDebugLastSungWord() == "amazing"
               && p2.getDebugLyricSyllableIndex() == 2,
               "lyrics: short gap keeps next syllable");
    }
    {
        // Hyphen manual split (v1.6.0): a dictionary word
        // written with hyphens takes one note per fragment,
        // cut at the vowel boundary (gra-ce = /greI/ + /s/).
        using keisoplug::Cons;
        auto sylCount = [] (const char* text)
        {
            auto parsed = keisoplug::parseLyrics (text);
            return parsed.lines.empty() ? 0
                : (int) parsed.lines[0].syllables.size();
        };
        check (sylCount ("gra-ce") == 2 && sylCount ("swee-t") == 2
               && sylCount ("a-ma-zing") == 3
               && sylCount ("g-ra-ce") == 3,
               "lyrics: hyphen split fragment counts");
        {
            auto parsed = keisoplug::parseLyrics ("gra-ce");
            const auto& s = parsed.lines[0].syllables;
            check (s.size() == 2 && s[0].onsetCount == 2
                   && s[0].codaCount == 0 && ! s[0].shortVowel
                   && s[1].onsetCount == 1
                   && s[1].onset[0] == Cons::S && s[1].shortVowel
                   && s[0].word == "gra" && s[1].word == "ce"
                   && s[0].wordIndex == s[1].wordIndex,
                   "lyrics: gra-ce cuts onset+vowel / coda fragment");
        }
        {
            // Extra cuts split from the last syllable back;
            // fewer cuts than syllables ignore the hyphens.
            auto parsed = keisoplug::parseLyrics ("a-ma-zi-ng");
            const auto& s = parsed.lines[0].syllables;
            check (s.size() == 4 && s[3].onsetCount == 1
                   && s[3].onset[0] == Cons::NG && s[3].shortVowel,
                   "lyrics: extra hyphen cut splits last syllable coda");
            check (sylCount ("a-mazing") == 3,
                   "lyrics: fewer cuts than syllables keeps syllables");
        }
        {
            // Joined form not in the dictionary: old rule,
            // chunks are separate words; unknown chunks fall
            // back per chunk without breaking.
            auto parsed = keisoplug::parseLyrics ("grace-how");
            check (parsed.lines[0].syllables.size() == 2
                   && parsed.unknownWords.isEmpty(),
                   "lyrics: grace-how keeps old two-word behaviour");
            auto unknown = keisoplug::parseLyrics ("zxqw-qqzz");
            check (unknown.lines[0].syllables.size() == 2
                   && unknown.lines[0].syllables[0].unknown
                   && unknown.unknownWords.size() == 2,
                   "lyrics: unknown hyphen word falls back per chunk");
        }
        {
            // Both fragments sound (RMS), and the coda
            // fragment decays instead of sustaining schwa.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("gra-ce");
            auto buf1 = renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                                           noteOffAt (0.45, 60) }, 0.5);
            check (p.getDebugLastSungWord() == "gra"
                   && statsOf (buf1, 0.15, 0.4).rms > 0.02,
                   "lyrics: gra fragment sounds");
            auto buf2 = renderEvents (p, { noteOnAt (0.0, 62, 0.9f),
                                           noteOffAt (0.9, 62) }, 1.0);
            const double early = statsOf (buf2, 0.02, 0.18).rms;
            const double late = statsOf (buf2, 0.55, 0.85).rms;
            std::printf ("INFO ce fragment rms early %.4f late %.4f\n",
                         early, late);
            check (p.getDebugLastSungWord() == "ce" && early > 0.01
                   && late < early * 0.5,
                   "lyrics: ce coda fragment sounds then decays");
        }
        {
            // Gap skip stays word-unit: a >300 ms gap after
            // "gra" skips the "ce" fragment to the next word.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("gra-ce how");
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.3, 60) }, 0.8);
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
            check (p.getDebugLastSungWord() == "how",
                   "lyrics: gap skip skips remaining fragments (word unit)");
            // Short gap sings the next fragment.
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText ("gra-ce how");
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f),
                                noteOffAt (0.3, 60) }, 0.45);
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
            check (p2.getDebugLastSungWord() == "ce",
                   "lyrics: short gap sings next fragment");
        }
    }
    {
        // Chord: simultaneous notes sing one syllable.
        P p; p.prepareToPlay (SR, 512);
        auto buf = renderEvents (p,
            { noteOnAt (0.05, 60, 0.9f), noteOnAt (0.05, 64, 0.85f),
              noteOnAt (0.05, 67, 0.85f) }, 0.7);
        check (p.getDebugSungSyllableCount() == 1,
               "lyrics: chord advances one syllable");
        check (statsOf (buf, 0.3, 0.65).rms > 0.02, "lyrics: chord sounds");
    }
    {
        // CMUdict (v1.7.0): general words, syllabification,
        // stress gain, first pronunciation, hyphen split on
        // dictionary words, overrides keep initial lyrics.
        using namespace keisoplug;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const int wordCount = lyricdetail::cmudictLoadedWordCount();
        const double loadMs = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("INFO cmudict words %d first-load %.1f ms\n",
                     wordCount, loadMs);
        check (wordCount > 120000, "cmudict: over 120k words loaded");
        auto syl = [] (const char* w)
        { return parseLyrics (w).lines[0].syllables; };
        const auto beautiful = syl ("beautiful");
        check (beautiful.size() == 3
               && beautiful[0].onsetCount == 2
               && beautiful[0].onset[0] == Cons::B
               && beautiful[0].onset[1] == Cons::Y
               && beautiful[0].vowel == lyricvowel::OO
               && beautiful[0].gain == 1.0f
               && beautiful[1].onset[0] == Cons::T
               && beautiful[1].vowel == lyricvowel::SCHWA
               && beautiful[1].gain < 0.7f
               && beautiful[2].onset[0] == Cons::F
               && beautiful[2].codaCount == 1
               && beautiful[2].coda[0] == Cons::L,
               "cmudict: beautiful 3 syllables, stress gain");
        const auto computer = syl ("computer");
        check (computer.size() == 3
               && computer[0].codaCount == 1
               && computer[0].coda[0] == Cons::M
               && computer[1].onsetCount == 2
               && computer[1].onset[0] == Cons::P
               && computer[1].onset[1] == Cons::Y
               && computer[1].gain == 1.0f
               && computer[2].onset[0] == Cons::T
               && computer[2].codaCount == 1
               && computer[2].coda[0] == Cons::R,
               "cmudict: computer onset maximization, ER coda r");
        const auto yesterday = syl ("yesterday");
        check (yesterday.size() == 3
               && yesterday[0].vowel == lyricvowel::EH
               && yesterday[1].onsetCount == 2
               && yesterday[1].onset[0] == Cons::S
               && yesterday[1].onset[1] == Cons::T
               && yesterday[2].onset[0] == Cons::D
               && yesterday[2].vowel == lyricvowel::EI
               && yesterday[2].gain > 0.7f && yesterday[2].gain < 0.9f,
               "cmudict: yesterday 3 syllables, secondary stress");
        const auto read = syl ("read");
        check (read.size() == 1 && read[0].vowel == lyricvowel::EH,
               "cmudict: read uses first pronunciation /red/");
        check (syl ("hello").size() == 2
               && parseLyrics ("hello").unknownWords.isEmpty(),
               "cmudict: hello is a known word now");
        const auto unknown = parseLyrics ("zxqw");
        check (unknown.lines[0].syllables.size() == 1
               && unknown.lines[0].syllables[0].unknown
               && unknown.unknownWords.size() == 1,
               "cmudict: unknown word still falls back to la");
        const auto split = syl ("beau-ti-ful");
        const auto splitExtra = syl ("beau-ti-fu-l");
        check (split.size() == 3 && split[2].codaCount == 1
               && splitExtra.size() == 4
               && splitExtra[3].shortVowel
               && splitExtra[3].onset[0] == Cons::L
               && syl ("yester-day").size() == 3,
               "cmudict: hyphen split works on dictionary words");
        // Initial lyrics: 28 syllables, override entries
        // keep their hand-made pronunciation; since
        // v1.11.0 weak "the" carries gain 0.47 (-6.5 dB).
        const auto initial = parseLyrics (defaultLyricsText());
        int total = 0;
        for (const auto& line : initial.lines)
            total += (int) line.syllables.size();
        const auto& graceLine = initial.lines[2].syllables; // grace how
        const auto& sweetLine = initial.lines[3].syllables; // sweet the
        check (total == 28 && initial.unknownWords.isEmpty()
               && graceLine[0].onsetCount == 2
               && graceLine[0].vowel == lyricvowel::EI
               && graceLine[0].coda[0] == Cons::S
               && graceLine[0].gain == 1.0f
               && sweetLine[1].onset[0] == Cons::DH
               && sweetLine[1].vowel == lyricvowel::SCHWA
               && sweetLine[1].gain == 0.47f,
               "cmudict: initial lyrics pronunciation unchanged");
        // Parse speed: 200 lines of dictionary words.
        juce::String big;
        for (int i = 0; i < 200; ++i)
            big += "beautiful computer yesterday hello world\n";
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        const auto parsedBig = parseLyrics (big);
        const double parseMs = juce::Time::getMillisecondCounterHiRes() - t1;
        std::printf ("INFO cmudict parse 200 lines %.2f ms\n", parseMs);
        juce::String twenty;
        for (int i = 0; i < 20; ++i)
            twenty += "beautiful computer yesterday hello world\n";
        const auto t2 = juce::Time::getMillisecondCounterHiRes();
        const auto parsedTwenty = parseLyrics (twenty);
        std::printf ("INFO cmudict parse 20 lines %.2f ms (%d lines)\n",
                     juce::Time::getMillisecondCounterHiRes() - t2,
                     (int) parsedTwenty.lines.size());
        check (parsedBig.lines.size() == 200 && parseMs < 500.0,
               "cmudict: lyric parsing stays fast");
        // Dictionary phrase actually sounds.
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("beautiful yesterday");
        std::vector<Ev> ev;
        for (int i = 0; i < 6; ++i)
        {
            ev.push_back (noteOnAt (0.05 + i * 0.55, 60 + i, 0.9f));
            ev.push_back (noteOffAt (0.05 + i * 0.55 + 0.50, 60 + i));
        }
        const auto buf = renderEvents (p, ev, 3.6);
        check (p.getDebugSungSyllableCount() == 6
               && statsOf (buf, 0.1, 3.4).rms > 0.01,
               "cmudict: dictionary phrase sounds, 6 syllables");
    }
    {
        // One line = one bar (v1.4.0): at a lyric line's bar
        // head singing resets to that line's head, discarding
        // the previous line's leftover. Transport ppq advances
        // in <=1-beat steps, as in real playback.
        P p; p.prepareToPlay (SR, 512);
        setSwitches (p, false, false, false); // pre-v1.10 assignment
        p.setLyricsText ("amazing grace\nhow sweet");
        auto noteAtPpq = [&] (double ppq)
        {
            p.setTransportOverride (ppq, 3, 4, true);
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.4, 60) }, 0.45);
        };
        noteAtPpq (0.0); // bar 1: a-
        noteAtPpq (1.0); // -ma-
        noteAtPpq (2.0); // -zing
        noteAtPpq (3.0); // bar 2 head: grace discarded, how starts
        check (p.getDebugLastSungWord() == "how"
               && p.getDebugLyricLine() == 1,
               "lyrics: lyric line bar head discards leftover");
        noteAtPpq (4.0); // sweet
        check (p.getDebugLastSungWord() == "sweet"
               && p.getDebugLyricLine() == 1,
               "lyrics: line continues within its bar");
        // Loop fold-back re-anchors to that bar's line head.
        noteAtPpq (0.0);
        check (p.getDebugLastSungWord() == "amazing"
               && p.getDebugLyricLine() == 0
               && p.getDebugLyricSyllableIndex() == 1,
               "lyrics: loop fold-back syncs to line head");
        // Seek forward (>1 beat jump) syncs too. Wrapping
        // past the end is Loop-mode behaviour (v1.3.0).
        p.setAfterLyricsMode (keisoplug::AfterLyricsMode::Loop);
        noteAtPpq (3.0 + 3.0); // bar 3, past 2 lines: Loop wraps to line 1
        check (p.getDebugLastSungWord() == "amazing"
               && p.getDebugLyricLine() == 0,
               "lyrics: seek forward syncs (wrapping past the end)");
    }
    {
        // Mid-bar playback start (v1.4.0): silent until the
        // next bar head, then that bar's line from its head.
        // Default lyrics bar 3 is "grace how", bar 4 is
        // "sweet the".
        P p; p.prepareToPlay (SR, 512);
        setSwitches (p, false, false, false);
        p.setTransportOverride (7.0, 3, 4, true); // bar 3 beat 2
        auto waitBuf = renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.6);
        check (p.getDebugSungSyllableCount() == 0
               && p.getDebugLastSungWord() == "(waiting)"
               && statsOf (waitBuf, 0.2, 0.55).rms < 0.01,
               "lyrics: mid-bar start is silent until next bar");
        renderEvents (p, { noteOffAt (0.0, 60) }, 0.1);
        p.setTransportOverride (8.0, 3, 4, true); // bar 3 beat 3
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.4, 60) }, 0.45);
        check (p.getDebugSungSyllableCount() == 0,
               "lyrics: still silent in the start bar");
        p.setTransportOverride (9.0, 3, 4, true); // bar 4 head
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.4, 60) }, 0.45);
        check (p.getDebugLyricLine() == 3
               && p.getDebugLastSungWord() == "sweet",
               "lyrics: next bar head sings that line from head");
        // Bar-head start with the first note later in the bar
        // (pickup) sings immediately: the sync capture at the
        // bar head distinguishes it from a mid-bar start.
        P pPickup; pPickup.prepareToPlay (SR, 512);
        pPickup.setTransportOverride (0.0, 3, 4, true); // bar 1 head
        renderEvents (pPickup, {}, 0.05);
        pPickup.setTransportOverride (1.0, 3, 4, true);
        renderEvents (pPickup, {}, 0.05);
        pPickup.setTransportOverride (2.0, 3, 4, true); // beat 3 note
        renderEvents (pPickup, { noteOnAt (0.0, 55, 0.9f),
                                 noteOffAt (0.4, 55) }, 0.45);
        check (pPickup.getDebugLastSungWord() == "amazing"
               && pPickup.getDebugSungSyllableCount() == 1,
               "lyrics: bar-head start, pickup note sings at once");
        // Start-bar offset: line 1 at DAW bar 5.
        P p2; p2.prepareToPlay (SR, 512);
        p2.setLyricsStartBar (5);
        p2.setTransportOverride (12.0, 3, 4, true); // bar 5
        renderEvents (p2, { noteOnAt (0.0, 55, 0.9f),
                            noteOffAt (0.4, 55) }, 0.45);
        check (p2.getDebugLyricLine() == 0
               && p2.getDebugLastSungWord() == "amazing",
               "lyrics: start-bar offset maps line 1 to that bar");
    }
    {
        // First note at a bar-head playback start (v1.4.1
        // regression): the user reported the first sound
        // missing when the playhead sat exactly on a bar
        // head, while starting off the bar head sounded.
        // A host can report the first playing block's ppq a
        // hair before the start position, or the bar-head
        // note can sit later in a block that starts just
        // before the head; both used to file the note under
        // the previous bar and silence it.
        const juce::String userLyrics = juce::String::fromUTF8 (
            "\n\n\n\n"
            "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae\n"       // usagi
            "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97\n"       // oishi
            "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe\n"); // kano yama
        auto firstNote = [&] (double blockPpq, double noteAtSec)
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            p.setTransportOverride (blockPpq, 3, 4, true, 80.0);
            auto buf = renderEvents (p,
                { noteOnAt (noteAtSec, 60, 0.9f),
                  noteOffAt (noteAtSec + 0.4, 60) }, 0.6);
            return std::pair<int, double> {
                p.getDebugSungSyllableCount(),
                statsOf (buf, noteAtSec + 0.1,
                         noteAtSec + 0.45).rms };
        };
        // Exactly on the bar head, note at sample 0.
        auto exact = firstNote (12.0, 0.0);
        check (exact.first == 1 && exact.second > 0.02,
               "v1.4.1: bar-head start, first note sounds");
        // Block ppq a hair before the head, note at sample 0.
        auto hairBefore = firstNote (11.97, 0.0);
        check (hairBefore.first == 1 && hairBefore.second > 0.02,
               "v1.4.1: ppq just before bar head, first note sounds");
        // Block starts before the head, note lands on the
        // head inside the block (0.01 beat at 80 BPM).
        auto inBlock = firstNote (11.99, 0.0075);
        check (inBlock.first == 1 && inBlock.second > 0.02,
               "v1.4.1: bar-head note inside block sounds");
        // Off the bar head with the note later in the bar
        // still sounds (the reported working case), and a
        // genuine mid-bar start on beat 2 still waits by
        // design (v1.4.0 spec).
        P pOff; pOff.prepareToPlay (SR, 512);
        pOff.setLyricsText (userLyrics);
        pOff.setTransportOverride (11.0, 3, 4, true, 80.0);
        renderEvents (pOff, {}, 0.05); // capture in bar 4
        pOff.setTransportOverride (12.0, 3, 4, true, 80.0);
        auto offBuf = renderEvents (pOff,
            { noteOnAt (0.0, 60, 0.9f), noteOffAt (0.4, 60) },
            0.45);
        check (pOff.getDebugSungSyllableCount() == 1
               && statsOf (offBuf, 0.1, 0.45).rms > 0.02,
               "v1.4.1: start before the bar, bar-head note sounds");
        auto beat2 = firstNote (13.0, 0.0);
        check (beat2.first == 0 && beat2.second < 0.01,
               "v1.4.1: mid-bar start still waits (spec)");
        // Loop fold-back onto a bar head: first note sounds.
        P pLoop; pLoop.prepareToPlay (SR, 512);
        pLoop.setLyricsText (userLyrics);
        pLoop.setTransportOverride (14.0, 3, 4, true, 80.0);
        renderEvents (pLoop, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.3, 60) }, 0.35);
        pLoop.setTransportOverride (12.0, 3, 4, true, 80.0);
        auto loopBuf = renderEvents (pLoop,
            { noteOnAt (0.0, 62, 0.9f), noteOffAt (0.4, 62) },
            0.45);
        check (pLoop.getDebugLyricLine() == 4
               && statsOf (loopBuf, 0.1, 0.45).rms > 0.02,
               "v1.4.1: loop fold-back to bar head sounds");
        // User's exact case (2027-01-01): "usagi" on line 4,
        // playback from bar 4's head; bar 4 was silent and
        // bar 5 sang in the right place. Both bars must
        // sound, with the right syllable in each.
        P pUser; pUser.prepareToPlay (SR, 512);
        pUser.setLyricsText (juce::String::fromUTF8 (
            "\n\n\n"
            "\xe3\x81\x86\xe3\x81\x95\xe3\x81\x8e\n"       // usagi
            "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97\n"));    // oishi
        pUser.setTransportOverride (8.97, 3, 4, true, 80.0);
        auto bar4Buf = renderEvents (pUser,
            { noteOnAt (0.0, 60, 0.9f), noteOffAt (0.4, 60) },
            0.45);
        const bool bar4Ok = pUser.getDebugLyricLine() == 3
            && pUser.getDebugSungSyllableCount() == 1
            && statsOf (bar4Buf, 0.1, 0.45).rms > 0.02;
        pUser.setTransportOverride (12.0, 3, 4, true, 80.0);
        auto bar5Buf = renderEvents (pUser,
            { noteOnAt (0.0, 62, 0.9f), noteOffAt (0.4, 62) },
            0.45);
        check (bar4Ok && pUser.getDebugLyricLine() == 4
               && statsOf (bar5Buf, 0.1, 0.45).rms > 0.02,
               "v1.4.1: start bar sounds, next bar in place");
        // Every lyric line's bar head (user, 2027-01-01):
        // "usagi" line 4, line 5 empty, "oishi" line 6.
        // From bar 5 the carry-over sang, but bar 6's first
        // note was ignored and "oishi" started on the next
        // note. In a real host the bar-head note sits in a
        // block whose ppq still points into the previous
        // bar; judging by block ppq alone skipped the
        // bar-head alignment for that note.
        P pBars; pBars.prepareToPlay (SR, 512);
        pBars.setLyricsText (juce::String::fromUTF8 (
            "\n\n\n"
            "\xe3\x81\x86\xe3\x81\x95\xe3\x81\x8e\n"       // usagi
            "\n"
            "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97\n"));    // oishi
        auto noteInBlock = [&] (double blockPpq, double atSec,
                                int pitch)
        {
            pBars.setTransportOverride (blockPpq, 3, 4, true,
                                        80.0);
            auto buf = renderEvents (pBars,
                { noteOnAt (atSec, pitch, 0.9f),
                  noteOffAt (atSec + 0.35, pitch) }, 0.45);
            return statsOf (buf, atSec + 0.08,
                            atSec + 0.4).rms;
        };
        // Bar 5 head (carry-over empty line): note in a
        // block starting just before the head.
        const double carryRms = noteInBlock (11.99, 0.0075, 60);
        const int carrySung = pBars.getDebugSungSyllableCount();
        // Bar 6 head ("oishi"): same block shape.
        const double headRms = noteInBlock (14.99, 0.0075, 62);
        const bool headOk = pBars.getDebugLyricLine() == 5
            && pBars.getDebugSungSyllableCount() == carrySung + 1
            && headRms > 0.02;
        // Next note in bar 6: second syllable, not a repeat
        // of the head syllable.
        noteInBlock (15.5, 0.0, 64);
        check (carryRms > 0.02 && carrySung == 1 && headOk
               && pBars.getDebugLyricSyllableIndex() == 2,
               "v1.4.1: lyric bar-head note sings line head");
        // Consecutive lyric bars, each head note in a
        // pre-head block: every head sounds, no drift.
        P pSeq; pSeq.prepareToPlay (SR, 512);
        pSeq.setLyricsText ("grace\nhow\nsound\nthat");
        bool seqOk = true;
        for (int bar = 0; bar < 4; ++bar)
        {
            pSeq.setTransportOverride (bar * 3.0 - 0.01, 3, 4,
                                       true, 80.0);
            auto buf = renderEvents (pSeq,
                { noteOnAt (0.0075, 60 + bar, 0.9f),
                  noteOffAt (0.35, 60 + bar) }, 0.45);
            seqOk = seqOk
                && pSeq.getDebugLyricLine() == bar
                && pSeq.getDebugSungSyllableCount() == bar + 1
                && statsOf (buf, 0.08, 0.4).rms > 0.02;
        }
        check (seqOk,
               "v1.4.1: consecutive bar heads all sound");
    }
    {
        // Lines map to successive bars: remaining syllables
        // are discarded at the next lyric line's bar head.
        P p; p.prepareToPlay (SR, 512);
        setSwitches (p, false, false, false);
        p.setLyricsText ("amazing grace\nhow sweet\nsound that");
        auto noteAtPpq = [&] (double ppq)
        {
            p.setTransportOverride (ppq, 3, 4, true);
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.4, 60) }, 0.45);
        };
        noteAtPpq (0.0); // amazing (a-)
        noteAtPpq (1.0); // -ma-
        noteAtPpq (3.0); // bar 2 head: -zing/grace discarded
        check (p.getDebugLastSungWord() == "how"
               && p.getDebugLyricLine() == 1,
               "lyrics: bar head discards rest of line");
        noteAtPpq (4.0); // sweet
        noteAtPpq (6.0); // bar 3: sound
        check (p.getDebugLastSungWord() == "sound"
               && p.getDebugLyricLine() == 2,
               "lyrics: lines follow successive bars");
        p.setAfterLyricsMode (keisoplug::AfterLyricsMode::Loop);
        noteAtPpq (9.0); // bar 4: Loop wraps to line 1
        check (p.getDebugLastSungWord() == "amazing"
               && p.getDebugLyricLine() == 0,
               "lyrics: Loop wraps after the last line");
    }
    {
        // Line sung out early: extra notes melisma and wait
        // for the bar head (never advance into the next line
        // early during playback).
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("grace\nhow");
        auto noteAtPpq = [&] (double ppq)
        {
            p.setTransportOverride (ppq, 3, 4, true);
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.4, 60) }, 0.45);
        };
        noteAtPpq (0.0); // grace
        const int sung = p.getDebugSungSyllableCount();
        noteAtPpq (1.0); // extra note: melisma, still bar 1
        noteAtPpq (2.0); // extra note: melisma
        check (p.getDebugSungSyllableCount() == sung,
               "lyrics: extra notes wait (melisma) for bar head");
        noteAtPpq (3.0); // bar 2: how
        check (p.getDebugLastSungWord() == "how"
               && p.getDebugSungSyllableCount() == sung + 1,
               "lyrics: next line starts at the bar head");
        // Sync into a later line on playback start (bar head).
        P p2; p2.prepareToPlay (SR, 512);
        setSwitches (p2, false, false, false);
        p2.setLyricsText ("grace\nhow\nsound");
        p2.setTransportOverride (6.0, 3, 4, true); // bar 3 head
        renderEvents (p2, { noteOnAt (0.0, 60, 0.9f),
                            noteOffAt (0.4, 60) }, 0.45);
        check (p2.getDebugLastSungWord() == "sound"
               && p2.getDebugLyricLine() == 2,
               "lyrics: playback start syncs to that bar's line");
        // Default lyrics: no hyphens, one line per bar, the
        // amazing line is followed by an empty carry line,
        // 15 lines over 15 bars in total.
        auto parsed = keisoplug::parseLyrics (keisoplug::defaultLyricsText());
        int totalSyl = 0;
        for (const auto& l : parsed.lines)
            totalSyl += (int) l.syllables.size();
        check (parsed.lines.size() == 15
               && parsed.lines[0].syllables.size() == 3
               && parsed.lines[1].syllables.empty()
               && totalSyl == 28
               && ! keisoplug::defaultLyricsText().containsChar ('-')
               && ! keisoplug::defaultLyricsText().containsChar ('|'),
               "lyrics: default text, 15 lines, empty carry line, no hyphens");
    }
    {
        // Exhausted stream, Loop mode: extra note
        // melisma, then a >300 ms gap wraps to the first
        // syllable (pre-v1.3.0 behaviour, now opt-in).
        P p; p.prepareToPlay (SR, 512);
        p.setAfterLyricsMode (keisoplug::AfterLyricsMode::Loop);
        p.setLyricsText ("grace how");
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.35, 60) }, 0.4);
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.35, 60) }, 0.4);
        const int sung = p.getDebugSungSyllableCount();
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                           noteOffAt (0.35, 60) }, 0.4);
        check (p.getDebugSungSyllableCount() == sung,
               "lyrics: extra note after the end is melisma");
        renderEvents (p, { noteOffAt (0.0, 60) }, 0.5); // gap
        renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
        check (p.getDebugLastSungWord() == "grace",
               "lyrics: gap after the end wraps to the start");
    }
    {
        // Onset delay after a coda: the next syllable must not
        // wait for the full coda (was 115-260 ms). Measured
        // from note-on to the DSP articulation sample.
        auto delayMs = [] (PluginDSP::SungSyllable first,
                           PluginDSP::SungSyllable second,
                           bool overlap)
        {
            auto dsp = makeDsp (0);
            std::vector<DspEv> ev;
            ev.push_back (sylEv (0.05, 60, first));
            if (! overlap)
                ev.push_back (offEv (0.50, 60));
            const double t2 = overlap ? 0.50 : 0.55;
            ev.push_back (sylEv (t2, 62, second));
            renderDspEvents (*dsp, ev, 1.3);
            return (dsp->getLastSyllableArticulationSample()
                    - t2 * SR) / SR * 1000.0;
        };
        const double dGrace = delayMs (syl ({ cG, cR }, vEI, { cS }),
                                       syl ({ cH }, vAH, {}, cW), true);
        const double dSound = delayMs (syl ({ cS }, vAH, { cN, cD }, cW),
                                       syl ({ cDH }, vAE, { cT }), true);
        const double dOff = delayMs (syl ({ cG, cR }, vEI, { cS }),
                                     syl ({ cH }, vAH, {}, cW), false);
        std::printf ("INFO onset delay after coda: grace %.1f ms, "
                     "sound %.1f ms, note-off+50ms %.1f ms\n",
                     dGrace, dSound, dOff);
        check (dGrace <= 70.0 && dSound <= 70.0 && dOff <= 70.0,
               "lyrics: next onset not delayed by full coda");
    }
    {
        // No-hyphen amazing carries over into the empty line: its 3
        // syllables land on bar 1 pickup, bar 2 beat 1 and
        // beat 3, then grace starts bar 3. Transport advances
        // gradually (continuous playback, no sync jumps).
        P p; p.prepareToPlay (SR, 512);
        auto advanceTo = [&] (double ppqFrom, double ppqTo)
        {
            for (double q = ppqFrom + 1.0; q < ppqTo; q += 1.0)
            {
                p.setTransportOverride (q, 3, 4, true);
                renderEvents (p, {}, 0.05);
            }
            p.setTransportOverride (ppqTo, 3, 4, true);
        };
        auto note = [&] (int pitch)
        {
            renderEvents (p, { noteOnAt (0.0, pitch, 0.9f),
                               noteOffAt (0.4, pitch) }, 0.45);
        };
        p.setTransportOverride (0.0, 3, 4, true); // bar 1 head
        renderEvents (p, {}, 0.05);
        advanceTo (0.0, 2.0);
        note (55); // a- (bar 1 beat 3 pickup)
        advanceTo (2.0, 3.0);
        note (60); // -ma- (bar 2 head, not discarded)
        advanceTo (3.0, 5.0);
        note (64); // -zing
        check (p.getDebugLastSungWord() == "amazing"
               && p.getDebugSungSyllableCount() == 3,
               "lyrics: amazing 3 syllables across the bar line");
        advanceTo (5.0, 6.0);
        note (60); // grace, bar 3 head
        check (p.getDebugLastSungWord() == "grace"
               && p.getDebugLyricLine() == 2,
               "lyrics: grace aligns at bar 3 after amazing");
    }
    {
        // Unknown words: fallback syllable + listed; retired
        // keyswitch notes are ignored.
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("zxqw grace");
        auto buf = renderEvents (p,
            { noteOnAt (0.0, 24, 0.9f), noteOnAt (0.0, 12, 0.9f),
              noteOnAt (0.05, 60, 0.9f) }, 0.7);
        check (p.getDebugSungSyllableCount() == 1
               && p.getDebugLastSungWord() == "zxqw",
               "lyrics: selector notes ignored, unknown word sung");
        check (p.getUnknownLyricWords().contains ("zxqw"),
               "lyrics: unknown word listed");
        check (statsOf (buf, 0.3, 0.65).rms > 0.01,
               "lyrics: fallback syllable sounds");
        check (keisoplug::dictionaryWords().size() == 22,
               "lyrics: override dictionary holds sample-song words only");
    }

    // --- Extremes, sample rates, NaN safety ---
    for (int engine = 0; engine < 3; ++engine)
    {
        auto p = makeProc (engine);
        setParam (*p, P::formantParameterID, 50.0f);
        setParam (*p, P::bandwidthParameterID, 200.0f);
        setParam (*p, P::grainParameterID, 100.0f);
        setParam (*p, P::brightnessParameterID, 100.0f);
        setParam (*p, P::breathParameterID, 100.0f);
        setParam (*p, P::consonantLevelParameterID, 12.0f);
        setParam (*p, P::codaLevelParameterID, 12.0f);
        setParam (*p, P::diphthongParameterID, 100.0f);
        setParam (*p, P::outputParameterID, 12.0f);
        std::vector<Ev> ev;
        for (int n = 0; n < 8; ++n)
            ev.push_back (noteOnAt (0.05 + 0.03 * n, 55 + n * 2, 1.0f));
        ev.push_back (noteOnAt (0.45, 72, 1.0f));
        ev.push_back (noteOffAt (0.80, 72));
        auto buf = renderEvents (*p, ev, 1.2);
        auto s = statsOf (buf);
        check (s.finite && s.peak < 4.0 && s.rms > 0.01,
               juce::String (engineName (engine))
               + " extremes finite, bounded, sounding");
    }
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        auto p = makeProc (0, sr);
        auto buf = renderEvents (*p, { noteOnAt (0.02, 60, 0.9f, sr) }, 0.6, sr);
        auto s = statsOf (buf, 0.3, 0.55, sr);
        check (s.finite && s.rms > 0.02,
               juce::String::formatted ("sample rate %.0f finite and sounding", sr));
    }

    // --- Example MIDIs play without breaking (if present) ---
    {
        const auto examples = juce::File::getCurrentWorkingDirectory()
                                  .getChildFile ("examples");
        int played = 0;
        for (const auto& f : examples.findChildFiles (juce::File::findFiles, false, "*.mid"))
        {
            juce::FileInputStream stream (f);
            juce::MidiFile midi;
            if (! midi.readFrom (stream))
                continue;
            std::vector<Ev> ev;
            const int ppq = juce::jmax (1, (int) midi.getTimeFormat());
            double maxTick = 0;
            for (int t = 0; t < midi.getNumTracks(); ++t)
            {
                const auto* seq = midi.getTrack (t);
                for (int i = 0; i < seq->getNumEvents(); ++i)
                {
                    const auto& msg = seq->getEventPointer (i)->message;
                    if (! (msg.isNoteOn() || msg.isNoteOff()))
                        continue;
                    maxTick = juce::jmax (maxTick, msg.getTimeStamp());
                    const double sec = msg.getTimeStamp() / ppq * 0.5; // 120 bpm
                    ev.push_back ({ (int) std::llround (sec * SR), msg });
                }
            }
            P p; p.prepareToPlay (SR, 512);
            auto buf = renderEvents (p, ev, maxTick / ppq * 0.5 + 0.6);
            auto s = statsOf (buf);
            check (s.finite && s.rms > 0.005,
                   "example MIDI plays: " + f.getFileName());
            ++played;
        }
        std::printf ("INFO example MIDIs played: %d\n", played);
    }

    // --- CPU worst case: 16 notes x 4 ensemble voices ---
    for (int engine = 0; engine < 3; ++engine)
    {
        P p; p.prepareToPlay (SR, 512);
        setSwitches (p, false, false, false); // poly worst case
        setParam (p, P::engineParameterID, (float) engine);
        setParam (p, P::voicesParameterID, 4.0f);
        std::vector<Ev> ev;
        for (int n = 0; n < 16; ++n)
            ev.push_back (noteOnAt (0.02, 48 + n, 0.9f));
        renderEvents (p, ev, 0.5);
        const auto t0 = std::chrono::steady_clock::now();
        auto buf = renderEvents (p, {}, 2.0);
        const double wall = std::chrono::duration<double> (
            std::chrono::steady_clock::now() - t0).count();
        std::printf ("INFO CPU %s 16 notes x 4 voices: %.1f%% of realtime "
                     "(2.0 s audio in %.3f s wall, active grains %d)\n",
                     engineName (engine), wall / 2.0 * 100.0, wall,
                     p.getDebugActiveGrainCount());
        check (statsOf (buf).finite && wall < 2.0,
               juce::String (engineName (engine)) + " worst case faster than realtime");
    }

    // --- Every factory preset sets every sound parameter ---
    {
        P p; p.prepareToPlay (SR, 512);
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        auto runBlock = [&] { buf.clear(); p.processBlock (buf, midi); };
        const char* snapIds[] = {
            P::engineParameterID, P::formantParameterID, P::bandwidthParameterID,
            P::grainParameterID, P::brightnessParameterID, P::breathParameterID,
            P::consonantLevelParameterID, P::consonantTimeParameterID,
            P::codaLevelParameterID, P::diphthongParameterID,
            P::glideParameterID, P::voicesParameterID, P::detuneParameterID,
            P::widthParameterID, P::vibratoRateParameterID,
            P::vibratoDepthParameterID, P::velSensParameterID
        };
        bool allOk = true;
        for (int preset = 0; preset < 14; ++preset)
        {
            setParam (p, P::presetParameterID, (float) preset);
            p.requestPresetReapply (preset);
            runBlock();
            std::vector<float> captured;
            for (auto* id : snapIds)
                captured.push_back (getParam (p, id));
            for (auto* id : snapIds)
                setParam (p, id, getParam (p, id) + 7.0f);
            setParam (p, P::outputParameterID, -6.0f);
            p.requestPresetReapply (preset);
            runBlock();
            for (size_t i = 0; i < captured.size(); ++i)
                if (std::abs (getParam (p, snapIds[i]) - captured[i]) > 0.01f)
                    allOk = false;
            if (std::abs (getParam (p, P::outputParameterID) + 6.0f) > 0.01f)
                allOk = false;
        }
        check (allOk, "all 14 presets set all 17 sound params, Output untouched");
    }

    // --- Snapshot / A-B / user preset / program change ---
    {
        P p; p.prepareToPlay (SR, 512);
        setParam (p, P::grainParameterID, 33.0f);
        setParam (p, P::codaLevelParameterID, 5.0f);
        setParam (p, P::outputParameterID, -9.0f);
        auto snap = p.captureParameterSnapshot();
        setParam (p, P::grainParameterID, 77.0f);
        setParam (p, P::codaLevelParameterID, -5.0f);
        setParam (p, P::outputParameterID, 3.0f);
        p.applyParameterSnapshot (snap);
        check (std::abs (getParam (p, P::grainParameterID) - 33.0f) < 0.01f
               && std::abs (getParam (p, P::codaLevelParameterID) - 5.0f) < 0.01f,
               "snapshot round-trip restores values (incl. Coda Level)");
        check (std::abs (getParam (p, P::outputParameterID) - 3.0f) < 0.01f,
               "snapshot leaves Output untouched");
        p.setActiveABSlot (1);
        setParam (p, P::grainParameterID, 88.0f);
        p.setActiveABSlot (0);
        check (std::abs (getParam (p, P::grainParameterID) - 33.0f) < 0.01f,
               "A/B switch away and back keeps A's edit");
        const juce::String name = "ReviChoirEN Test Preset";
        keisoplug::deleteUserPreset (name);
        check (p.saveUserPreset (name), "user preset save");
        setParam (p, P::grainParameterID, 71.0f);
        setParam (p, P::outputParameterID, -4.0f);
        check (p.loadUserPreset (name)
               && std::abs (getParam (p, P::grainParameterID) - 33.0f) < 0.01f
               && std::abs (getParam (p, P::outputParameterID) + 4.0f) < 0.01f,
               "user preset load restores values, Output untouched");
        check (p.deleteUserPreset (name), "user preset delete");
        // Program change 5 -> 006 PAF Choir.
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer pcMidi;
        pcMidi.addEvent (juce::MidiMessage::programChange (1, 5), 0);
        p.processBlock (buf, pcMidi);
        p.applyPendingProgramChange();
        juce::MidiBuffer empty;
        p.processBlock (buf, empty);
        check (getParam (p, P::engineParameterID) == 2.0f
               && getParam (p, P::presetParameterID) == 5.0f,
               "program change applies factory preset");
        // CC31 / CC32 write Coda Level / Diphthong.
        juce::MidiBuffer ccMidi;
        ccMidi.addEvent (juce::MidiMessage::controllerEvent (1, 31, 127), 0);
        ccMidi.addEvent (juce::MidiMessage::controllerEvent (1, 32, 0), 0);
        p.processBlock (buf, ccMidi);
        check (std::abs (getParam (p, P::codaLevelParameterID) - 12.0f) < 0.2f
               && std::abs (getParam (p, P::diphthongParameterID)) < 0.6f,
               "CC31/CC32 write Coda Level / Diphthong");
        // State save/restore round-trip.
        setParam (p, P::grainParameterID, 44.0f);
        juce::MemoryBlock state;
        p.getStateInformation (state);
        P p2; p2.prepareToPlay (SR, 512);
        p2.setStateInformation (state.getData(), (int) state.getSize());
        check (std::abs (getParam (p2, P::grainParameterID) - 44.0f) < 0.01f,
               "state save/restore round-trip");
        // Lyrics text and start bar round-trip; a pre-lyrics
        // state (no LyricsState child) still loads with defaults.
        p.setLyricsText ("grace how\nsweet the");
        p.setLyricsStartBar (3);
        juce::MemoryBlock lyricState;
        p.getStateInformation (lyricState);
        P p3; p3.prepareToPlay (SR, 512);
        p3.setStateInformation (lyricState.getData(),
                                (int) lyricState.getSize());
        check (p3.getLyricsText() == "grace how\nsweet the"
               && p3.getLyricsStartBar() == 3,
               "lyrics state round-trip (text + start bar)");
        auto xml = P::getXmlFromBinary (lyricState.getData(),
                                        (int) lyricState.getSize());
        check (xml != nullptr, "state XML readable for old-state test");
        if (xml != nullptr)
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            tree.removeChild (tree.getChildWithName ("LyricsState"), nullptr);
            tree.removeChild (tree.getChildWithName ("ABState"), nullptr);
            std::unique_ptr<juce::XmlElement> oldXml (tree.createXml());
            juce::MemoryBlock oldState;
            P::copyXmlToBinary (*oldXml, oldState);
            P p4; p4.prepareToPlay (SR, 512);
            p4.setLyricsText ("grace");
            p4.setStateInformation (oldState.getData(),
                                    (int) oldState.getSize());
            check (std::abs (getParam (p4, P::grainParameterID) - 44.0f) < 0.01f
                   && p4.getLyricsText() == "grace",
                   "old state without LyricsState loads, lyrics kept");
        }
    }

    // --- Kana lyrics (v1.2.0): 1 mora = 1 syllable ---
    {
        using namespace keisoplug;
        auto sylCount = [] (const ParsedLyrics& p)
        {
            int n = 0;
            for (const auto& l : p.lines) n += (int) l.syllables.size();
            return n;
        };
        const auto doremi = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f\xe3\x83\x95\xe3\x82\xa1"
            "\xe3\x82\xbd\xe3\x83\xa9\xe3\x82\xb7\xe3\x83\x89")); // doremifasorashido
        check (sylCount (doremi) == 8
               && doremi.lines[0].syllables[0].onset[0] == Cons::D
               && doremi.lines[0].syllables[1].onset[0] == Cons::R
               && doremi.lines[0].syllables[6].onset[0] == Cons::SH,
               "kana: katakana scale = 8 morae, ra-row = r, shi = sh");
        const auto yoon = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x81\x8d\xe3\x82\x83\xe3\x81\x97\xe3\x82\x85\xe3\x81\xa1"
            "\xe3\x82\x87\xe3\x81\x98")); // kya shu cho ji
        check (sylCount (yoon) == 4
               && yoon.lines[0].syllables[0].onsetCount == 2
               && yoon.lines[0].syllables[0].onset[1] == Cons::Y
               && yoon.lines[0].syllables[1].onset[0] == Cons::SH
               && yoon.lines[0].syllables[2].onset[0] == Cons::CH
               && yoon.lines[0].syllables[3].onset[0] == Cons::J,
               "kana: yoon is one mora (kya/shu/cho/ji)");
        const auto sokuon = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x81\x8c\xe3\x81\xa3\xe3\x81\x93\xe3\x81\x86")); // gakkou
        check (sylCount (sokuon) == 3
               && sokuon.lines[0].syllables[0].codaCount == 1
               && sokuon.lines[0].syllables[0].coda[0] == Cons::K,
               "kana: sokuon closes previous syllable, no note consumed");
        const auto hatsuon = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x81\x8b\xe3\x82\x93\xe3\x81\x98")); // kanji
        check (sylCount (hatsuon) == 2
               && hatsuon.lines[0].syllables[0].codaCount == 1
               && hatsuon.lines[0].syllables[0].coda[0] == Cons::NG,
               "kana: moraic n is an ng coda, no note consumed");
        const auto choon = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x82\xb9\xe3\x82\xa4\xe3\x83\xbc\xe3\x83\x88")); // suiito
        check (sylCount (choon) == 3,
               "kana: long mark consumes no note");
        const auto small = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x81\xb5\xe3\x82\xa1\xe3\x81\xa6\xe3\x81\x83\xe3\x81\x86"
            "\xe3\x81\x83\xe3\x83\xb4\xe3\x82\xa1")); // fa ti wi va
        check (sylCount (small) == 4
               && small.lines[0].syllables[0].onset[0] == Cons::F
               && small.lines[0].syllables[0].vowel == lyricvowel::AH
               && small.lines[0].syllables[2].onset[0] == Cons::W
               && small.lines[0].syllables[3].onset[0] == Cons::V,
               "kana: small-vowel combos (fa/ti/wi/va)");
        const auto particles = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x82\x92\xe3\x81\xaf\xe3\x81\xb8")); // wo ha he
        check (sylCount (particles) == 3
               && particles.lines[0].syllables[0].onsetCount == 0
               && particles.lines[0].syllables[0].vowel == lyricvowel::AW
               && particles.lines[0].syllables[1].onset[0] == Cons::H
               && particles.lines[0].syllables[2].onset[0] == Cons::H,
               "kana: wo=o, ha=ha, he=he (as written)");
        const auto mixed = parseLyrics (juce::String::fromUTF8 (
            "\xe3\x81\x82\xe3\x82\x81\xe3\x81\x84\xe3\x81\x98\xe3\x82\x93"
            "\xe3\x81\x90 || grace how |")); // ameijingu || grace how |
        // Legacy "|" is whitespace now: one line, 5 + 2
        // syllables, nothing breaks.
        check (mixed.lines.size() == 1
               && mixed.lines[0].syllables.size() == 7
               && mixed.unknownWords.isEmpty(),
               "kana: mixed kana/English, legacy | read as space");
        const auto unknown = parseLyrics (juce::String::fromUTF8 (
            "zxqw \xe3\x81\x82"));
        check (unknown.unknownWords.size() == 1
               && unknown.unknownWords[0] == "zxqw"
               && sylCount (unknown) == 2,
               "kana: unknown English still falls back, kana unaffected");
        // Processor: kana advances one mora per note even after
        // a >300 ms gap (no word-skip inside kana).
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText (juce::String::fromUTF8 (
            "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88")); // a i u e
        for (int i = 0; i < 4; ++i)
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.3, 60) }, 0.85);
        check (p.getDebugSungSyllableCount() == 4
               && p.getDebugLastSungWord() == juce::String::fromUTF8 ("\xe3\x81\x88"),
               "kana: gap over 300 ms does not skip morae");
        // Kana state round-trip.
        juce::MemoryBlock kanaState;
        p.getStateInformation (kanaState);
        P p2; p2.prepareToPlay (SR, 512);
        p2.setStateInformation (kanaState.getData(),
                                (int) kanaState.getSize());
        check (p2.getLyricsText() == p.getLyricsText(),
               "kana: lyrics text state round-trip");
    }

    // --- Bar-number gutter calculation (v1.2.1) ---
    {
        using keisoplug::lyricLineStartBars;
        const auto bars = lyricLineStartBars (keisoplug::defaultLyricsText(), 1);
        check (bars.size() == 15 && bars[0] == 1 && bars[1] == 2
               && bars[2] == 3 && bars[14] == 15,
               "gutter: default lyrics number 1..15, one bar per line");
        const auto shifted = lyricLineStartBars (keisoplug::defaultLyricsText(), 5);
        check (shifted[0] == 5 && shifted[1] == 6 && shifted[2] == 7,
               "gutter: Start bar 5 shifts numbers to 5,6,7,...");
        const auto multi = lyricLineStartBars ("a | b | c |\nd |\n", 1);
        check (multi.size() == 3 && multi[0] == 1 && multi[1] == 2
               && multi[2] == 3,
               "gutter: | does not affect numbering, one per line");
        const auto noBars = lyricLineStartBars ("one\n\ntwo\nthree |", 1);
        check (noBars.size() == 4 && noBars[0] == 1 && noBars[1] == 2
               && noBars[2] == 3 && noBars[3] == 4,
               "gutter: lines without | number 1,2,3,... (v1.2.3)");
        const auto afterEmpty = lyricLineStartBars ("a |\n\nb |", 10);
        check (afterEmpty.size() == 3 && afterEmpty[0] == 10
               && afterEmpty[1] == 11 && afterEmpty[2] == 12,
               "gutter: empty line counted as one line (v1.2.3)");
        const auto kanaLines = lyricLineStartBars (
            juce::String::fromUTF8 ("\n\n\n\n\n\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae\n"), 1);
        check (kanaLines.size() == 7 && kanaLines[0] == 1
               && kanaLines[5] == 6 && kanaLines[6] == 7,
               "gutter: blank lines then kana line numbers 1..7");
    }

    // --- Playback follow scroll (v1.2.2) ---
    {
        using namespace keisoplug;
        const auto parsed = parseLyrics (defaultLyricsText());
        check (parsed.sectionTextLines.size() == 15
               && parsed.sectionTextLines[0] == 0
               && parsed.sectionTextLines[1] == 1
               && parsed.sectionTextLines[14] == 14,
               "follow: default lines map to text lines 0..14");
        const auto mixed = parseLyrics ("grace | how |\nsweet the\nsound |");
        check (mixed.lines.size() == 3
               && mixed.sectionTextLines.size() == 3
               && mixed.sectionTextLines[0] == 0
               && mixed.sectionTextLines[1] == 1
               && mixed.sectionTextLines[2] == 2,
               "follow: legacy | lines still map line by line");
        // 3/4: bar 1 = amazing, bar 2 = empty carry line,
        // bar 3 = grace how, bar 10 = line 9, loop to bar 1.
        check (lyricCurrentSection (parsed, true, true, 0.0, 3.0, 1, 0, 0) == 0
               && lyricCurrentSection (parsed, true, true, 3.0, 3.0, 1, 0, 0) == 1
               && lyricCurrentSection (parsed, true, true, 6.0, 3.0, 1, 0, 0) == 2,
               "follow: transport bar gives its line (empty line too)");
        check (lyricCurrentSection (parsed, true, true, 27.0, 3.0, 1, 0, 0) == 9
               && lyricCurrentSection (parsed, true, true, 0.0, 3.0, 1, 8, 9) == 0,
               "follow: seek jump and loop fold-back give new section");
        check (lyricCurrentSection (parsed, true, true, 0.0, 3.0, 5, 0, 0) == -1
               && lyricCurrentSection (parsed, true, true, 12.0, 3.0, 5, 0, 0) == 0,
               "follow: before Start bar none, at Start bar section 0");
        check (lyricCurrentSection (parsed, false, false, 0.0, 4.0, 1, 3, 0) == -1
               && lyricCurrentSection (parsed, false, false, 0.0, 4.0, 1, 3, 5) == 3
               && lyricCurrentSection (parsed, true, false, 27.0, 3.0, 1, 3, 5) == 3,
               "follow: no transport / stopped uses last sung line");
        const auto noMarker = parseLyrics ("one\ntwo\nthree\nfour");
        check (lyricCurrentSection (noMarker, true, true, 0.0, 4.0, 1, 0, 0) == 0
               && lyricCurrentSection (noMarker, true, true, 8.0, 4.0, 1, 0, 0) == 2
               && lyricCurrentSection (noMarker, true, true, 16.0, 4.0, 1, 0, 0) == 3
               && lyricCurrentSection (noMarker, true, true, 4.0, 4.0, 3, 0, 0) == -1
               && lyricCurrentSection (noMarker, true, true, 12.0, 4.0, 3, 0, 0) == 1,
               "follow: bar -> line, past end stays on last line");
        check (lyricSectionTextLine (noMarker, 2) == 2,
               "follow: line index is its text line");
        check (lyricFollowScrollDelta (40, 20, 110, false) == 0
               && lyricFollowScrollDelta (200, 20, 110, false) == 180
               && lyricFollowScrollDelta (-50, 20, 110, false) == -70
               && lyricFollowScrollDelta (100, 20, 110, false) == 80
               && lyricFollowScrollDelta (200, 20, 110, true) == 0,
               "follow: visible/editing no scroll, else 2nd row");
    }
    {
        // Editor integration: transport at bar 20 of 25 lines
        // scrolls the view, caret/selection untouched; loop
        // back to bar 1 scrolls home; editing pauses follow.
        P p; p.prepareToPlay (SR, 512);
        juce::String text;
        for (int i = 0; i < 24; ++i)
            text += "grace how\n";
        text += "see";
        p.setLyricsText (text);
        std::unique_ptr<juce::AudioProcessorEditor> editorBase (p.createEditor());
        auto* editor = dynamic_cast<ReviChoirENAudioProcessorEditor*> (editorBase.get());
        juce::TextEditor* lyricsEd = nullptr;
        if (editor != nullptr)
            for (auto* child : editor->getChildren())
                if (auto* te = dynamic_cast<juce::TextEditor*> (child))
                    if (te->getHeight() == 288)
                        lyricsEd = te;
        check (editor != nullptr && lyricsEd != nullptr,
               "follow editor: created with lyrics editor");
        if (editor != nullptr && lyricsEd != nullptr)
        {
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            auto playBar = [&] (int bar)
            {
                p.setTransportOverride ((bar - 1) * 3.0, 3, 4, true);
                buf.clear();
                p.processBlock (buf, midi);
                editor->updateLyricFollow();
            };
            lyricsEd->setCaretPosition (5);
            playBar (20);
            check (editor->getLyricsCurrentLine() == 19
                   && editor->getLyricsViewPositionY() > 0,
                   "follow editor: bar 20 scrolls to line 20");
            check (lyricsEd->getCaretPosition() == 5,
                   "follow editor: caret not moved by scroll");
            const int yAt20 = editor->getLyricsViewPositionY();
            playBar (20);
            check (editor->getLyricsViewPositionY() == yAt20,
                   "follow editor: same line visible, no re-scroll");
            playBar (1);
            check (editor->getLyricsCurrentLine() == 0
                   && editor->getLyricsViewPositionY() == 0,
                   "follow editor: loop to bar 1 scrolls home");
            // v1.3.0: keyboard focus alone must NOT pause
            // follow (one click used to stop it for good).
            lyricsEd->grabKeyboardFocus();
            playBar (20);
            check (editor->getLyricsCurrentLine() == 19
                   && editor->getLyricsViewPositionY() > 0,
                   "follow editor: focus alone does not pause follow");
            // Manual scroll holds follow off for this line...
            auto* led = dynamic_cast<LyricsTextEditor*> (lyricsEd);
            check (led != nullptr, "follow editor: lyrics editor type");
            if (led != nullptr)
            {
                led->setViewPositionYForTest (0);
                editor->updateLyricFollow();
                check (editor->getLyricsViewPositionY() == 0,
                       "follow editor: manual scroll not fought same line");
                // ...and the next line change resumes it.
                playBar (21);
                check (editor->getLyricsCurrentLine() == 20
                       && editor->getLyricsViewPositionY() > 0,
                       "follow editor: next line resumes after manual scroll");
                // Edit pause: recent edit holds, expiry resumes
                // (every-tick visibility re-check catches up).
                playBar (1);
                const auto now = juce::Time::getMillisecondCounter();
                led->noteEditActivity (now);
                p.setTransportOverride (19 * 3.0, 3, 4, true);
                buf.clear();
                p.processBlock (buf, midi);
                editor->updateLyricFollowAt (now + 100);
                check (editor->getLyricsViewPositionY() == 0,
                       "follow editor: recent edit pauses follow");
                editor->updateLyricFollowAt (now + 2600);
                check (editor->getLyricsViewPositionY() > 0,
                       "follow editor: follow resumes after edit pause");
                // Insertion stamps activity; IME underlining
                // marks composition until it clears.
                const auto beforeInsert = led->getLastEditMs();
                led->insertTextAtCaret ("");
                check (led->getLastEditMs() >= beforeInsert
                       && led->getLastEditMs() > 0,
                       "follow editor: insertion stamps edit activity");
                led->setTemporaryUnderlining ({ juce::Range<int> (0, 1) });
                const bool composing = led->isImeComposing();
                led->setTemporaryUnderlining ({});
                check (composing && ! led->isImeComposing(),
                       "follow editor: IME underlining marks composition");
            }
            juce::Component::unfocusAllComponents();
        }
    }

    // --- After-lyrics modes (v1.3.0) ---
    {
        using namespace keisoplug;
        const auto ra = juce::String::fromUTF8 ("\xe3\x83\xa9");
        const auto do_ = juce::String::fromUTF8 ("\xe3\x83\x89");
        // Pure helpers: syllable table + edit-pause window +
        // current-line clamp in every mode (Loop included).
        const auto laSyl = afterLyricsSyllable (AfterLyricsMode::LaLaLa, 5);
        const auto shiSyl = afterLyricsSyllable (AfterLyricsMode::DoReMi, 6);
        const auto doAgain = afterLyricsSyllable (AfterLyricsMode::DoReMi, 7);
        check (laSyl.word == ra && laSyl.onset[0] == Cons::R
               && laSyl.vowel == lyricvowel::AH
               && shiSyl.onset[0] == Cons::SH
               && doAgain.word == do_,
               "after: la syllable, do-re-mi cycle wraps after shi");
        check (! lyricFollowEditing (10000, 0, false)
               && lyricFollowEditing (10000, 10000, false)
               && lyricFollowEditing (12499, 10000, false)
               && ! lyricFollowEditing (12500, 10000, false)
               && lyricFollowEditing (99999, 10000, true),
               "follow: edit pause 2.5 s window, IME composing holds");
        const auto def = parseLyrics (defaultLyricsText());
        bool clampAll = true;
        for (auto mode : { AfterLyricsMode::Loop, AfterLyricsMode::Silence,
                           AfterLyricsMode::LaLaLa, AfterLyricsMode::DoReMi })
            clampAll = clampAll
                && lyricCurrentSection (def, true, true, 60.0, 3.0, 1, 0, 0,
                                        mode) == 14;
        check (clampAll,
               "follow: past last line stays on last line, all modes");

        auto singOne = [] (P& p, int note = 60)
        {
            renderEvents (p, { noteOnAt (0.0, note, 0.9f),
                               noteOffAt (0.35, note) }, 0.4);
        };
        // Default mode is La la la; stream exhausted.
        {
            P p; p.prepareToPlay (SR, 512);
            check (p.getAfterLyricsMode() == AfterLyricsMode::LaLaLa,
                   "after: default mode is La la la");
            p.setLyricsText ("grace how");
            singOne (p); singOne (p);
            singOne (p);
            check (p.getDebugLastSungWord() == ra
                   && p.getCurrentLyricDisplay().contains ("After lyrics"),
                   "after: exhausted sings ra (default)");
            singOne (p);
            check (p.getDebugLastSungWord() == ra
                   && p.getDebugSungSyllableCount() == 4,
                   "after: ra repeats every note, no wrap to grace");
        }
        // Do re mi cycle + chord counts once.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setAfterLyricsMode (AfterLyricsMode::DoReMi);
            p.setLyricsText ("grace how");
            singOne (p); singOne (p);
            const char* expected[] = {
                "\xe3\x83\x89", "\xe3\x83\xac", "\xe3\x83\x9f",
                "\xe3\x83\x95\xe3\x82\xa1", "\xe3\x82\xbd",
                "\xe3\x83\xa9", "\xe3\x82\xb7", "\xe3\x83\x89" };
            bool seqOk = true;
            for (auto* e : expected)
            {
                singOne (p);
                if (p.getDebugLastSungWord() != juce::String::fromUTF8 (e))
                    seqOk = false;
            }
            check (seqOk, "after: do re mi fa so la shi do cycle");
            P p2; p2.prepareToPlay (SR, 512);
            p2.setAfterLyricsMode (AfterLyricsMode::DoReMi);
            p2.setLyricsText ("grace");
            singOne (p2);
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f),
                                noteOnAt (0.0, 64, 0.85f),
                                noteOffAt (0.35, 60),
                                noteOffAt (0.35, 64) }, 0.4);
            const bool chordDo = p2.getDebugLastSungWord() == do_;
            singOne (p2);
            check (chordDo
                   && p2.getDebugLastSungWord()
                          == juce::String::fromUTF8 ("\xe3\x83\xac"),
                   "after: chord sings same do-re-mi syllable once");
        }
        // Silence: held-note bookkeeping, chord silence,
        // overlapping sounding note released.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setAfterLyricsMode (AfterLyricsMode::Silence);
            p.setLyricsText ("grace how");
            singOne (p); singOne (p);
            auto buf = renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.8);
            check (p.getDebugLastSungWord() == "(silence)"
                   && p.getDebugHeldLyricCount() == 1
                   && statsOf (buf, 0.35, 0.75).rms < 0.01,
                   "after: silence note held but does not sound");
            renderEvents (p, { noteOffAt (0.0, 60) }, 0.2);
            check (p.getDebugHeldLyricCount() == 0,
                   "after: silence note-off clears held note");
            auto chordBuf = renderEvents (p,
                { noteOnAt (0.0, 60, 0.9f), noteOnAt (0.01, 64, 0.85f),
                  noteOnAt (0.02, 67, 0.85f) }, 0.8);
            check (p.getDebugHeldLyricCount() == 3
                   && statsOf (chordBuf, 0.35, 0.75).rms < 0.01,
                   "after: silence chord joins stay silent");
            renderEvents (p, { noteOffAt (0.0, 60), noteOffAt (0.0, 64),
                               noteOffAt (0.0, 67) }, 0.2);
            check (p.getDebugHeldLyricCount() == 0,
                   "after: silence chord note-offs clear all");
            // Sounding lyric note overlapped by a silence note.
            P p2; p2.prepareToPlay (SR, 512);
            p2.setAfterLyricsMode (AfterLyricsMode::Silence);
            p2.setLyricsText ("grace");
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f) }, 0.5);
            auto overBuf = renderEvents (p2,
                { noteOnAt (0.0, 62, 0.9f) }, 1.0);
            check (statsOf (overBuf, 0.6, 0.95).rms < 0.01,
                   "after: silence note releases sounding lyric note");
            renderEvents (p2, { noteOffAt (0.0, 60),
                                noteOffAt (0.0, 62) }, 0.2);
            check (p2.getDebugHeldLyricCount() == 0,
                   "after: released + silent note-offs are no-ops");
            // Same pitch: sounding lyric note retriggered by
            // a silence note must not leave a stuck voice.
            P p3; p3.prepareToPlay (SR, 512);
            p3.setAfterLyricsMode (AfterLyricsMode::Silence);
            p3.setLyricsText ("grace");
            renderEvents (p3, { noteOnAt (0.0, 60, 0.9f) }, 0.5);
            auto sameBuf = renderEvents (p3,
                { noteOnAt (0.0, 60, 0.9f) }, 1.0);
            check (statsOf (sameBuf, 0.6, 0.95).rms < 0.01,
                   "after: same-pitch silence retrigger releases voice");
            renderEvents (p3, { noteOffAt (0.0, 60) }, 0.2);
            check (p3.getDebugHeldLyricCount() == 0,
                   "after: same-pitch silence note-off clears held");
        }
        // Lines + transport: extra-note melisma kept, past
        // the last line switches to after mode and stays;
        // seek back inside re-enters the lyrics.
        {
            P p; p.prepareToPlay (SR, 512); // La la la default
            p.setLyricsText ("grace\nhow");
            auto noteAtPpq = [&] (double ppq)
            {
                p.setTransportOverride (ppq, 3, 4, true);
                renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                                   noteOffAt (0.4, 60) }, 0.45);
            };
            noteAtPpq (0.0); // grace
            const int sung1 = p.getDebugSungSyllableCount();
            noteAtPpq (1.0); // extra in line: melisma
            check (p.getDebugSungSyllableCount() == sung1
                   && p.getDebugLastSungWord() == "grace",
                   "after: line extra note still melisma (La mode)");
            noteAtPpq (3.0); // how
            noteAtPpq (4.0); // extra in last line: melisma
            check (p.getDebugLastSungWord() == "how",
                   "after: last line extra note melisma till bar head");
            noteAtPpq (6.0); // bar 3, past the end
            check (p.getDebugLastSungWord() == ra
                   && p.getDebugBeyondLyrics()
                   && p.getDebugLyricLine() == 1,
                   "after: past last line sings ra, line stays last");
            noteAtPpq (7.0); // same bar, still after
            noteAtPpq (9.0); // bar 4, still after
            check (p.getDebugLastSungWord() == ra,
                   "after: beyond-lyrics state persists across bars");
            noteAtPpq (0.0); // loop fold-back into the lyrics
            check (p.getDebugLastSungWord() == "grace"
                   && ! p.getDebugBeyondLyrics(),
                   "after: seek back inside re-enters lyrics");
            // Mode switch while beyond: Loop wraps next note.
            noteAtPpq (6.0);
            p.setAfterLyricsMode (AfterLyricsMode::Loop);
            noteAtPpq (7.0);
            check (p.getDebugLastSungWord() == "grace",
                   "after: switching to Loop while beyond wraps");
        }
        // Sync starting past the end, no-transport stream,
        // gap-skip past the end,
        // empty lyrics.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("grace\nhow");
            p.setTransportOverride (12.0, 3, 4, true); // bar 5
            singOne (p);
            check (p.getDebugLastSungWord() == ra,
                   "after: playback start past last line sings ra");
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText ("grace\nhow");
            p2.setTransportOverride (16.0, 4, 4, true); // bar 5, 2 lines
            singOne (p2);
            check (p2.getDebugLastSungWord() == ra,
                   "after: playback start past last line sings ra");
            P p3; p3.prepareToPlay (SR, 512);
            p3.setLyricsText ("grace\nhow");
            singOne (p3); singOne (p3); singOne (p3);
            check (p3.getDebugLastSungWord() == ra,
                   "after: no transport stream exhausted sings ra");
            P p4; p4.prepareToPlay (SR, 512);
            p4.setLyricsText ("amazing");
            renderEvents (p4, { noteOnAt (0.0, 60, 0.9f),
                                noteOffAt (0.3, 60) }, 0.85); // gap >300
            singOne (p4);
            check (p4.getDebugLastSungWord() == ra,
                   "after: gap-skip past the end sings ra, no wrap");
            P p5; p5.prepareToPlay (SR, 512);
            p5.setLyricsText ("");
            singOne (p5);
            check (p5.getDebugLastSungWord() == ra,
                   "after: empty lyrics sings ra in La mode");
            P p6; p6.prepareToPlay (SR, 512);
            p6.setAfterLyricsMode (AfterLyricsMode::Silence);
            p6.setLyricsText ("");
            auto emptyBuf = renderEvents (p6,
                { noteOnAt (0.0, 60, 0.9f),
                  noteOffAt (0.5, 60) }, 0.8);
            check (statsOf (emptyBuf, 0.1, 0.7).rms < 0.01,
                   "after: empty lyrics silent in Silence mode");
            // Mode change does not reset lyric position.
            P p7; p7.prepareToPlay (SR, 512);
            p7.setLyricsText ("grace how");
            singOne (p7);
            p7.setAfterLyricsMode (AfterLyricsMode::DoReMi);
            singOne (p7);
            check (p7.getDebugLastSungWord() == "how",
                   "after: mode change keeps lyric position");
        }
    }

    // --- One line = one bar (v1.4.0 simple rule) ---
    {
        auto noteAt = [] (P& p, double ppq, int pitch = 60)
        {
            p.setTransportOverride (ppq, 3, 4, true);
            renderEvents (p, { noteOnAt (0.0, pitch, 0.9f),
                               noteOffAt (0.4, pitch) }, 0.45);
        };
        auto kana = [] (const char* utf8)
        {
            return juce::String::fromUTF8 (utf8);
        };
        // The user's exact song condition (2027-01-01): four
        // empty lines align usagi with bar 5, Start bar 1,
        // 3/4, playback from bar 5 (ppq 12). Must sing the
        // lyrics, not la-la-la.
        const auto userLyrics = kana (
            "\n\n\n\n"
            "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae\n"          // usagi
            "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97\n"          // oishi
            "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe\n" // kano yama
            "\n"
            "\xe3\x81\x93\xe3\x81\xb6\xe3\x81\xaa\n"          // kobuna
            "\xe3\x81\xa4\xe3\x82\x8a\xe3\x81\x97\n"          // tsurishi
            "\xe3\x81\x8b\xe3\x81\xae\xe3\x81\x8b\xe3\x82\x8f\n"); // kano kawa
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            p.setLyricsStartBar (1); // After = La la la default
            noteAt (p, 12.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xa6")
                   && ! p.getDebugBeyondLyrics(),
                   "v1.4: user song, bar 5 start sings u (not la)");
            noteAt (p, 13.0); noteAt (p, 14.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xae")
                   && p.getDebugSungSyllableCount() == 3,
                   "v1.4: user song, usagi sung in bar 5");
            noteAt (p, 15.0); noteAt (p, 16.0); noteAt (p, 17.0);
            noteAt (p, 18.0); noteAt (p, 19.0); noteAt (p, 20.0);
            noteAt (p, 21.0); // bar 8 empty line: leftover ma
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\xbe"),
                   "v1.4: user song, empty line bar carries leftover");
            noteAt (p, 24.0); // bar 9: kobuna
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x93"),
                   "v1.4: user song, next lyric line at its bar");
        }
        {
            // Same song played from bar 1 with no notes until
            // bar 5: sync must survive the silent intro.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            for (double q = 0.0; q < 12.0; q += 0.5)
            {
                p.setTransportOverride (q, 3, 4, true);
                renderEvents (p, {}, 0.05);
            }
            noteAt (p, 12.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xa6")
                   && ! p.getDebugBeyondLyrics(),
                   "v1.4: user song, silent intro then bar 5 sings u");
        }
        {
            // Legacy "|" at each lyric line (and on empty
            // lines) is whitespace now: same result.
            const auto withBars = kana (
                "|\n|\n|\n|\n"
                "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae |\n"
                "\xe3\x81\x8a\xe3\x81\x84\xe3\x81\x97 |\n"
                "\xe3\x81\x8b\xe3\x81\xae\xe3\x82\x84\xe3\x81\xbe |\n"
                "|\n"
                "\xe3\x81\x93\xe3\x81\xb6\xe3\x81\xaa |\n"
                "\xe3\x81\xa4\xe3\x82\x8a\xe3\x81\x97 |\n"
                "\xe3\x81\x8b\xe3\x81\xae\xe3\x81\x8b\xe3\x82\x8f |\n");
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (withBars);
            noteAt (p, 12.0); noteAt (p, 13.0); noteAt (p, 14.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xae")
                   && ! p.getDebugBeyondLyrics(),
                   "v1.4: legacy | lyrics sing usagi at bar 5");
            // Old default style on one line still sings.
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText ("amazing || grace how |");
            noteAt (p2, 0.0);
            check (p2.getDebugLastSungWord() == "amazing",
                   "v1.4: legacy || on one line still sings");
        }
        {
            // Carry-over: more syllables than notes in the
            // bar, next line empty, then a lyric line.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (kana (
                "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n"
                "\n"
                "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\n")); // aiueo / / kakiku
            noteAt (p, 0.0); noteAt (p, 1.0); noteAt (p, 2.0);
            noteAt (p, 3.0); // empty bar: leftover e
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x88"),
                   "v1.4: carry-over sings leftover in empty bar");
            noteAt (p, 4.0); // o
            noteAt (p, 5.0); // extra: melisma, no early advance
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8a")
                   && p.getDebugSungSyllableCount() == 5,
                   "v1.4: empty bar extra note melisma");
            noteAt (p, 6.0); // ka
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8b"),
                   "v1.4: next lyric line head after carry bar");
        }
        {
            // Leftover discarded at a lyric line's bar head.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (kana (
                "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n"
                "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\n"));
            noteAt (p, 0.0); noteAt (p, 1.0); noteAt (p, 2.0);
            noteAt (p, 3.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8b"),
                   "v1.4: leftover discarded at lyric line head");
        }
        {
            // Mid-bar start: silent (no melisma) until the
            // next bar, held note across the head stays
            // silent, re-struck note sings the line head.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            p.setTransportOverride (13.0, 3, 4, true); // bar 5 beat 2
            auto waitBuf = renderEvents (p, { noteOnAt (0.0, 60, 0.9f) }, 0.6);
            check (p.getDebugSungSyllableCount() == 0
                   && p.getDebugLastSungWord() == "(waiting)"
                   && statsOf (waitBuf, 0.2, 0.55).rms < 0.01,
                   "v1.4: mid-bar start silent, no melisma");
            // Hold that note across the bar head: still silent.
            p.setTransportOverride (15.0, 3, 4, true); // bar 6 head
            auto heldBuf = renderEvents (p, {}, 0.6);
            check (statsOf (heldBuf, 0.2, 0.55).rms < 0.01
                   && p.getDebugSungSyllableCount() == 0,
                   "v1.4: note held over bar head stays silent");
            // A new note at/after the head sings line 6 head,
            // even while the silent note is still held.
            noteAt (p, 15.0, 64);
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8a"),
                   "v1.4: new note after head sings that line");
            renderEvents (p, { noteOffAt (0.0, 60) }, 0.1);
            // Seek into mid-bar behaves the same.
            noteAt (p, 19.0); // bar 7 beat 2 (seek jump)
            check (p.getDebugLastSungWord() == "(waiting)",
                   "v1.4: seek to mid-bar waits");
            noteAt (p, 21.0); // bar 8 empty line: anchor = kano yama head
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8b"),
                   "v1.4: wait ends at empty bar, previous line head");
            // Loop fold-back to mid-bar waits too.
            noteAt (p, 13.0);
            check (p.getDebugLastSungWord() == "(waiting)",
                   "v1.4: loop fold-back to mid-bar waits");
            noteAt (p, 15.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8a"),
                   "v1.4: after loop wait, next bar line sings");
        }
        {
            // Tolerance: sync capture within 0.1 beat of the
            // head sings; 0.25 beat (second 16th) waits.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            noteAt (p, 12.05);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xa6"),
                   "v1.4: start 0.05 beat past head sings");
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText (userLyrics);
            noteAt (p2, 12.25);
            check (p2.getDebugLastSungWord() == "(waiting)"
                   && p2.getDebugSungSyllableCount() == 0,
                   "v1.4: start 0.25 beat past head waits");
        }
        {
            // Trailing empty lines are carry-over bars; a
            // single trailing newline is only a terminator.
            const auto parsed1 = keisoplug::parseLyrics (kana (
                "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n"));
            const auto parsed2 = keisoplug::parseLyrics (kana (
                "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n\n\n"));
            check (parsed1.lines.size() == 1 && parsed2.lines.size() == 3,
                   "v1.4: trailing newline vs trailing empty lines");
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (kana (
                "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\n\n\n"));
            noteAt (p, 0.0); noteAt (p, 1.0); noteAt (p, 2.0);
            noteAt (p, 3.0); noteAt (p, 4.0); // leftover e o
            noteAt (p, 5.0); // extra: melisma
            noteAt (p, 6.0); // second empty bar: melisma
            check (p.getDebugLastSungWord() == kana ("\xe3\x81\x8a")
                   && ! p.getDebugBeyondLyrics(),
                   "v1.4: trailing empty bars melisma, not after yet");
            noteAt (p, 9.0); // past last line: after mode
            check (p.getDebugLastSungWord()
                       == kana ("\xe3\x83\xa9")
                   && p.getDebugBeyondLyrics(),
                   "v1.4: after mode starts past trailing empties");
        }
        {
            // Intro empty lines with notes: silent (nothing
            // sung yet), then the lyric line sings.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (userLyrics);
            p.setTransportOverride (0.0, 3, 4, true);
            auto introBuf = renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                                               noteOffAt (0.4, 60) }, 0.6);
            check (p.getDebugSungSyllableCount() == 0
                   && statsOf (introBuf, 0.2, 0.55).rms < 0.01,
                   "v1.4: intro empty line notes are silent");
            noteAt (p, 12.0);
            check (p.getDebugLastSungWord() == kana ("\xe3\x82\xa6"),
                   "v1.4: lyric line after intro empties sings");
        }
        {
            // 300 ms gap-skip must not break the line-head
            // reset: amazing (3 syl) then grace line; a long
            // gap before the bar head still starts grace.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("amazing\ngrace how");
            noteAt (p, 0.0); // a-
            renderEvents (p, {}, 0.6); // >300 ms gap
            noteAt (p, 3.0); // bar 2 head
            check (p.getDebugLastSungWord() == "grace",
                   "v1.4: gap-skip does not break line-head reset");
            // Gap-skip inside a line still skips the word rest.
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText ("amazing grace how");
            noteAt (p2, 0.0); // a-
            renderEvents (p2, {}, 0.6);
            noteAt (p2, 1.0);
            check (p2.getDebugLastSungWord() == "grace",
                   "v1.4: gap-skip still skips word rest in line");
        }
        {
            // Empty lyrics + mid-bar start: wait applies too.
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("");
            noteAt (p, 1.0); // bar 1 beat 2
            check (p.getDebugLastSungWord() == "(waiting)",
                   "v1.4: empty lyrics mid-bar start waits");
            noteAt (p, 3.0);
            check (p.getDebugLastSungWord()
                       == kana ("\xe3\x83\xa9"),
                   "v1.4: empty lyrics sing after mode next bar");
        }
    }

    // --- Preset-modified reference (processor level) ---
    {
        P p; p.prepareToPlay (SR, 512);
        const auto ref = p.getFactoryPresetReference (0);
        check (p.currentSettingsMatchReference (ref),
               "preset reference: startup matches 001");
        setParam (p, P::outputParameterID, -6.0f);
        check (p.currentSettingsMatchReference (ref),
               "preset reference: Output change does not modify");
        setParam (p, P::diphthongParameterID, 71.0f);
        check (! p.currentSettingsMatchReference (ref),
               "preset reference: Diphthong change modifies");
        setParam (p, P::diphthongParameterID, 70.0f);
        check (p.currentSettingsMatchReference (ref),
               "preset reference: returning value clears");
    }

    // --- Editor sequence tests ---
    {
        P p; p.prepareToPlay (SR, 512);
        std::unique_ptr<juce::AudioProcessorEditor> editorBase (p.createEditor());
        auto* editor = dynamic_cast<ReviChoirENAudioProcessorEditor*> (editorBase.get());
        check (editor != nullptr, "editor created");
        if (editor != nullptr)
        {
            check (editor->getWidth() == 940 && editor->getHeight() == 560,
                   "editor size 940x560 (left/right layout)");
            check (editor->getLyricsBounds().getWidth() == 438
                   && editor->getLyricsBounds().getHeight() == 288,
                   "lyrics editor 438x288");
            int presenterCalls = 0;
            std::function<void (int)> menuCallback;
            editor->setPresetMenuPresenter (
                [&] (juce::PopupMenu, std::function<void (int)> cb)
                {
                    ++presenterCalls;
                    menuCallback = std::move (cb);
                });
            const float grainBefore = getParam (p, P::grainParameterID);
            editor->openPresetMenu();
            menuCallback (0);
            editor->openPresetMenu();
            menuCallback (0);
            check (presenterCalls == 2 && editor->getPresetMenuOpenCount() == 2,
                   "editor: preset menu opens repeatedly");
            check (getParam (p, P::grainParameterID) == grainBefore,
                   "editor: dismissing the menu changes nothing");
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            editor->openPresetMenu();
            menuCallback (3); // 003 Cathedral Choir, grain 40
            p.processBlock (buf, midi);
            check (std::abs (getParam (p, P::grainParameterID) - 40.0f) < 0.01f,
                   "editor: menu selection applies 003");
            editor->refreshPresetSelectionDisplay();
            check (editor->getDisplayedPresetText() == "003: Cathedral Choir",
                   "editor: preset display shows numbered name");
            setParam (p, P::grainParameterID, 11.0f);
            editor->openPresetMenu();
            menuCallback (3);
            p.processBlock (buf, midi);
            check (std::abs (getParam (p, P::grainParameterID) - 40.0f) < 0.01f,
                   "editor: re-selecting same preset restores its values");
            editor->refreshPresetSelectionDisplay();
            setParam (p, P::outputParameterID, -6.0f);
            editor->refreshPresetSelectionDisplay();
            check (editor->getDisplayedPresetText() == "003: Cathedral Choir",
                   "editor: Output change adds no asterisk");
            setParam (p, P::grainParameterID, 41.0f);
            editor->refreshPresetSelectionDisplay();
            check (editor->getDisplayedPresetText() == "003: Cathedral Choir *",
                   "editor: parameter edit adds asterisk");
            setParam (p, P::grainParameterID, 40.0f);
            editor->refreshPresetSelectionDisplay();
            check (editor->getDisplayedPresetText() == "003: Cathedral Choir",
                   "editor: returning value clears asterisk");
            setParam (p, P::grainParameterID, 23.0f);
            p.setActiveABSlot (1);
            setParam (p, P::grainParameterID, 88.0f);
            p.setActiveABSlot (0);
            check (std::abs (getParam (p, P::grainParameterID) - 23.0f) < 0.01f,
                   "editor: A/B switch away and back keeps A's edit");
        }
    }

    // --- Lyrics save/restore through the editor (v1.2.3) ---
    // Regression: lyrics are non-parameter state, and nothing
    // told the host they had changed, so Studio One saved the
    // last captured state (the first few typed characters)
    // and later edits were lost. These tests drive the real
    // editor text field and assert (a) every edit notifies
    // the host via nonParameterStateChanged, (b) a state
    // saved right after editing - focus never leaving the
    // field - restores the exact text, newlines included.
    {
        struct DirtyListener final : juce::AudioProcessorListener
        {
            int nonParamChanges = 0;
            void audioProcessorParameterChanged (juce::AudioProcessor*,
                                                 int, float) override {}
            void audioProcessorChanged (juce::AudioProcessor*,
                                        const ChangeDetails& d) override
            {
                if (d.nonParameterStateChanged)
                    ++nonParamChanges;
            }
        };
        P p; p.prepareToPlay (SR, 512);
        DirtyListener listener;
        p.addListener (&listener);
        // createEditorIfNeeded registers the active editor,
        // like a host does, so the pre-save flush can find it.
        std::unique_ptr<juce::AudioProcessorEditor> editorBase (p.createEditorIfNeeded());
        auto* editor = dynamic_cast<ReviChoirENAudioProcessorEditor*> (editorBase.get());
        juce::TextEditor* lyricsEd = nullptr;
        juce::TextEditor* startBarEd = nullptr;
        if (editor != nullptr)
            for (auto* child : editor->getChildren())
                if (auto* te = dynamic_cast<juce::TextEditor*> (child))
                    (te->getHeight() == 288 ? lyricsEd : startBarEd) = te;
        check (editor != nullptr && lyricsEd != nullptr && startBarEd != nullptr,
               "save: editor with lyrics + start bar fields");
        if (editor != nullptr && lyricsEd != nullptr && startBarEd != nullptr)
        {
            // Type like the user: blank lines, then kana, then
            // more lines - several separate edits, no focus loss.
            const auto usagi = juce::String::fromUTF8 (
                "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae"); // katakana 3 chars
            const auto line2 = juce::String::fromUTF8 (
                "\xe3\x82\xaa\xe3\x82\xa4\xe3\x82\xb7"); // next line
            lyricsEd->setText ("\n\n\n\n\n", true);
            lyricsEd->moveCaretToEnd();
            lyricsEd->insertTextAtCaret (usagi);
            lyricsEd->insertTextAtCaret ("\n");
            lyricsEd->insertTextAtCaret (line2 + "\n");
            lyricsEd->insertTextAtCaret ("grace how");
            // TextEditor::onTextChange is delivered as an
            // async command message; run the dispatch loop
            // like a DAW message thread would. (The pre-save
            // flush below covers a save that lands first.)
            juce::MessageManager::callAsync (
                [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
            juce::MessageManager::getInstance()->runDispatchLoop();
            const auto typed = lyricsEd->getText();
            check (p.getLyricsText() == typed,
                   "save: every editor edit reaches the processor");
            check (listener.nonParamChanges >= 1,
                   "save: edits notify host (nonParameterStateChanged)");
            // Save WITHOUT leaving the field, restore elsewhere.
            juce::MemoryBlock state;
            p.getStateInformation (state);
            P p2; p2.prepareToPlay (SR, 512);
            DirtyListener listener2;
            p2.addListener (&listener2);
            p2.setStateInformation (state.getData(), (int) state.getSize());
            check (p2.getLyricsText() == typed,
                   "save: restored text identical incl. blank lines");
            check (listener2.nonParamChanges == 0,
                   "save: restoring state does not mark host dirty");
            // An edit whose notification was dropped (direct
            // setText without notification) is still captured
            // by the pre-save flush.
            lyricsEd->setText (typed + "\nextra |", false);
            juce::MemoryBlock state2;
            p.getStateInformation (state2);
            P p3; p3.prepareToPlay (SR, 512);
            p3.setStateInformation (state2.getData(), (int) state2.getSize());
            check (p3.getLyricsText() == typed + "\nextra |",
                   "save: pre-save flush captures unnotified edit");
            // Start bar: edit, notify, save, restore.
            const int before = listener.nonParamChanges;
            startBarEd->setText ("5", true);
            editor->flushLyricsToProcessor(); // focus-loss path
            check (p.getLyricsStartBar() == 5
                   && listener.nonParamChanges > before,
                   "save: start bar edit notifies host");
            juce::MemoryBlock state3;
            p.getStateInformation (state3);
            P p4; p4.prepareToPlay (SR, 512);
            p4.setStateInformation (state3.getData(), (int) state3.getSize());
            check (p4.getLyricsStartBar() == 5
                   && p4.getLyricsText() == typed + "\nextra |",
                   "save: start bar + text restore together");
            // After-lyrics mode (v1.3.0): choose Do re mi in
            // the editor combo, host notified, save without
            // leaving the field, restore exactly. A state
            // without the entry (pre-v1.3.0) reads as the
            // default La la la.
            juce::ComboBox* afterBox = nullptr;
            for (auto* child : editor->getChildren())
                if (auto* cb = dynamic_cast<juce::ComboBox*> (child))
                    if (cb->getNumItems() > 0
                        && cb->getItemText (0) == "Loop")
                        afterBox = cb;
            check (afterBox != nullptr
                   && editor->getAfterLyricsModeFromUi()
                          == keisoplug::AfterLyricsMode::LaLaLa,
                   "save: after-lyrics combo defaults to La la la");
            if (afterBox != nullptr)
            {
                const int beforeMode = listener.nonParamChanges;
                afterBox->setSelectedId (4, juce::sendNotificationSync);
                // ComboBox onChange is delivered through the
                // DAW message loop, which this headless test
                // cannot pump (modal loops are disabled);
                // invoke the same editor path onChange calls.
                // The pre-save flush also covers a save made
                // before delivery.
                editor->setAfterLyricsModeFromUi (
                    editor->getAfterLyricsModeFromUi());
                check (p.getAfterLyricsMode()
                           == keisoplug::AfterLyricsMode::DoReMi
                       && listener.nonParamChanges > beforeMode,
                       "save: after-lyrics change notifies host");
                juce::MemoryBlock modeState;
                p.getStateInformation (modeState);
                P pMode; pMode.prepareToPlay (SR, 512);
                pMode.setStateInformation (modeState.getData(),
                                           (int) modeState.getSize());
                check (pMode.getAfterLyricsMode()
                           == keisoplug::AfterLyricsMode::DoReMi
                       && pMode.getLyricsText() == typed + "\nextra |",
                       "save: after-lyrics mode restores with text");
                auto modeXml = P::getXmlFromBinary (
                    modeState.getData(), (int) modeState.getSize());
                bool oldOk = false;
                if (modeXml != nullptr)
                {
                    auto tree = juce::ValueTree::fromXml (*modeXml);
                    auto lyricsTree = tree.getChildWithName ("LyricsState");
                    lyricsTree.removeProperty ("afterLyrics", nullptr);
                    std::unique_ptr<juce::XmlElement> oldXml (
                        tree.createXml());
                    juce::MemoryBlock oldState;
                    P::copyXmlToBinary (*oldXml, oldState);
                    P pOld; pOld.prepareToPlay (SR, 512);
                    pOld.setAfterLyricsMode (
                        keisoplug::AfterLyricsMode::Silence);
                    pOld.setStateInformation (oldState.getData(),
                                              (int) oldState.getSize());
                    oldOk = pOld.getAfterLyricsMode()
                        == keisoplug::AfterLyricsMode::LaLaLa;
                }
                check (oldOk,
                       "save: pre-v1.3.0 state reads after-lyrics default");
            }
            // Long mixed text, exact round-trip (no newline
            // growth or loss).
            juce::String longText;
            for (int i = 0; i < 40; ++i)
                longText += usagi + " grace |\n\n";
            lyricsEd->setText (longText, true);
            editor->flushLyricsToProcessor();
            juce::MemoryBlock state4;
            p.getStateInformation (state4);
            P p5; p5.prepareToPlay (SR, 512);
            p5.setStateInformation (state4.getData(), (int) state4.getSize());
            check (p5.getLyricsText() == longText,
                   "save: long kana/English text exact round-trip");
        }
        p.removeListener (&listener);
    }

    // --- Multi-round save/restore (v1.3.0 regression) ---
    // The real cause of lyrics reverting after reopening a
    // song: setStateInformation handed the whole tree -
    // LyricsState/ABState children included - to
    // apvts.replaceState(), so the next copyState() carried
    // the restored old children plus fresh ones, and
    // getChildWithName() read the oldest. Each round below
    // edits, saves and restores into a fresh instance; any
    // duplication makes a later round read stale lyrics.
    {
        using keisoplug::AfterLyricsMode;
        struct Round { const char* text; int bar; AfterLyricsMode mode; };
        const Round rounds[] = {
            { "grace how", 1, AfterLyricsMode::LaLaLa },
            { "sweet the\nsound that", 3, AfterLyricsMode::Silence },
            { "saved a | wretch like |", 5, AfterLyricsMode::DoReMi },
            { "me I once was", 2, AfterLyricsMode::Loop },
        };
        juce::MemoryBlock state;
        bool roundsOk = true;
        for (const auto& r : rounds)
        {
            P p; p.prepareToPlay (SR, 512);
            if (state.getSize() > 0)
                p.setStateInformation (state.getData(),
                                       (int) state.getSize());
            p.setLyricsText (r.text);
            p.setLyricsStartBar (r.bar);
            p.setAfterLyricsMode (r.mode);
            state.reset();
            p.getStateInformation (state);
            P check; check.prepareToPlay (SR, 512);
            check.setStateInformation (state.getData(),
                                       (int) state.getSize());
            roundsOk = roundsOk
                && check.getLyricsText() == r.text
                && check.getLyricsStartBar() == r.bar
                && check.getAfterLyricsMode() == r.mode;
            // Exactly one LyricsState / ABState child per save.
            auto xml = P::getXmlFromBinary (state.getData(),
                                            (int) state.getSize());
            int lyricsChildren = 0, abChildren = 0;
            if (xml != nullptr)
                for (auto* child : xml->getChildIterator())
                {
                    if (child->hasTagName ("LyricsState")) ++lyricsChildren;
                    if (child->hasTagName ("ABState")) ++abChildren;
                }
            roundsOk = roundsOk && lyricsChildren == 1 && abChildren == 1;
        }
        check (roundsOk,
               "save: multi-round edit/save/restore keeps latest, no dup children");
        // A state already containing duplicates (saved by an
        // older version) recovers the newest (last) child.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("grace how");
            juce::MemoryBlock dupState;
            p.getStateInformation (dupState);
            auto xml = P::getXmlFromBinary (dupState.getData(),
                                            (int) dupState.getSize());
            bool dupOk = false;
            if (xml != nullptr)
            {
                auto tree = juce::ValueTree::fromXml (*xml);
                juce::ValueTree newer ("LyricsState");
                newer.setProperty ("text", "sweet the", nullptr);
                newer.setProperty ("startBar", 7, nullptr);
                newer.setProperty ("afterLyrics",
                                   (int) AfterLyricsMode::Silence,
                                   nullptr);
                tree.addChild (newer, -1, nullptr);
                juce::ValueTree newerAb ("ABState");
                newerAb.setProperty ("activeSlot", 1, nullptr);
                newerAb.setProperty ("slotA", "", nullptr);
                newerAb.setProperty ("slotB", "", nullptr);
                tree.addChild (newerAb, -1, nullptr);
                std::unique_ptr<juce::XmlElement> dupXml (tree.createXml());
                juce::MemoryBlock dupBlock;
                P::copyXmlToBinary (*dupXml, dupBlock);
                P p2; p2.prepareToPlay (SR, 512);
                p2.setStateInformation (dupBlock.getData(),
                                        (int) dupBlock.getSize());
                dupOk = p2.getLyricsText() == "sweet the"
                    && p2.getActiveABSlot() == 1
                    && p2.getLyricsStartBar() == 7
                    && p2.getAfterLyricsMode() == AfterLyricsMode::Silence;
                // And the next save from there is clean again.
                juce::MemoryBlock cleanState;
                p2.getStateInformation (cleanState);
                P p3; p3.prepareToPlay (SR, 512);
                p3.setStateInformation (cleanState.getData(),
                                        (int) cleanState.getSize());
                dupOk = dupOk && p3.getLyricsText() == "sweet the";
            }
            check (dupOk,
                   "save: duplicated LyricsState recovers newest child");
        }
        // Editor open while state is restored: focus loss /
        // pre-save flush must not resurrect the stale editor
        // text over the restored lyrics.
        {
            P source; source.prepareToPlay (SR, 512);
            source.setLyricsText ("sweet the\nsound that");
            source.setLyricsStartBar (4);
            source.setAfterLyricsMode (AfterLyricsMode::DoReMi);
            juce::MemoryBlock restored;
            source.getStateInformation (restored);

            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("grace how");
            std::unique_ptr<juce::AudioProcessorEditor> editorBase (
                p.createEditorIfNeeded());
            auto* editor = dynamic_cast<
                ReviChoirENAudioProcessorEditor*> (editorBase.get());
            check (editor != nullptr, "save: editor for restore-overwrite test");
            if (editor != nullptr)
            {
                p.setStateInformation (restored.getData(),
                                       (int) restored.getSize());
                editor->flushLyricsToProcessor(); // focus-loss path
                check (p.getLyricsText() == "sweet the\nsound that"
                       && p.getLyricsStartBar() == 4
                       && p.getAfterLyricsMode() == AfterLyricsMode::DoReMi,
                       "save: flush after restore keeps restored lyrics");
                juce::MemoryBlock saved;
                p.getStateInformation (saved); // pre-save flush inside
                P p2; p2.prepareToPlay (SR, 512);
                p2.setStateInformation (saved.getData(),
                                        (int) saved.getSize());
                check (p2.getLyricsText() == "sweet the\nsound that"
                       && p2.getLyricsStartBar() == 4
                       && p2.getAfterLyricsMode() == AfterLyricsMode::DoReMi,
                       "save: editor-open restore then save round-trips");
                // Editing after the restore still wins.
                juce::TextEditor* lyricsEd = nullptr;
                for (auto* child : editor->getChildren())
                    if (auto* te = dynamic_cast<juce::TextEditor*> (child))
                        if (te->getHeight() == 288)
                            lyricsEd = te;
                if (lyricsEd != nullptr)
                {
                    lyricsEd->setText ("blind but\nnow I see", false);
                    juce::MemoryBlock edited;
                    p.getStateInformation (edited);
                    P p3; p3.prepareToPlay (SR, 512);
                    p3.setStateInformation (edited.getData(),
                                            (int) edited.getSize());
                    check (p3.getLyricsText() == "blind but\nnow I see",
                           "save: edit after restore is saved");
                }
            }
        }
    }

    // --- Lyrics text file Save / Reload / Open (v1.3.0) ---
    {
        P p; p.prepareToPlay (SR, 512);
        const auto kana = juce::String::fromUTF8 (
            "\xe3\x82\xa6\xe3\x82\xb5\xe3\x82\xae\n\n"
            "\xe3\x82\xaa\xe3\x82\xa4\xe3\x82\xb7");
        p.setLyricsText (kana);
        std::unique_ptr<juce::AudioProcessorEditor> editorBase (
            p.createEditorIfNeeded());
        auto* editor = dynamic_cast<
            ReviChoirENAudioProcessorEditor*> (editorBase.get());
        const auto file = juce::File::getSpecialLocation (
                              juce::File::tempDirectory)
                              .getChildFile ("revichoir-en-test-lyrics.txt");
        file.deleteFile();
        check (editor != nullptr && ! editor->reloadLyricsFromFile(),
               "file: reload with no path does nothing");
        bool saveOk = editor != nullptr
            && editor->saveLyricsToFile (file);
        check (saveOk
               && file.loadFileAsString() == kana + "\n"
               && p.getLyricsFilePath() == file.getFullPathName()
               && editor->getLyricsFileDisplayText().contains ("Saved:"),
               "file: save writes kana + blank line, path remembered");
        // External edit with CRLF + trailing newline, Reload.
        file.replaceWithText ("grace how |\r\nsweet the |\r\n",
                              false, false, nullptr);
        check (editor != nullptr && editor->reloadLyricsFromFile()
               && p.getLyricsText() == "grace how |\nsweet the |",
               "file: reload normalises CRLF, drops terminator newline");
        // Trailing empty line round-trips stably.
        p.setLyricsText ("grace\n");
        // Editor still shows the reloaded text; save uses the
        // editor, so set it through a load first.
        file.replaceWithText ("grace\n\n", false, false, nullptr);
        const bool loadTrail = editor != nullptr
            && editor->loadLyricsFromFile (file);
        const auto afterLoad = file.loadFileAsString();
        const bool saveTrail = editor != nullptr
            && editor->saveLyricsToFile (file);
        check (loadTrail && p.getLyricsText() == "grace\n"
               && saveTrail && file.loadFileAsString() == afterLoad,
               "file: trailing empty line round-trip stable");
        // Missing file / unwritable target fail visibly and
        // leave lyrics and path untouched.
        const auto missing = file.getSiblingFile (
            "revichoir-en-test-missing.txt");
        missing.deleteFile();
        check (editor != nullptr && ! editor->loadLyricsFromFile (missing)
               && p.getLyricsText() == "grace\n"
               && editor->getLyricsFileDisplayText()
                      .contains ("Load failed"),
               "file: missing file load fails visibly, lyrics kept");
        const auto dirAsFile = juce::File::getSpecialLocation (
            juce::File::tempDirectory);
        check (editor != nullptr && ! editor->saveLyricsToFile (dirAsFile)
               && editor->getLyricsFileDisplayText()
                      .contains ("Save failed")
               && p.getLyricsFilePath() == file.getFullPathName(),
               "file: unwritable save fails visibly, path kept");
        // Path survives state save/restore; old state without
        // the entry reads as no path.
        juce::MemoryBlock state;
        p.getStateInformation (state);
        P p2; p2.prepareToPlay (SR, 512);
        p2.setStateInformation (state.getData(), (int) state.getSize());
        check (p2.getLyricsFilePath() == file.getFullPathName(),
               "file: path state save/restore round-trip");
        auto xml = P::getXmlFromBinary (state.getData(),
                                        (int) state.getSize());
        bool oldOk = false;
        if (xml != nullptr)
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            tree.getChildWithName ("LyricsState")
                .removeProperty ("lyricsFile", nullptr);
            std::unique_ptr<juce::XmlElement> oldXml (tree.createXml());
            juce::MemoryBlock oldState;
            P::copyXmlToBinary (*oldXml, oldState);
            P p3; p3.prepareToPlay (SR, 512);
            p3.setLyricsFilePath ("/tmp/somewhere.txt");
            p3.setStateInformation (oldState.getData(),
                                    (int) oldState.getSize());
            oldOk = p3.getLyricsFilePath().isEmpty();
        }
        check (oldOk, "file: old state without path reads as no path");
        file.deleteFile();
    }

    // --- Voice accumulation regression (v1.7.1): contiguous
    // single melody with coda words (note-off = next note-on,
    // as in a DAW piano roll) leaked one sustaining voice per
    // queued short note, because articulateSyllable only
    // released all voices when the held list was non-empty.
    // Voices piled up to the 16 cap and RMS roughly doubled
    // over one song (user report + provided MIDI, 2027-01-01).
    {
        P p;
        p.setPlayConfigDetails (2, 2, SR, 512);
        p.prepareToPlay (SR, 512);
        juce::String lyrics;
        for (int i = 0; i < 20; ++i)
            lyrics += "jingle bells jingle bells\n"
                      "jingle all the way\n"
                      "oh what fun it is to ride\n"
                      "in a one horse o-pen sleigh\n";
        p.setLyricsText (lyrics);
        const int scale[] = { 64, 64, 64, 64, 64, 64, 64, 67,
                              60, 62, 64, 65, 65, 65, 65, 64 };
        std::vector<Ev> ev;
        double t = 0.1;
        for (int i = 0; i < 128; ++i)
        {
            const double len = (i % 4 == 3) ? 0.50 : 0.25;
            ev.push_back (noteOnAt (t, scale[i % 16]));
            ev.push_back (noteOffAt (t + len, scale[i % 16]));
            t += len;
        }
        const double totalSec = t + 2.5;
        std::stable_sort (ev.begin(), ev.end(),
                          [] (const Ev& a, const Ev& b)
                          { return a.sample < b.sample; });
        const int total = (int) (totalSec * SR);
        juce::AudioBuffer<float> buf (2, 512);
        size_t ei = 0;
        int maxVoices = 0;
        double maxEnvSum = 0.0;
        double firstSq = 0, lastSq = 0;
        long long firstCnt = 0, lastCnt = 0;
        for (int pos = 0; pos < total; pos += 512)
        {
            const int n = juce::jmin (512, total - pos);
            buf.clear();
            juce::MidiBuffer midi;
            while (ei < ev.size() && ev[ei].sample < pos + n)
            {
                midi.addEvent (ev[ei].msg,
                               juce::jlimit (0, n - 1, ev[ei].sample - pos));
                ++ei;
            }
            p.setTransportOverride ((pos / SR - 0.1) / 0.5, 4, 4, true, 120.0);
            juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
            p.processBlock (view, midi);
            maxVoices = std::max (maxVoices, p.getDebugActiveVoiceCount());
            maxEnvSum = std::max (maxEnvSum,
                                  (double) p.getDebugActiveVoiceEnvSum());
            const double sec = pos / SR;
            for (int s = 0; s < n; ++s)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float v = view.getSample (ch, s);
                    if (sec > 1.0 && sec < 5.0)
                    { firstSq += (double) v * v; ++firstCnt; }
                    if (sec > totalSec - 6.5 && sec < totalSec - 2.5)
                    { lastSq += (double) v * v; ++lastCnt; }
                }
        }
        const double firstRms = firstCnt ? std::sqrt (firstSq / (double) firstCnt) : 0;
        const double lastRms = lastCnt ? std::sqrt (lastSq / (double) lastCnt) : 0;
        std::printf ("voice accumulation: maxVoices=%d maxEnvSum=%.2f "
                     "firstRms=%.3f lastRms=%.3f endVoices=%d endHeld=%d\n",
                     maxVoices, maxEnvSum, firstRms, lastRms,
                     p.getDebugActiveVoiceCount(),
                     p.getDebugHeldVoiceCount());
        check (maxVoices <= 5,
               "voices do not accumulate over a long single melody");
        check (maxEnvSum < 2.5,
               "voice envelope sum stays bounded (no leaked voices)");
        check (lastRms < firstRms * 1.6,
               "RMS does not grow over a long single melody");
        check (p.getDebugActiveVoiceCount() == 0
               && p.getDebugHeldVoiceCount() == 0,
               "all voices released after the last note-off + tail");
    }

    // --- Portamento + mono (v1.8.0) ---
    {
        using keisoplug::PluginDSP;
        const float t127 = PluginDSP::portamentoTimeMs (1.0f);
        const float t64 = PluginDSP::portamentoTimeMs (64.0f / 127.0f);
        const float t1 = PluginDSP::portamentoTimeMs (1.0f / 127.0f);
        std::printf ("porta curve: vel127 %.0f ms, vel64 %.0f ms, "
                     "vel1 %.0f ms\n", t127, t64, t1);
        check (std::abs (t127 - 30.0f) < 1.0f
               && std::abs (t64 - 120.0f) < 2.0f
               && std::abs (t1 - 300.0f) < 1.0f,
               "portamento curve 30/120/300 ms at vel 127/64/1");

        auto makePortaDsp = [] (bool porta, bool mono)
        {
            auto dsp = makeDsp (0);
            keisoplug::ChoirParams cp;
            cp.voices = 3; // ensemble slides together
            cp.detuneCents = 8.0f;
            cp.widthPct = 50.0f;
            cp.breathPct = 0.0f;
            cp.vibratoDepthCents = 0.0f;
            cp.portamento = porta;
            cp.mono = mono;
            dsp->setParams (cp);
            return dsp;
        };
        auto stepSec = [] (PluginDSP& dsp, double sec,
                           juce::AudioBuffer<float>* rec = nullptr)
        {
            const int n = (int) (sec * SR);
            if (rec != nullptr) { rec->setSize (2, n); rec->clear(); }
            for (int i = 0; i < n; ++i)
            {
                float l, r;
                dsp.processSampleStereo (l, r);
                if (rec != nullptr)
                { rec->setSample (0, i, l); rec->setSample (1, i, r); }
            }
        };
        // Pitch trajectory of an overlapping syllable.
        auto arrivalMs = [&] (float vel, bool porta)
        {
            auto dsp = makePortaDsp (porta, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.4);
            dsp->noteOnSyllable (67, vel, syl ({ cL }, vAH, {}));
            const float thresh = 60.0f + 0.95f * 7.0f;
            for (int ms = 0; ms < 800; ++ms)
            {
                if (dsp->getHeldVoiceNoteFloat() >= thresh)
                    return (double) ms;
                stepSec (*dsp, 0.001);
            }
            return 9999.0;
        };
        const double arrFast = arrivalMs (1.0f, true);
        const double arrMid = arrivalMs (64.0f / 127.0f, true);
        const double arrSlow = arrivalMs (1.0f / 127.0f, true);
        std::printf ("porta arrival 95%%: vel127 %.0f ms, vel64 %.0f ms, "
                     "vel1 %.0f ms\n", arrFast, arrMid, arrSlow);
        check (arrFast > 15 && arrFast < 60
               && arrMid > 80 && arrMid < 180
               && arrSlow > 220 && arrSlow < 420
               && arrFast < arrMid && arrMid < arrSlow,
               "portamento arrival follows new-note velocity");
        check (arrivalMs (1.0f, false) <= 1.0,
               "portamento off: held pitch jumps (crossfade as before)");

        // Non-overlapping transition never slides.
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.4);
            dsp->noteOff (60);
            stepSec (*dsp, 0.4);
            dsp->noteOnSyllable (67, 1.0f / 127.0f, syl ({ cL }, vAH, {}));
            check (std::abs (dsp->getHeldVoiceNoteFloat() - 67.0f) < 0.01f,
                   "portamento on: non-overlapping note does not slide");
        }
        // Same pitch overlap: no slide, pitch stays.
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.4);
            dsp->noteOnSyllable (60, 1.0f / 127.0f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.05);
            check (std::abs (dsp->getHeldVoiceNoteFloat() - 60.0f) < 0.01f,
                   "portamento on: same-pitch overlap stays put");
        }
        // Coda syllable overlapped: queued articulation
        // still slides after the compressed coda.
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cG }, vAE, { cS }));
            stepSec (*dsp, 0.5);
            dsp->noteOnSyllable (67, 1.0f / 127.0f, syl ({ cL }, vAH, {}));
            bool sawIntermediate = false;
            for (int ms = 0; ms < 700; ++ms)
            {
                const float nf = dsp->getHeldVoiceNoteFloat();
                if (nf > 60.5f && nf < 66.5f) sawIntermediate = true;
                stepSec (*dsp, 0.001);
            }
            check (sawIntermediate
                   && dsp->getHeldVoiceNoteFloat() > 66.9f,
                   "portamento slides after a compressed coda too");
        }
        // Velocity sets slide time only, not volume.
        auto legatoRms = [&] (float vel)
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.4);
            dsp->noteOnSyllable (67, vel, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.6); // slide + old voice settled
            juce::AudioBuffer<float> rec;
            stepSec (*dsp, 0.4, &rec);
            return statsOf (rec).rms;
        };
        const double rmsFast = legatoRms (1.0f);
        const double rmsSlow = legatoRms (1.0f / 127.0f);
        std::printf ("legato volume: vel127 rms %.4f, vel1 rms %.4f\n",
                     rmsFast, rmsSlow);
        check (rmsFast > 0.01 && rmsSlow / rmsFast > 0.8
               && rmsSlow / rmsFast < 1.25,
               "portamento legato: velocity does not change volume");
        // Non-legato notes keep Vel Sens.
        auto freshRms = [&] (float vel)
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (67, vel, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.3);
            juce::AudioBuffer<float> rec;
            stepSec (*dsp, 0.4, &rec);
            return statsOf (rec).rms;
        };
        check (freshRms (1.0f) > freshRms (1.0f / 127.0f) * 1.5,
               "non-legato note keeps velocity volume (Vel Sens)");

        // Chord: poly keeps both pitches with portamento on;
        // mono keeps one (last note wins).
        {
            auto dsp = makePortaDsp (true, false);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.3);
            dsp->joinNote (64, 0.85f);
            check (dsp->getHeldCount() == 2
                   && dsp->getHeldVoiceCount() == 2,
                   "portamento on, mono off: chord still polyphonic");
        }
        {
            auto dsp = makePortaDsp (true, true);
            dsp->noteOnSyllable (60, 0.9f, syl ({ cL }, vAH, {}));
            stepSec (*dsp, 0.3);
            dsp->joinNote (64, 0.9f);
            dsp->joinNote (67, 0.9f);
            stepSec (*dsp, 0.5);
            check (dsp->getHeldCount() == 1
                   && dsp->getHeldVoiceCount() == 1
                   && dsp->getHeldVoiceNoteFloat() > 66.9f,
                   "mono: chord-window joins keep one pitch, last wins");
        }
        // Mono processor level: chord window advances the
        // syllable once; legato notes advance per note.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("la la la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            renderEvents (p, { noteOnAt (0.10, 60), noteOnAt (0.11, 64),
                               noteOnAt (0.12, 67), noteOffAt (0.90, 60),
                               noteOffAt (0.90, 64), noteOffAt (0.90, 67) },
                          1.5);
            check (p.getDebugSungSyllableCount() == 1,
                   "mono: chord window advances syllable once");
        }
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("la la la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            renderEvents (p, { noteOnAt (0.10, 60), noteOnAt (0.60, 64),
                               noteOnAt (1.10, 67), noteOffAt (1.20, 60),
                               noteOffAt (1.30, 64), noteOffAt (1.80, 67) },
                          3.2);
            std::printf ("mono legato: sung %d voices %d held %d\n",
                         p.getDebugSungSyllableCount(),
                         p.getDebugActiveVoiceCount(),
                         p.getDebugHeldVoiceCount());
            check (p.getDebugSungSyllableCount() == 3
                   && p.getDebugActiveVoiceCount() == 0,
                   "mono legato: syllable advances per note, voices end");
        }
        // Mono note-off return: pitch returns to the still
        // held earlier note, no extra syllable.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("la la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            renderEvents (p, { noteOnAt (0.10, 60), noteOnAt (0.60, 67),
                               noteOffAt (1.10, 67) }, 1.7);
            const float nf = p.getDebugHeldVoiceNoteFloat();
            std::printf ("mono return: pitch %.2f sung %d\n", nf,
                         p.getDebugSungSyllableCount());
            check (std::abs (nf - 60.0f) < 0.2f
                   && p.getDebugSungSyllableCount() == 2,
                   "mono: releasing top note returns to held note");
            renderEvents (p, { noteOffAt (0.10, 60) }, 1.2);
            check (p.getDebugActiveVoiceCount() == 0,
                   "mono: final release ends all voices");
        }
        // Releasing a non-current stack note keeps pitch.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("la la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            renderEvents (p, { noteOnAt (0.10, 60), noteOnAt (0.60, 67),
                               noteOffAt (1.10, 60) }, 1.7);
            check (std::abs (p.getDebugHeldVoiceNoteFloat() - 67.0f) < 0.2f,
                   "mono: releasing stack note keeps current pitch");
        }
        // Kana / hyphen / after-lyrics smoke with both on.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("gra-ce la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            auto buf = renderEvents (
                p, { noteOnAt (0.10, 60), noteOnAt (0.60, 64),
                     noteOnAt (1.10, 67), noteOffAt (1.20, 60),
                     noteOffAt (1.30, 64), noteOffAt (1.80, 67) }, 2.4);
            check (p.getDebugSungSyllableCount() == 3
                   && statsOf (buf).finite,
                   "mono+porta: hyphen fragments still sing");
        }
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText (juce::String::fromUTF8 (
                "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f"));
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            auto buf = renderEvents (
                p, { noteOnAt (0.10, 60), noteOnAt (0.60, 62),
                     noteOnAt (1.10, 64), noteOffAt (1.20, 60),
                     noteOffAt (1.30, 62), noteOffAt (1.80, 64) }, 2.4);
            check (p.getDebugSungSyllableCount() == 3
                   && statsOf (buf).finite,
                   "mono+porta: kana still sings");
        }
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("la");
            setParam (p, P::monoParameterID, 1.0f);
            setParam (p, P::portamentoParameterID, 1.0f);
            auto buf = renderEvents (
                p, { noteOnAt (0.10, 60), noteOnAt (0.60, 64),
                     noteOnAt (1.10, 67), noteOffAt (1.20, 60),
                     noteOffAt (1.30, 64), noteOffAt (1.80, 67) }, 2.4);
            check (p.getDebugSungSyllableCount() >= 3
                   && statsOf (buf).finite,
                   "mono+porta: after-lyrics still sings");
        }
        // Defaults on (v1.10.0); old state without the
        // entries restores them on (the new default).
        {
            P p; p.prepareToPlay (SR, 512);
            check (getParam (p, P::portamentoParameterID) == 1.0f
                   && getParam (p, P::monoParameterID) == 1.0f,
                   "portamento/mono default on (v1.10.0)");
            setParam (p, P::portamentoParameterID, 1.0f);
            setParam (p, P::monoParameterID, 1.0f);
            juce::MemoryBlock block;
            p.getStateInformation (block);
            auto xml = juce::AudioProcessor::getXmlFromBinary (
                block.getData(), (int) block.getSize());
            bool removed = false;
            if (xml != nullptr)
                for (int i = xml->getNumChildElements() - 1; i >= 0; --i)
                {
                    auto* child = xml->getChildElement (i);
                    const auto id = child->getStringAttribute ("id");
                    if (id == P::portamentoParameterID
                        || id == P::monoParameterID)
                    { xml->removeChildElement (child, true); removed = true; }
                }
            juce::MemoryBlock oldBlock;
            if (xml != nullptr)
                juce::AudioProcessor::copyXmlToBinary (*xml, oldBlock);
            P q; q.prepareToPlay (SR, 512);
            q.setStateInformation (oldBlock.getData(),
                                   (int) oldBlock.getSize());
            check (removed
                   && getParam (q, P::portamentoParameterID) == 1.0f
                   && getParam (q, P::monoParameterID) == 1.0f,
                   "pre-v1.8 state restores portamento/mono on (new default)");
        }
    }


    // --- Auto Split (v1.9.0) ---
    {
        using keisoplug::Cons;
        auto count = [] (const char* text, bool autoSplit)
        {
            auto parsed = keisoplug::parseLyrics (text, autoSplit);
            int n = 0;
            for (const auto& l : parsed.lines)
                n += (int) l.syllables.size();
            return n;
        };
        // Targets: stop/affricate or cluster coda, +1 note.
        const char* targets[] = { "sweet", "that", "but", "like",
            "sound", "found", "blind", "lost", "once", "saved",
            "wretch", "find" };
        bool targetsOk = true;
        for (auto* w : targets)
        {
            const int off = count (w, false), on = count (w, true);
            std::printf ("INFO auto-split target %s off %d on %d\n",
                         w, off, on);
            if (on != off + 1) targetsOk = false;
        }
        check (targetsOk, "auto-split: stop/cluster words gain one note");
        // Non-targets unchanged.
        check (count ("amazing", true) == 3 && count ("grace", true) == 1
               && count ("was", true) == 1 && count ("am", true) == 1
               && count ("how", true) == 1 && count ("the", true) == 1
               && count ("me", true) == 1 && count ("now", true) == 1
               && count ("see", true) == 1,
               "auto-split: stretchable codas unchanged (amazing=3)");
        // OFF identical to plain parse for a mixed line.
        check (count ("how sweet the sound that saved", false) == 6
               && count ("how sweet the sound that saved", true) == 10,
               "auto-split: off counts unchanged, on adds fragments");
        // Fragment shape + display spelling.
        {
            auto parsed = keisoplug::parseLyrics ("sweet sound like wretch",
                                                  true);
            const auto& sy = parsed.lines[0].syllables;
            bool ok = sy.size() == 8
                && sy[0].word == "swee" && sy[1].word == "t"
                && sy[0].codaCount == 0 && ! sy[0].shortVowel
                && sy[1].onsetCount == 1 && sy[1].onset[0] == Cons::T
                && sy[1].shortVowel
                && sy[0].wordIndex == sy[1].wordIndex
                && sy[2].word == "sou" && sy[3].word == "nd"
                && sy[3].onsetCount == 2
                && sy[4].word == "li" && sy[5].word == "ke"
                && sy[6].word == "wre" && sy[7].word == "tch"
                && sy[7].onset[0] == Cons::CH;
            check (ok, "auto-split: fragment shape and display (swee/t)");
        }
        // Hyphen priority: no double split; kana / unknown
        // unchanged.
        check (count ("swee-t", true) == 2 && count ("gra-ce", true) == 2
               && count ("a-ma-zi-ng", true) == 4,
               "auto-split: hyphen words not double-split");
        {
            const auto kana = juce::String::fromUTF8 (
                "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f");
            check (keisoplug::parseLyrics (kana, true)
                       .lines[0].syllables.size() == 3
                   && count ("zxqw", true) == 1,
                   "auto-split: kana and unknown words unchanged");
        }
        // Multi-syllable: only the word-final syllable is
        // split (beautiful: final l is stretchable anyway;
        // "update" internal cluster stays, final t splits).
        std::printf ("INFO auto-split beautiful off %d on %d, "
                     "update off %d on %d\n",
                     count ("beautiful", false), count ("beautiful", true),
                     count ("update", false), count ("update", true));
        check (count ("beautiful", true) == count ("beautiful", false)
               && count ("update", true) == count ("update", false) + 1,
               "auto-split: word-final syllable only");
        // Processor level: ON sings fragments in order,
        // display shows the fragment; gap skip word-unit.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("sweet the");
            setParam (p, P::autoSplitParameterID, 1.0f);
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.35, 60) }, 0.45);
            check (p.getDebugLastSungWord() == "swee",
                   "auto-split: vowel fragment sings first");
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.35, 60) }, 0.45);
            check (p.getDebugLastSungWord() == "t"
                   && p.getCurrentLyricDisplay().contains ("t  ("),
                   "auto-split: coda fragment sings, display shows it");
            // >300 ms gap after "swee" skips "t" to "the".
            P p2; p2.prepareToPlay (SR, 512);
            p2.setLyricsText ("sweet the");
            setParam (p2, P::autoSplitParameterID, 1.0f);
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f),
                                noteOffAt (0.3, 60) }, 0.8);
            renderEvents (p2, { noteOnAt (0.0, 60, 0.9f) }, 0.4);
            check (p2.getDebugLastSungWord() == "the",
                   "auto-split: gap skip stays word-unit");
        }
        // Carry-over + after-lyrics with ON: line 1 spills
        // into the empty line, then after-lyrics sings.
        {
            P p; p.prepareToPlay (SR, 512);
            p.setLyricsText ("sweet sound\n\n");
            setParam (p, P::autoSplitParameterID, 1.0f);
            const char* expected[] = { "swee", "t", "sou", "nd" };
            bool ok = true;
            for (int i = 0; i < 4; ++i)
            {
                renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                                   noteOffAt (0.3, 60) }, 0.4);
                if (p.getDebugLastSungWord() != expected[i]) ok = false;
            }
            renderEvents (p, { noteOnAt (0.0, 60, 0.9f),
                               noteOffAt (0.3, 60) }, 0.4);
            check (ok && p.getDebugSungSyllableCount() == 5,
                   "auto-split: carry-over fragments, then after-lyrics");
        }
        // Default on (v1.10.0); old state without the
        // entry restores on; CC35 toggles it.
        {
            P p; p.prepareToPlay (SR, 512);
            check (getParam (p, P::autoSplitParameterID) == 1.0f,
                   "auto-split default on (v1.10.0)");
            setParam (p, P::autoSplitParameterID, 1.0f);
            juce::MemoryBlock block;
            p.getStateInformation (block);
            auto xml = juce::AudioProcessor::getXmlFromBinary (
                block.getData(), (int) block.getSize());
            bool removed = false;
            if (xml != nullptr)
                for (int i = xml->getNumChildElements() - 1; i >= 0; --i)
                {
                    auto* child = xml->getChildElement (i);
                    if (child->getStringAttribute ("id")
                        == P::autoSplitParameterID)
                    { xml->removeChildElement (child, true); removed = true; }
                }
            juce::MemoryBlock oldBlock;
            if (xml != nullptr)
                juce::AudioProcessor::copyXmlToBinary (*xml, oldBlock);
            P q; q.prepareToPlay (SR, 512);
            q.setStateInformation (oldBlock.getData(),
                                   (int) oldBlock.getSize());
            check (removed
                   && getParam (q, P::autoSplitParameterID) == 1.0f,
                   "pre-v1.9 state restores auto-split on (new default)");
            renderEvents (q, { ccAt (0.0, 35, 0) }, 0.1);
            check (getParam (q, P::autoSplitParameterID) == 0.0f,
                   "auto-split: CC35 switches it off");
            renderEvents (q, { ccAt (0.0, 35, 127) }, 0.1);
            check (getParam (q, P::autoSplitParameterID) == 1.0f,
                   "auto-split: CC35 switches it on");
        }
        // Sample lyrics: hyphenated words are unaffected;
        // plain stop/cluster words in the samples DO gain
        // fragments with ON (reported, samples unchanged).
        {
            const auto examples = juce::File::getCurrentWorkingDirectory()
                                      .getChildFile ("examples");
            for (const auto& f : examples.findChildFiles (
                     juce::File::findFiles, false, "*-lyrics.txt"))
            {
                const auto text = f.loadFileAsString();
                int off = 0, on = 0;
                for (const auto& l : keisoplug::parseLyrics (text).lines)
                    off += (int) l.syllables.size();
                for (const auto& l : keisoplug::parseLyrics (text, true).lines)
                    on += (int) l.syllables.size();
                std::printf ("INFO auto-split sample %s off %d on %d\n",
                             f.getFileName().toRawUTF8(), off, on);
            }
        }
    }


    // --- v1.10.0: switches preset-independent, default on,
    // per-line syllable counts ---
    {
        // Fresh instance: all three ON.
        P p; p.prepareToPlay (SR, 512);
        check (switchesAre (p, true, true, true),
               "v1.10: fresh instance switches all on");
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        auto runBlock = [&] { buf.clear(); p.processBlock (buf, midi); };
        // Factory presets never touch the switches, either way.
        setSwitches (p, false, false, false);
        bool factoryOk = true;
        for (int preset = 0; preset < 14; ++preset)
        {
            setParam (p, P::presetParameterID, (float) preset);
            p.requestPresetReapply (preset);
            runBlock();
            if (! switchesAre (p, false, false, false)) factoryOk = false;
        }
        setSwitches (p, true, false, true);
        setParam (p, P::presetParameterID, 0.0f);
        p.requestPresetReapply (0);
        runBlock();
        check (factoryOk && switchesAre (p, true, false, true),
               "v1.10: factory presets leave switches untouched");
        // Snapshot capture excludes them; applying an old
        // snapshot that still carries them ignores them.
        auto snap = p.captureParameterSnapshot();
        check (snap.values.count (P::portamentoParameterID) == 0
               && snap.values.count (P::monoParameterID) == 0
               && snap.values.count (P::autoSplitParameterID) == 0,
               "v1.10: snapshot capture excludes switches");
        snap.values[P::portamentoParameterID] = 0.0f;
        snap.values[P::monoParameterID] = 1.0f;
        snap.values[P::autoSplitParameterID] = 0.0f;
        p.applyParameterSnapshot (snap);
        check (switchesAre (p, true, false, true),
               "v1.10: old snapshot switch entries ignored on apply");
        // A/B switching and A->B copy leave them alone.
        p.setActiveABSlot (1);
        setSwitches (p, false, true, false);
        p.copyABSlotAToB();
        p.setActiveABSlot (0);
        check (switchesAre (p, false, true, false),
               "v1.10: A/B switch and copy leave switches untouched");
        p.setActiveABSlot (1);
        check (switchesAre (p, false, true, false),
               "v1.10: A/B switch back leaves switches untouched");
        // User preset save/load leaves them alone.
        const juce::String name = "ReviChoirEN Test Preset v110";
        keisoplug::deleteUserPreset (name);
        setSwitches (p, true, true, false);
        check (p.saveUserPreset (name), "v1.10: user preset save");
        setSwitches (p, false, false, true);
        check (p.loadUserPreset (name)
               && switchesAre (p, false, false, true),
               "v1.10: user preset load leaves switches untouched");
        check (p.deleteUserPreset (name), "v1.10: user preset delete");
        // Preset-modified reference: toggling switches (and
        // old reference entries for them) never modifies.
        setParam (p, P::presetParameterID, 0.0f);
        p.requestPresetReapply (0);
        runBlock();
        auto ref = p.getFactoryPresetReference (0);
        setSwitches (p, false, false, false);
        check (p.currentSettingsMatchReference (ref),
               "v1.10: switch changes do not modify preset");
        ref.values[P::portamentoParameterID] = 1.0f;
        ref.values[P::monoParameterID] = 1.0f;
        ref.values[P::autoSplitParameterID] = 1.0f;
        check (p.currentSettingsMatchReference (ref),
               "v1.10: old reference switch entries ignored");
        // CC33/34/35 still write them.
        renderEvents (p, { ccAt (0.0, 33, 127), ccAt (0.0, 34, 0),
                           ccAt (0.0, 35, 127) }, 0.1);
        check (switchesAre (p, true, false, true),
               "v1.10: CC33/34/35 still write switches");
        // Project state: saved state restores as saved,
        // over multiple edit/save/restore rounds.
        bool roundsOk = true;
        const bool combos[3][3] = { { false, false, false },
                                    { true, false, true },
                                    { false, true, false } };
        P cur; cur.prepareToPlay (SR, 512);
        for (const auto& combo : combos)
        {
            setSwitches (cur, combo[0], combo[1], combo[2]);
            juce::MemoryBlock block;
            cur.getStateInformation (block);
            P next; next.prepareToPlay (SR, 512);
            next.setStateInformation (block.getData(),
                                      (int) block.getSize());
            if (! switchesAre (next, combo[0], combo[1], combo[2]))
                roundsOk = false;
            cur.setStateInformation (block.getData(),
                                     (int) block.getSize());
            if (! switchesAre (cur, combo[0], combo[1], combo[2]))
                roundsOk = false;
        }
        check (roundsOk,
               "v1.10: switch state survives save/restore rounds");
    }
    {
        // Per-line syllable counts (right-edge display):
        // Amazing line, empty carry-over line, hyphen line,
        // kana line, unknown word. Auto Split on/off.
        const auto kana = juce::String::fromUTF8 (
            "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f"); // do re mi
        const juce::String text =
            "amazing grace how sweet the sound\n"
            "\n"
            "swee-t gra-ce\n" + kana + "\nzxqw";
        const auto off = keisoplug::lyricLineSyllableCounts (
            keisoplug::parseLyrics (text, false));
        const auto on = keisoplug::lyricLineSyllableCounts (
            keisoplug::parseLyrics (text, true));
        std::printf ("INFO v1.10 counts off %d %d %d %d %d / on %d %d %d %d %d\n",
                     off[0], off[1], off[2], off[3], off[4],
                     on[0], on[1], on[2], on[3], on[4]);
        check (off == std::vector<int> { 8, 0, 4, 3, 1 }
               && on == std::vector<int> { 10, 0, 4, 3, 1 },
               "v1.10: line syllable counts off/on (empty=0)");
        // Editor display path: counts follow the Auto Split
        // parameter and the text; asterisk ignores switches.
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText (text);
        std::unique_ptr<juce::AudioProcessorEditor> editorBase (
            p.createEditor());
        auto* editor = dynamic_cast<ReviChoirENAudioProcessorEditor*> (
            editorBase.get());
        check (editor != nullptr, "v1.10: editor created for counts");
        if (editor != nullptr)
        {
            editor->refreshSyllableCounts();
            check (editor->getDisplayedSyllableCounts()
                       == std::vector<int> { 10, 0, 4, 3, 1 },
                   "v1.10: editor counts with Auto Split on (default)");
            setParam (p, P::autoSplitParameterID, 0.0f);
            editor->refreshSyllableCounts();
            check (editor->getDisplayedSyllableCounts()
                       == std::vector<int> { 8, 0, 4, 3, 1 },
                   "v1.10: editor counts update when Auto Split off");
            editor->refreshPresetSelectionDisplay();
            const auto shown = editor->getDisplayedPresetText();
            setSwitches (p, false, false, false);
            editor->refreshPresetSelectionDisplay();
            check (! shown.contains ("*")
                   && editor->getDisplayedPresetText() == shown,
                   "v1.10: editor asterisk ignores switch changes");
        }
    }

    // --- Accent reduction (v1.11.0) ---
    {
        // Stress gains / reduction at parse level.
        const auto amazing = keisoplug::parseLyrics ("amazing the beautiful")
                                 .lines[0].syllables;
        const auto kana = keisoplug::parseLyrics (juce::String::fromUTF8 (
            "\xe3\x83\x89\xe3\x83\xac\xe3\x83\x9f")).lines[0].syllables;
        check (amazing.size() == 7
               && amazing[0].gain == 0.53f && amazing[1].gain == 1.0f
               && amazing[2].gain == 0.53f
               && amazing[2].reduction > 0.5f
               && amazing[3].gain == 0.47f
               && amazing[5].gain == 0.53f
               && amazing[5].reduction > 0.5f
               && kana[0].gain == 1.0f && kana[0].reduction == 0.0f,
               "v1.11: stress gain/reduction parse (kana untouched)");
        // Weak syllable RMS well under stressed, same
        // velocity, legato overlap (no compounding).
        P p; p.prepareToPlay (SR, 512);
        p.setLyricsText ("grace the grace");
        setSwitches (p, true, true, false);
        auto buf = renderEvents (p, {
            noteOnAt (0.05, 60, 0.9f), noteOffAt (0.92, 60),
            noteOnAt (0.85, 62, 0.9f), noteOffAt (1.72, 62),
            noteOnAt (1.65, 64, 0.9f), noteOffAt (2.52, 64) }, 2.8);
        const double grace1 = statsOf (buf, 0.45, 0.80).rms;
        const double theRms = statsOf (buf, 1.25, 1.60).rms;
        const double grace2 = statsOf (buf, 2.05, 2.45).rms;
        std::printf ("INFO v1.11 grace/the/grace rms %.4f %.4f %.4f\n",
                     grace1, theRms, grace2);
        check (theRms < grace1 * 0.55 && grace2 > grace1 * 0.75,
               "v1.11: weak syllable quiet, stress does not compound");
        // Coda fragment: low velocity under portamento
        // sets fragment volume; schwa tail near silent;
        // cluster fragment not gap-skipped on same-pitch
        // retrigger after an overlap chain.
        P q; q.prepareToPlay (SR, 512);
        q.setLyricsText ("sweet the sound that");
        setSwitches (q, true, true, true);
        auto qbuf = renderEvents (q, {
            noteOnAt (0.05, 62, 0.9f), noteOffAt (1.12, 62),
            noteOnAt (1.05, 62, 0.25f), noteOffAt (1.39, 62),
            noteOnAt (1.32, 60, 0.8f), noteOffAt (2.06, 60),
            noteOnAt (1.99, 57, 0.9f), noteOffAt (3.06, 57),
            noteOnAt (2.99, 57, 0.2f), noteOffAt (3.33, 57) }, 3.6);
        const double souRms = statsOf (qbuf, 2.35, 2.90).rms;
        const double ndEarly = statsOf (qbuf, 3.02, 3.16).rms;
        const double ndLate = statsOf (qbuf, 3.20, 3.32).rms;
        std::printf ("INFO v1.11 sou/nd-early/nd-late rms "
                     "%.4f %.4f %.4f last %s\n",
                     souRms, ndEarly, ndLate,
                     q.getDebugLastSungWord().toRawUTF8());
        check (q.getDebugLastSungWord() == "nd",
               "v1.11: cluster fragment not gap-skipped (retrigger)");
        check (ndLate < souRms * 0.12 && ndEarly > ndLate * 2.0,
               "v1.11: fragment ends on consonant, schwa tail low");
        // Diphthong glide continuity: F2 moves in small
        // steps, no late jump.
        auto dsp = makeDsp (0);
        renderDspEvents (*dsp,
            { sylEv (0.05, 62, syl ({ cH }, vAH, {}, cW)) }, 0.15);
        float prevF2 = dsp->getFormantFreq (1);
        float maxStep = 0.0f;
        for (int i = 0; i < 25; ++i)
        {
            renderDspEvents (*dsp, {}, 0.02);
            const float f2 = dsp->getFormantFreq (1);
            maxStep = std::max (maxStep, std::abs (f2 - prevF2));
            prevF2 = f2;
        }
        std::printf ("INFO v1.11 how glide F2 end %.0f "
                     "max 20ms step %.0f Hz\n", prevF2, maxStep);
        check (prevF2 < 1000.0f && maxStep < 90.0f,
               "v1.11: aU glide continuous, no two-vowel jump");
    }

    std::printf ("%d checks, %d failures\n", checks, failures);
    std::printf (failures == 0 ? "ALL CHECKS PASSED\n" : "SOME CHECKS FAILED\n");
    return failures == 0 ? 0 : 1;
}
