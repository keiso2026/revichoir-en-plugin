// Headless DSP tests for ReviChoir EN (SPEC section 11).
// Build with -DREVICHOIREN_BUILD_TESTS=ON and run from the project
// folder (the example-MIDI test reads examples/). With
// --render-samples [dir] it instead writes the listening WAVs
// (minimal pairs / phoneme chart / phrase / engine comparison).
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

// One sung syllable/word for the listening samples. Consonant and
// vowel indices follow the Cons enum / SPEC 3.2 order.
struct Word
{
    std::vector<int> onset;
    int vowel;
    std::vector<int> coda;
    int pitch;
    double dur;
    int glide = -1; // Cons index Y/W sung during the vowel, or -1
};
enum { cP, cB, cT, cD, cK, cG, cF, cV, cTH, cDH, cS, cZ,
       cSH, cZH, cH, cCH, cJ, cM, cN, cNG, cL, cR, cW, cY };
enum { vI, vIH, vEI, vEH, vAE, vAH, vAW, vOU, vUH, vOO, vU2, vSCHWA };

// Same performance for every render: selectors staggered by 2 ms
// in phoneme order just before the pitch note (SPEC 4.1), coda
// selectors placed at 72% of the word, glide at 55%.
std::vector<Ev> wordEvents (const std::vector<Word>& words, double gap,
                            bool blockChord = false)
{
    std::vector<Ev> ev;
    double t = 0.10;
    for (const auto& w : words)
    {
        double st = t;
        for (int c : w.onset) { ev.push_back (noteOnAt (st, 24 + c)); st += 0.002; }
        ev.push_back (noteOnAt (st, 12 + w.vowel));
        ev.push_back (noteOnAt (t + 0.01, w.pitch, 0.9f));
        if (blockChord)
        {
            ev.push_back (noteOnAt (t + 0.01, w.pitch + 4, 0.8f));
            ev.push_back (noteOnAt (t + 0.01, w.pitch + 7, 0.8f));
        }
        if (w.glide >= 0)
            ev.push_back (noteOnAt (t + w.dur * 0.55, 24 + w.glide));
        double ct = t + w.dur * 0.72;
        for (int c : w.coda) { ev.push_back (noteOnAt (ct, 24 + c)); ct += 0.002; }
        ev.push_back (noteOffAt (t + w.dur, w.pitch));
        if (blockChord)
        {
            ev.push_back (noteOffAt (t + w.dur, w.pitch + 4));
            ev.push_back (noteOffAt (t + w.dur, w.pitch + 7));
        }
        t += w.dur + gap;
    }
    return ev;
}
double wordsDuration (const std::vector<Word>& words, double gap)
{
    double t = 0.10 + 0.45; // head + tail
    for (const auto& w : words)
        t += w.dur + gap;
    return t;
}
juce::AudioBuffer<float> renderWords (const std::vector<Word>& words,
                                      double gap, int engine = 0,
                                      bool blockChord = false)
{
    P p; p.prepareToPlay (SR, 512);
    setParam (p, P::engineParameterID, (float) engine);
    return renderEvents (p, wordEvents (words, gap, blockChord),
                         wordsDuration (words, gap));
}
juce::AudioBuffer<float> concatBuffers (
    const std::vector<juce::AudioBuffer<float>>& parts)
{
    int total = 0;
    for (const auto& b : parts) total += b.getNumSamples();
    juce::AudioBuffer<float> all (2, juce::jmax (1, total));
    all.clear();
    int pos = 0;
    for (const auto& b : parts)
    {
        for (int ch = 0; ch < 2; ++ch)
            all.copyFrom (ch, pos, b, ch, 0, b.getNumSamples());
        pos += b.getNumSamples();
    }
    return all;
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

    // 1. Minimal pairs, single notes, same pitch/duration.
    // Order: ship sheep / thin this / light right / sin sing /
    // cap cab / pat bat / fan van / church judge.
    write ("minimal-pairs.wav", renderWords ({
        { { cSH }, vIH, { cP }, 60, 0.55 }, { { cSH }, vI, { cP }, 60, 0.55 },
        { { cTH }, vIH, { cN }, 60, 0.55 }, { { cDH }, vIH, { cS }, 60, 0.55 },
        { { cL }, vAH, { cT }, 60, 0.55, cY }, { { cR }, vAH, { cT }, 60, 0.55, cY },
        { { cS }, vIH, { cN }, 60, 0.55 }, { { cS }, vIH, { cNG }, 60, 0.55 },
        { { cK }, vAE, { cP }, 60, 0.55 }, { { cK }, vAE, { cB }, 60, 0.55 },
        { { cP }, vAE, { cT }, 60, 0.55 }, { { cB }, vAE, { cT }, 60, 0.55 },
        { { cF }, vAE, { cN }, 60, 0.55 }, { { cV }, vAE, { cN }, 60, 0.55 },
        { { cCH }, vU2, { cR, cCH }, 60, 0.60 }, { { cJ }, vU2, { cJ }, 60, 0.60 },
    }, 0.25));

    // 2. Phoneme chart: onset consonants + ah, in selector order
    // p b t d k g f v th dh s z sh zh h ch j m n ng(->n) l r w y.
    {
        std::vector<Word> words;
        for (int c = 0; c < 24; ++c)
            words.push_back ({ { c }, vAH, {}, 60, 0.45 });
        write ("phoneme-chart-onsets.wav", renderWords (words, 0.18));
    }
    // 3. Vowels in selector order: i ih eI eh ae ah aw oU uh oo
    // u2(cup) schwa.
    {
        std::vector<Word> words;
        for (int v = 0; v < 12; ++v)
            words.push_back ({ {}, v, {}, 60, 0.50 });
        write ("phoneme-chart-vowels.wav", renderWords (words, 0.18));
    }
    // 4. Codas after ah, selector order without h/w/y:
    // p b t d k g f v th dh s z sh zh ch j m n ng l r.
    {
        std::vector<Word> words;
        for (int c = 0; c < 24; ++c)
        {
            if (c == cH || c == cW || c == cY) continue;
            words.push_back ({ {}, vAH, { c }, 60, 0.55 });
        }
        write ("phoneme-chart-codas.wav", renderWords (words, 0.18));
    }

    // 5. Clusters and heavy codas: street spring strong text
    // asked world.
    write ("clusters.wav", renderWords ({
        { { cS, cT, cR }, vI, { cT }, 62, 0.60 },
        { { cS, cP, cR }, vIH, { cNG }, 62, 0.60 },
        { { cS, cT, cR }, vAW, { cNG }, 60, 0.60 },
        { { cT }, vEH, { cK, cS, cT }, 62, 0.60 },
        { {}, vAE, { cS, cK, cT }, 60, 0.60 },
        { { cW }, vU2, { cR, cL, cD }, 59, 0.65 },
    }, 0.25));

    // 6. Short phrase, single line then the same performance as
    // block chords: "We sing together in the morning light."
    const std::vector<Word> phrase = {
        { { cW }, vI, {}, 64, 0.42 },
        { { cS }, vIH, { cNG }, 67, 0.55 },
        { { cT }, vSCHWA, {}, 64, 0.30 },
        { { cG }, vEH, {}, 65, 0.35 },
        { { cDH }, vSCHWA, { cR }, 64, 0.45 },
        { {}, vIH, { cN }, 62, 0.32 },
        { { cDH }, vSCHWA, {}, 60, 0.30 },
        { { cM }, vAW, { cR }, 64, 0.42 },
        { { cN }, vIH, { cNG }, 62, 0.42 },
        { { cL }, vAH, { cT }, 60, 0.80, cY },
    };
    write ("phrase.wav", concatBuffers ({
        renderWords (phrase, 0.06, 0, false),
        renderWords (phrase, 0.06, 0, true) }));

    // 7. Engine comparison: same phrase, FOF / VOSIM / PAF.
    write ("engine-compare.wav", concatBuffers ({
        renderWords (phrase, 0.06, 0), renderWords (phrase, 0.06, 1),
        renderWords (phrase, 0.06, 2) }));

    // 8. Diphthong glides: my now joy say go.
    write ("diphthongs.wav", renderWords ({
        { { cM }, vAH, {}, 62, 0.65, cY },
        { { cN }, vAH, {}, 62, 0.65, cW },
        { { cJ }, vAW, {}, 62, 0.65, cY },
        { { cS }, vEI, {}, 62, 0.65 },
        { { cG }, vOU, {}, 62, 0.65 },
    }, 0.25));

    std::printf ("%d sample files written\n", written);
    return written == 8 ? 0 : 1;
}

// Renders a slice of an example MIDI file (FOF, default preset)
// for listening checks: --render-midi in.mid out.wav bpm
// skipBars bars beatsPerBar.
int renderMidiFile (const juce::File& in, const juce::File& out,
                    double bpm, int skipBars, int bars, int beatsPerBar)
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
            if (tick < startTick - ppq || tick >= endTick)
                continue;
            if (! (msg.isNoteOn() || msg.isNoteOff()))
                continue;
            const double sec = juce::jmax (0.0, (tick - startTick) * secPerTick);
            ev.push_back ({ (int) std::llround ((sec + 0.05) * SR), msg });
        }
    }
    P p; p.prepareToPlay (SR, 512);
    const double seconds = (endTick - startTick) * secPerTick + 0.6;
    auto buf = renderEvents (p, ev, seconds);
    const bool ok = writeWav (out, buf);
    std::printf ("%s %s (%.1f s, %d events)\n", ok ? "wrote" : "FAILED",
                 out.getFullPathName().toRawUTF8(), seconds, (int) ev.size());
    return ok ? 0 : 1;
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI init;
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
                                   juce::String (argv[i + 6]).getIntValue());

    using keisoplug::Cons;
    using keisoplug::PluginDSP;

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
                auto p = makeProc (engine);
                auto buf = renderEvents (*p,
                    { noteOnAt (0.0, 12 + v), noteOnAt (0.02, 48, 0.95f) }, 1.4);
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

    // --- Onset queue and cluster compression (SPEC 4.1) ---
    {
        auto p = makeProc (0);
        // str + i: selectors staggered before the pitch note.
        renderEvents (*p, { noteOnAt (0.0, 24 + cS), noteOnAt (0.002, 24 + cT),
                            noteOnAt (0.004, 24 + cR), noteOnAt (0.006, 12 + vI) },
                     0.05);
        check (p->getDebugOnsetQueueCount() == 3, "onset queue holds 3 (str)");
        auto buf = renderEvents (*p, { noteOnAt (0.0, 62, 0.9f) }, 0.8);
        std::printf ("INFO str onset duration %.0f ms\n",
                     p->getDebugLastOnsetDurationSec() * 1000.0f);
        check (p->getDebugLastOnsetDurationSec() <= 0.185f
               && p->getDebugLastOnsetDurationSec() > 0.10f,
               "str cluster compressed to about 180 ms");
        check (p->getDebugOnsetQueueCount() == 0, "onset queue consumed by note");
        check (statsOf (buf, 0.3, 0.7).rms > 0.03, "street vowel sounds after cluster");
    }
    {
        // 4th onset consonant is ignored; clear empties the queue.
        auto p = makeProc (0);
        renderEvents (*p, { noteOnAt (0.0, 24 + cS), noteOnAt (0.002, 24 + cT),
                            noteOnAt (0.004, 24 + cR), noteOnAt (0.006, 24 + cK) },
                     0.05);
        check (p->getDebugOnsetQueueCount() == 3, "4th onset consonant ignored");
        renderEvents (*p, { noteOnAt (0.0, 11) }, 0.05);
        check (p->getDebugOnsetQueueCount() == 0, "clear selector (11) empties queue");
    }
    {
        // NG onset becomes N: queue display shows n, not ng.
        auto p = makeProc (0);
        renderEvents (*p, { noteOnAt (0.0, 24 + cNG), noteOnAt (0.002, 12 + vAH) },
                     0.05);
        check (p->getOnsetDisplay() == "n", "NG onset treated as N");
    }
    {
        // Closure silence for a single stop onset (ka).
        auto p = makeProc (0);
        auto buf = renderEvents (*p,
            { noteOnAt (0.0, 24 + cK), noteOnAt (0.0, 12 + vAH),
              noteOnAt (0.10, 60, 0.9f) }, 0.8);
        check (statsOf (buf, 0.115, 0.145).rms < 0.02, "ka closure is (near) silent");
        check (statsOf (buf, 0.35, 0.6).rms > 0.05, "ka vowel follows closure");
    }
    {
        // s frication is brighter than sh frication.
        double centroid[2] = {};
        const int cons[2] = { cS, cSH };
        for (int i = 0; i < 2; ++i)
        {
            auto p = makeProc (0);
            auto buf = renderEvents (*p,
                { noteOnAt (0.0, 24 + cons[i]), noteOnAt (0.0, 12 + vAH),
                  noteOnAt (0.10, 60, 0.9f) }, 0.6);
            auto mag = magnitudeSpectrum (monoSegment (buf, 0.13, 4096));
            centroid[i] = spectralCentroid (mag, 1000.0, 16000.0);
        }
        std::printf ("INFO frication centroid s %.0f Hz sh %.0f Hz\n",
                     centroid[0], centroid[1]);
        check (centroid[0] > centroid[1] + 500.0, "s brighter than sh");
    }

    // --- Coda trigger, cluster window, extension (SPEC 4.2) ---
    {
        auto p = makeProc (0);
        // sing: s + ih, then ng selector while the vowel sounds.
        auto buf = renderEvents (*p,
            { noteOnAt (0.0, 24 + cS), noteOnAt (0.0, 12 + vIH),
              noteOnAt (0.05, 60, 0.9f), noteOnAt (0.45, 24 + cNG),
              noteOffAt (0.50, 60) }, 1.1);
        check (p->getDebugLastCodaDurationSec() > 0.05f
               && p->getDebugLastCodaDurationSec() <= 0.40f,
               "coda duration recorded and capped");
        check (statsOf (buf, 0.47, 0.58).rms > 0.01,
               "coda keeps sounding after note-off (extension)");
        check (statsOf (buf, 0.95, 1.05).rms < 0.01,
               "coda extension ends (no stuck note)");
    }
    {
        // text: coda cluster k+s+t appended inside the 120 ms window.
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 24 + cT), noteOnAt (0.0, 12 + vEH),
              noteOnAt (0.05, 62, 0.9f) }, 0.45);
        renderEvents (*p,
            { noteOnAt (0.0, 24 + cK), noteOnAt (0.002, 24 + cS),
              noteOnAt (0.004, 24 + cT) }, 0.05);
        check (p->getDebugCodaActive() && p->getDebugOnsetQueueCount() == 0,
               "coda cluster appends inside window, not next onset");
        std::printf ("INFO text coda duration %.0f ms\n",
                     p->getDebugLastCodaDurationSec() * 1000.0f);
        check (p->getDebugLastCodaDurationSec() <= 0.40f,
               "3-consonant coda within about 400 ms");
        auto buf = renderEvents (*p, { noteOffAt (0.05, 62) }, 0.9);
        check (statsOf (buf, 0.75, 0.88).rms < 0.01,
               "coda cluster extension ends");
    }
    {
        // Selector after the coda window queues the next onset.
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 12 + vAH), noteOnAt (0.05, 60, 0.9f) }, 0.45);
        renderEvents (*p, { noteOnAt (0.0, 24 + cT) }, 0.20); // coda t, window passes
        renderEvents (*p, { noteOnAt (0.0, 24 + cK) }, 0.05);
        check (p->getDebugOnsetQueueCount() == 1,
               "selector after coda window queues next onset");
    }

    // --- Glide and diphthong trajectory (SPEC 4.3 / 3.2) ---
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 24 + cM), noteOnAt (0.0, 12 + vAH),
              noteOnAt (0.05, 62, 0.9f) }, 0.45);
        const float f2Before = p->getDebugFormantFreq (1);
        renderEvents (*p, { noteOnAt (0.0, 24 + cY) }, 0.35); // my: ah -> aI
        const float f2After = p->getDebugFormantFreq (1);
        std::printf ("INFO glide ah+y F2 %.0f -> %.0f Hz\n", f2Before, f2After);
        check (f2After > f2Before + 500.0f, "y glide raises F2 (ah -> aI)");
        check (! p->getDebugCodaActive(), "y during vowel is glide, not coda");
    }
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 12 + vOU), noteOnAt (0.05, 60, 0.9f) }, 0.12);
        const float f2Start = p->getDebugFormantFreq (1);
        renderEvents (*p, {}, 0.7);
        const float f2End = p->getDebugFormantFreq (1);
        std::printf ("INFO diphthong oU F2 %.0f -> %.0f Hz\n", f2Start, f2End);
        check (f2End > f2Start + 80.0f, "oU diphthong glides toward uh");
    }

    // --- Dark l and r-colouring (SPEC 3.1) ---
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 12 + vAH), noteOnAt (0.05, 60, 0.9f) }, 0.45);
        renderEvents (*p, { noteOnAt (0.0, 24 + cL) }, 0.12);
        std::printf ("INFO dark l F2 target %.0f Hz\n", p->getDebugFormantTarget (1));
        check (p->getDebugFormantTarget (1) <= 850.0f, "coda l is dark (low F2)");
    }
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 12 + vAH), noteOnAt (0.05, 60, 0.9f) }, 0.45);
        renderEvents (*p, { noteOnAt (0.0, 24 + cR) }, 0.12);
        std::printf ("INFO r-colour F3 target %.0f Hz\n", p->getDebugFormantTarget (2));
        check (p->getDebugFormantTarget (2) <= 1750.0f, "coda r drops F3");
    }

    // --- Chord rule and legato (SPEC 4.1) ---
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 24 + cS), noteOnAt (0.002, 24 + cT),
              noteOnAt (0.004, 24 + cR), noteOnAt (0.006, 12 + vI),
              noteOnAt (0.05, 60, 0.9f) }, 0.30);
        const int articulations = p->getDebugArticulationCount();
        auto buf = renderEvents (*p, { noteOnAt (0.0, 64, 0.9f),
                                       noteOnAt (0.0, 67, 0.9f) }, 0.5);
        check (p->getDebugArticulationCount() == articulations,
               "chord additions do not repeat the onset");
        check (statsOf (buf, 0.2, 0.45).rms > 0.03, "chord sounds");
    }
    {
        auto p = makeProc (0);
        renderEvents (*p,
            { noteOnAt (0.0, 12 + vAH), noteOnAt (0.05, 60, 0.9f) }, 0.45);
        const int articulations = p->getDebugArticulationCount();
        auto buf = renderEvents (*p,
            { noteOnAt (0.0, 65, 0.9f), noteOffAt (0.30, 60) }, 0.6);
        check (p->getDebugArticulationCount() == articulations,
               "legato pitch change does not re-articulate");
        check (statsOf (buf, 0.2, 0.5).rms > 0.03, "legato note sounds");
    }
    {
        // Breath selector: whispered vowel (noise, no strong pitch).
        auto p = makeProc (0);
        auto buf = renderEvents (*p,
            { noteOnAt (0.0, 10), noteOnAt (0.0, 12 + vAH),
              noteOnAt (0.05, 60, 0.9f) }, 0.7);
        check (statsOf (buf, 0.2, 0.6).rms > 0.005, "breath syllable sounds (noise)");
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
        std::vector<Ev> ev { noteOnAt (0, 24 + cS), noteOnAt (0, 12 + vAE) };
        for (int n = 0; n < 8; ++n)
            ev.push_back (noteOnAt (0.05 + 0.03 * n, 55 + n * 2, 1.0f));
        ev.push_back (noteOnAt (0.45, 24 + cK));
        ev.push_back (noteOnAt (0.452, 24 + cS));
        ev.push_back (noteOnAt (0.454, 24 + cT));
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
                   "editor size 940x560");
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

    std::printf ("%d checks, %d failures\n", checks, failures);
    std::printf (failures == 0 ? "ALL CHECKS PASSED\n" : "SOME CHECKS FAILED\n");
    return failures == 0 ? 0 : 1;
}
