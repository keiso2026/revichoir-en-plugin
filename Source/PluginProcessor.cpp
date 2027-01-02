#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

// ReviChoir EN processor (SPEC.md). Common template machinery
// (user presets, A/B, preset re-selection) with instrument
// adaptations: no bypass/Mix, Output excluded from snapshots,
// English phoneme selector mapping (SPEC 4), program change and
// MIDI CC assignments (CC1/CC11/CC74 plus CC20-32, SPEC 4.4/6).

ReviChoirENAudioProcessor::ReviChoirENAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Parameters", createParameterLayout())
{
    presetParameter = apvts.getRawParameterValue (presetParameterID);
    const char* const rawIDs[21] = {
        engineParameterID, formantParameterID, bandwidthParameterID,
        grainParameterID, brightnessParameterID, breathParameterID,
        consonantLevelParameterID, consonantTimeParameterID,
        codaLevelParameterID, diphthongParameterID,
        glideParameterID, voicesParameterID, detuneParameterID,
        widthParameterID, vibratoRateParameterID,
        vibratoDepthParameterID, velSensParameterID, outputParameterID,
        portamentoParameterID, monoParameterID, autoSplitParameterID
    };
    for (int i = 0; i < 21; ++i)
        rawParams[(size_t) i] = apvts.getRawParameterValue (rawIDs[i]);
    // MIDI CC assignments (SPEC 4.4/6). CC20-32 are
    // undefined in the MIDI spec (general purpose), so they do
    // not collide with sustain (64), all-notes-off (120/123) or
    // other standard uses; the contiguous block is easy to set
    // up as DAW automation lanes. CC74 keeps its v1.0.0 role.
    // Engine and Voices are latched at note start, so they are
    // deliberately not assigned: a CC would only take effect on
    // the next note, which reads as a malfunction while playing.
    const struct { int cc; const char* id; } ccTable[] = {
        { 20, bandwidthParameterID },      // 50..200 %
        { 21, grainParameterID },          // 0..100
        { 22, brightnessParameterID },     // 0..100
        { 23, breathParameterID },         // 0..100 %
        { 24, consonantLevelParameterID }, // -24..+12 dB
        { 25, consonantTimeParameterID },  // 50..200 %
        { 26, glideParameterID },          // 0..300 ms
        { 27, detuneParameterID },         // 0..30 cents
        { 28, widthParameterID },          // 0..100
        { 29, vibratoRateParameterID },    // 3..8 Hz
        { 30, velSensParameterID },        // 0..100
        { 31, codaLevelParameterID },      // -24..+12 dB
        { 32, diphthongParameterID },      // 0..100
        { 33, portamentoParameterID },     // off / on (v1.8.0)
        { 34, monoParameterID },           // off / on (v1.8.0)
        { 35, autoSplitParameterID },      // off / on (v1.9.0)
        { 74, formantParameterID },        // -50..+50 %
    };
    for (const auto& e : ccTable)
        ccParams[(size_t) e.cc] = apvts.getParameter (e.id);
    lyricsText = keisoplug::defaultLyricsText();
    parsedLyrics = std::make_shared<const keisoplug::ParsedLyrics> (
        keisoplug::parseLyrics (lyricsText));
    parsedLyricsAutoSplit =
        std::make_shared<const keisoplug::ParsedLyrics> (
            keisoplug::parseLyrics (lyricsText, true));
    currentLyricDisplay = "Lyrics ready";
}
ReviChoirENAudioProcessor::~ReviChoirENAudioProcessor() = default;

const juce::StringArray& ReviChoirENAudioProcessor::factoryPresetNames()
{
    // Display names carry the 1-based number matching program
    // change + 1 (PC 0 = "001: FOF Choir"). 001 is the power-on
    // default (SPEC section 5).
    static const juce::StringArray names {
        "001: FOF Choir", "002: Soprano Solo", "003: Cathedral Choir",
        "004: VOSIM Choir", "005: VOSIM Organ Voice", "006: PAF Choir",
        "007: PAF Solo", "008: Child Choir", "009: Deep Choir",
        "010: Whisper Choir", "011: Bright Choir", "012: Dark Choir",
        "013: Clear Diction", "014: Soft Diction"
    };
    return names;
}

juce::AudioProcessorValueTreeState::ParameterLayout
ReviChoirENAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto pct = juce::AudioParameterFloatAttributes().withLabel ("%")
        .withStringFromValueFunction ([] (float v, int) { return juce::String ((int) std::lround (v)) + " %"; });
    auto signedPct = juce::AudioParameterFloatAttributes().withLabel ("%")
        .withStringFromValueFunction ([] (float v, int)
        {
            return (v > 0 ? "+" : "") + juce::String ((int) std::lround (v)) + " %";
        });
    auto db = juce::AudioParameterFloatAttributes().withLabel ("dB")
        .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " dB"; });
    auto plain = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return juce::String ((int) std::lround (v)); });
    auto cents = juce::AudioParameterFloatAttributes().withLabel ("cents")
        .withStringFromValueFunction ([] (float v, int) { return juce::String ((int) std::lround (v)) + " cents"; });

    // Parameter defaults are the 001 FOF Choir values, so a fresh
    // instance, double-click reset and the displayed preset agree.
    // Order follows the signal flow (SPEC section 6).
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { engineParameterID, 1 }, "Engine",
        juce::StringArray { "FOF", "VOSIM", "PAF" }, 0));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { formantParameterID, 1 }, "Formant",
        juce::NormalisableRange<float> (-50.0f, 50.0f, 0.5f), 0.0f, signedPct));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { bandwidthParameterID, 1 }, "Bandwidth",
        juce::NormalisableRange<float> (50.0f, 200.0f, 1.0f), 100.0f, pct));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { grainParameterID, 1 }, "Grain",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 50.0f, plain));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { brightnessParameterID, 1 }, "Brightness",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 50.0f, plain));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { breathParameterID, 1 }, "Breath",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 20.0f, pct));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { consonantLevelParameterID, 1 }, "Consonant Level",
        juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, db));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { consonantTimeParameterID, 1 }, "Consonant Time",
        juce::NormalisableRange<float> (50.0f, 200.0f, 1.0f), 100.0f, pct));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { codaLevelParameterID, 1 }, "Coda Level",
        juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, db));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { diphthongParameterID, 1 }, "Diphthong",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 70.0f, plain));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { glideParameterID, 1 }, "Glide",
        juce::NormalisableRange<float> (0.0f, 300.0f, 1.0f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction ([] (float v, int) { return juce::String ((int) std::lround (v)) + " ms"; })));
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { voicesParameterID, 1 }, "Voices", 1, 4, 3));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { detuneParameterID, 1 }, "Detune",
        juce::NormalisableRange<float> (0.0f, 30.0f, 0.5f), 12.0f, cents));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { widthParameterID, 1 }, "Width",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 60.0f, plain));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { vibratoRateParameterID, 1 }, "Vibrato Rate",
        juce::NormalisableRange<float> (3.0f, 8.0f, 0.05f), 5.5f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " Hz"; })));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { vibratoDepthParameterID, 1 }, "Vibrato Depth",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 25.0f, cents));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { velSensParameterID, 1 }, "Vel Sens",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 70.0f, plain));
    // Output: excluded from presets/A/B (see header). Bottom-right
    // in the GUI (standing rule).
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { outputParameterID, 1 }, "Output",
        juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, db));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { presetParameterID, 1 }, "Preset",
        factoryPresetNames(), 0));
    // Portamento (v1.8.0), appended last so every existing
    // parameter keeps its ID and position. Since v1.10.0
    // the three performance switches (Portamento / Mono /
    // Auto Split) default ON on a fresh instance and are
    // independent of presets (see snapIDs below): they
    // stay ordinary parameters so CC33/34/35, host
    // automation and project save/restore keep working
    // exactly as before, and a project saved with them
    // off still restores off. A project saved before
    // v1.8.0/v1.9.0 has no entry and reads the new
    // default (on).
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { portamentoParameterID, 1 }, "Portamento",
        true));
    // Monophonic mode (v1.8.0), likewise appended.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { monoParameterID, 1 }, "Mono",
        true));
    // Auto Split (v1.9.0), likewise appended: on, a plain
    // word ending in a stop/affricate or consonant
    // cluster takes an extra coda-fragment note
    // ("sweet" = swee + t) with no hyphens needed in the
    // lyrics. Note the bundled sample songs assume it
    // OFF (their lyrics already hyphen-split); README
    // says so.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { autoSplitParameterID, 1 }, "Auto Split",
        true));
    return layout;
}

void ReviChoirENAudioProcessor::setParameterValue (const char* id, float v)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (v));
}

namespace
{
// Parameters captured in A/B snapshots and user presets. Output is
// deliberately NOT in this list: preset changes must not reset the
// output level, and A/B must not mix in a volume difference. Since
// v1.10.0 (user request) Portamento / Mono / Auto Split are not in
// this list either: they are performance switches, independent of
// presets, so factory / user / A/B loads never change them and
// changing them never marks a preset modified (" *"). A snapshot
// file containing entries for any of these (saved by an older
// version) has them ignored, because apply only reads the IDs
// below. They are still saved/restored as part of the DAW project
// state (whole APVTS), and CC33/34/35 still write them.
const char* const snapIDs[] = {
    ReviChoirENAudioProcessor::engineParameterID,
    ReviChoirENAudioProcessor::formantParameterID,
    ReviChoirENAudioProcessor::bandwidthParameterID,
    ReviChoirENAudioProcessor::grainParameterID,
    ReviChoirENAudioProcessor::brightnessParameterID,
    ReviChoirENAudioProcessor::breathParameterID,
    ReviChoirENAudioProcessor::consonantLevelParameterID,
    ReviChoirENAudioProcessor::consonantTimeParameterID,
    ReviChoirENAudioProcessor::codaLevelParameterID,
    ReviChoirENAudioProcessor::diphthongParameterID,
    ReviChoirENAudioProcessor::glideParameterID,
    ReviChoirENAudioProcessor::voicesParameterID,
    ReviChoirENAudioProcessor::detuneParameterID,
    ReviChoirENAudioProcessor::widthParameterID,
    ReviChoirENAudioProcessor::vibratoRateParameterID,
    ReviChoirENAudioProcessor::vibratoDepthParameterID,
    ReviChoirENAudioProcessor::velSensParameterID
};
} // namespace

keisoplug::ParameterSnapshot ReviChoirENAudioProcessor::captureParameterSnapshot()
{
    keisoplug::ParameterSnapshot s;
    s.initialised = true;
    for (auto* id : snapIDs)
        if (auto* r = apvts.getRawParameterValue (id))
            s.values[id] = r->load();
    return s;
}

void ReviChoirENAudioProcessor::applyParameterSnapshot (const keisoplug::ParameterSnapshot& s)
{
    if (! s.initialised)
        return;
    for (auto* id : snapIDs)
    {
        auto it = s.values.find (id);
        if (it != s.values.end())
            setParameterValue (id, it->second);
    }
}

void ReviChoirENAudioProcessor::setActiveABSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == activeABSlot)
        return;
    auto cur = captureParameterSnapshot();
    (activeABSlot == 0 ? abSlotA : abSlotB) = cur;
    activeABSlot = slot;
    auto& incoming = (slot == 0 ? abSlotA : abSlotB);
    if (! incoming.initialised)
        incoming = cur;
    else
        applyParameterSnapshot (incoming);
}

void ReviChoirENAudioProcessor::copyABSlotAToB()
{
    if (activeABSlot == 0 || ! abSlotA.initialised)
        abSlotA = captureParameterSnapshot();
    abSlotB = abSlotA;
}

bool ReviChoirENAudioProcessor::saveUserPreset (const juce::String& name)
{
    if (! keisoplug::saveUserPreset (name, captureParameterSnapshot()))
        return false;
    currentUserPresetName = keisoplug::sanitiseUserPresetName (name);
    presetDisplayVersion.fetch_add (1);
    return true;
}

bool ReviChoirENAudioProcessor::loadUserPreset (const juce::String& name)
{
    keisoplug::ParameterSnapshot s;
    if (! keisoplug::loadUserPreset (name, s))
        return false;
    applyParameterSnapshot (s);
    currentUserPresetName = keisoplug::sanitiseUserPresetName (name);
    presetDisplayVersion.fetch_add (1);
    return true;
}

bool ReviChoirENAudioProcessor::deleteUserPreset (const juce::String& name)
{
    const bool ok = keisoplug::deleteUserPreset (name);
    if (ok && currentUserPresetName == keisoplug::sanitiseUserPresetName (name))
        clearCurrentUserPresetName();
    return ok;
}

void ReviChoirENAudioProcessor::applyPresetIfChanged()
{
    const int p = (int) presetParameter->load();
    if (lastPreset < 0)
    {
        lastPreset = p;
        pendingPresetReapply.exchange (-1);
        return;
    }
    // Explicit re-apply of the current preset (editor menu
    // re-selection / program change): applies even though the
    // preset parameter value itself did not change. A request for
    // any other index is stale and dropped.
    const bool reapply = pendingPresetReapply.exchange (-1) == p;
    if (p == lastPreset && ! reapply)
        return;
    lastPreset = p;
    applyFactoryPreset (p);
}

namespace
{
// Factory preset values in snapIDs order (SPEC section 7: every
// preset sets ALL seventeen sound parameters, Engine included;
// Output, the selected syllable and - since v1.10.0 - the
// Portamento / Mono / Auto Split switches are never touched).
// One
// table feeds both applyFactoryPreset() and the preset-modified
// reference, so the " *" indicator can never disagree with
// what applying the preset does.
struct FactoryPresetValues
{
    float engine, formant, bandwidth, grain, brightness, breath,
          consLevel, consTime, codaLevel, diphthong, glide, voices,
          detune, width, vibRate, vibDepth, velSens;
};
//        eng form  bw grain bright breath consL consT codaL diph glide voi det width vibR  vibD velS
const FactoryPresetValues factoryPresets[14] = {
    { 0,   0, 100, 50, 50, 20,  0, 100,  0, 70, 60, 3, 12, 60, 5.5f, 25, 70 }, // 001 FOF Choir (default)
    { 0,  10,  90, 55, 60, 15,  0, 100,  0, 80, 80, 1,  0, 20, 5.8f, 45, 80 }, // 002 Soprano Solo
    { 0,  -5, 110, 40, 45, 35, -2, 110, -2, 60, 90, 4, 18, 90, 5.2f, 30, 60 }, // 003 Cathedral Choir
    { 1,   0, 100, 50, 50, 15,  0, 100,  0, 70, 60, 3, 12, 60, 5.5f, 25, 70 }, // 004 VOSIM Choir
    { 1,  -5,  80, 65, 55,  5, -6,  90, -6, 50, 40, 2,  6, 40, 5.5f, 10, 60 }, // 005 VOSIM Organ Voice
    { 2,   0, 100, 50, 55, 20,  0, 100,  0, 70, 60, 3, 12, 60, 5.5f, 25, 70 }, // 006 PAF Choir
    { 2,   8,  90, 60, 65, 12,  0, 100,  0, 80, 70, 1,  0, 20, 5.8f, 40, 80 }, // 007 PAF Solo
    { 0,  35, 100, 55, 65, 25,  2, 100,  2, 80, 50, 3, 14, 60, 6.0f, 30, 70 }, // 008 Child Choir
    { 0, -30, 110, 45, 35, 12, -2, 110, -2, 60, 80, 3, 10, 55, 5.0f, 20, 70 }, // 009 Deep Choir
    { 0,   5, 120, 35, 40, 85, -4, 110, -4, 70, 70, 3, 12, 70, 5.5f, 15, 60 }, // 010 Whisper Choir
    { 0,  12,  90, 80, 90, 18,  2,  95,  2, 80, 50, 3, 12, 65, 5.6f, 25, 75 }, // 011 Bright Choir
    { 0, -12, 150, 30, 20, 15, -3, 110, -3, 60, 80, 4, 14, 70, 5.2f, 25, 65 }, // 012 Dark Choir
    { 0,   0,  95, 55, 60, 15,  4, 120,  4, 80, 50, 3, 10, 55, 5.5f, 20, 75 }, // 013 Clear Diction
    { 0,   0, 110, 40, 45, 25, -6,  90, -6, 60, 80, 3, 14, 70, 5.5f, 30, 65 }, // 014 Soft Diction
};
} // namespace

void ReviChoirENAudioProcessor::applyFactoryPreset (int index)
{
    const auto& pr = factoryPresets[juce::jlimit (0, 13, index)];
    const float values[17] = { pr.engine, pr.formant, pr.bandwidth,
        pr.grain, pr.brightness, pr.breath, pr.consLevel, pr.consTime,
        pr.codaLevel, pr.diphthong, pr.glide, pr.voices, pr.detune,
        pr.width, pr.vibRate, pr.vibDepth, pr.velSens };
    for (int i = 0; i < 17; ++i)
        setParameterValue (snapIDs[i], values[i]);
}

keisoplug::ParameterSnapshot
ReviChoirENAudioProcessor::getFactoryPresetReference (int index) const
{
    keisoplug::ParameterSnapshot s;
    s.initialised = true;
    const auto& pr = factoryPresets[juce::jlimit (0, 13, index)];
    const float values[17] = { pr.engine, pr.formant, pr.bandwidth,
        pr.grain, pr.brightness, pr.breath, pr.consLevel, pr.consTime,
        pr.codaLevel, pr.diphthong, pr.glide, pr.voices, pr.detune,
        pr.width, pr.vibRate, pr.vibDepth, pr.velSens };
    for (int i = 0; i < 17; ++i)
        s.values[snapIDs[i]] = values[i];
    return s;
}

bool ReviChoirENAudioProcessor::getUserPresetReference (
    const juce::String& name,
    keisoplug::ParameterSnapshot& outReference) const
{
    return keisoplug::loadUserPreset (name, outReference);
}

bool ReviChoirENAudioProcessor::currentSettingsMatchReference (
    const keisoplug::ParameterSnapshot& reference) const
{
    if (! reference.initialised)
        return true;
    for (const auto& [id, value] : reference.values)
    {
        // Output, the preset selector and (v1.10.0) the
        // Portamento / Mono / Auto Split switches are
        // outside presets, so changing them alone never
        // marks a preset as modified. The switch entries
        // can still appear here from a user preset file
        // saved by an older version.
        if (id == outputParameterID || id == presetParameterID
            || id == portamentoParameterID || id == monoParameterID
            || id == autoSplitParameterID)
            continue;
        auto* param = apvts.getParameter (id);
        if (param == nullptr)
            continue;
        // Normalised space: one tolerance covers every range;
        // 1e-4 is far below the smallest parameter step yet far
        // above float round-trip error through state restore.
        if (std::abs (param->getValue() - param->convertTo0to1 (value)) > 1.0e-4f)
            return false;
    }
    return true;
}

// MIDI program change -> preset (SPEC 4.4). processBlock (audio
// thread) only records the number and triggers this; the change
// itself happens here on the message thread. PC 0..13 = factory
// presets, PC 14.. = user presets in menu (name-sorted) order.
// Out-of-range PCs are ignored.
void ReviChoirENAudioProcessor::applyPendingProgramChange()
{
    const int prog = pendingProgram.exchange (-1);
    const int numFactory = factoryPresetNames().size();
    if (prog < 0)
        return;
    if (prog < numFactory)
    {
        clearCurrentUserPresetName();
        setParameterValue (presetParameterID, (float) prog);
        requestPresetReapply (prog);
        presetDisplayVersion.fetch_add (1);
        return;
    }
    const auto userNames = getUserPresetNames();
    const int userIndex = prog - numFactory;
    if (userIndex < userNames.size())
        loadUserPreset (userNames[userIndex]);
}

keisoplug::ChoirParams ReviChoirENAudioProcessor::readChoirParams()
{
    keisoplug::ChoirParams cp;
    auto get = [this] (int i) { return rawParams[(size_t) i]->load(); };
    cp.engine = (int) get (0);
    cp.formantPct = get (1);
    cp.bandwidthPct = get (2);
    cp.grain = get (3);
    cp.brightness = get (4);
    cp.breathPct = get (5);
    cp.consonantLevelDb = get (6);
    cp.consonantTimePct = get (7);
    cp.codaLevelDb = get (8);
    cp.diphthongPct = get (9);
    cp.glideMs = get (10);
    cp.voices = (int) get (11);
    cp.detuneCents = get (12);
    cp.widthPct = get (13);
    cp.vibratoRateHz = get (14);
    cp.vibratoDepthCents = get (15);
    cp.velSensPct = get (16);
    cp.outputDb = get (17);
    cp.portamento = get (18) > 0.5f;
    cp.mono = get (19) > 0.5f;
    return cp;
}

void ReviChoirENAudioProcessor::handleMidiMessage (const juce::MidiMessage& msg)
{
    using keisoplug::Cons;
    if (msg.isNoteOn())
    {
        const int note = msg.getNoteNumber();
        if (note >= 48)
            handleLyricNoteOn (note, msg.getFloatVelocity());
        // Notes below 48 were the retired keyswitch selectors;
        // they are ignored in lyrics mode.
    }
    else if (msg.isNoteOff())
    {
        const int note = msg.getNoteNumber();
        if (note >= 48)
        {
            bool sounding = true; // unknown note: old behaviour
            bool wasLastSounding = false;
            for (int i = 0; i < heldLyricCount; ++i)
                if (heldLyricNotes[i] == note)
                {
                    sounding = heldLyricKinds[i] == HeldKind::Sounding;
                    wasLastSounding = sounding;
                    for (int j = i + 1; j < heldLyricCount; ++j)
                        if (heldLyricKinds[j] == HeldKind::Sounding)
                            wasLastSounding = false;
                    for (int j = i + 1; j < heldLyricCount; ++j)
                    {
                        heldLyricNotes[j - 1] = heldLyricNotes[j];
                        heldLyricKinds[j - 1] = heldLyricKinds[j];
                        heldLyricVels[j - 1] = heldLyricVels[j];
                    }
                    --heldLyricCount;
                    break;
                }
            if (heldLyricCount == 0)
                lastNoteOffSample = sampleCounter;
            // Silent / already-released notes own no voice:
            // releasing one must not cut a sounding note that
            // happens to share the pitch.
            if (sounding)
            {
                // Mono note-off return (v1.8.0): releasing
                // the current note while an earlier note is
                // still held returns the pitch to that note
                // (last-note-priority stack), without
                // advancing the syllable. Releasing a
                // non-current stack note changes nothing.
                int returnNote = -1;
                float returnVel = 0.9f;
                if (wasLastSounding
                    && rawParams[19]->load() > 0.5f)
                    for (int i = heldLyricCount - 1; i >= 0; --i)
                        if (heldLyricKinds[i] == HeldKind::Sounding)
                        {
                            returnNote = heldLyricNotes[i];
                            returnVel = heldLyricVels[i];
                            break;
                        }
                if (returnNote >= 0)
                    dsp.monoReturnToNote (returnNote, returnVel);
                else if (wasLastSounding
                         || rawParams[19]->load() <= 0.5f)
                    dsp.noteOff (note);
            }
        }
    }
    else if (msg.isPitchWheel())
    {
        const float semis = ((float) msg.getPitchWheelValue() - 8192.0f) / 8192.0f * 2.0f;
        dsp.setPitchBendSemitones (semis);
    }
    else if (msg.isProgramChange())
    {
        pendingProgram.store (msg.getProgramChangeNumber());
        triggerAsyncUpdate();
    }
    else if (msg.isController())
    {
        const int cc = msg.getControllerNumber();
        const int value = msg.getControllerValue();
        switch (cc)
        {
            case 1:  dsp.setModWheel ((float) value / 127.0f); break;
            case 11: dsp.setExpression ((float) value / 127.0f); break;
            case 120: case 123: // all sound off / all notes off
                dsp.panic();
                break;
            default:
                // Assigned CCs (CC20-32, CC74) write the parameter
                // itself, so the GUI knob follows and the preset
                // " *" indicator sees the change, exactly like
                // CC74 did before. All assigned ranges are linear,
                // so the normalised value is value/127. The DSP
                // smooths the sounding-voice parameters (~5 ms),
                // so stepped CCs do not zipper.
                if (auto* param = ccParams[(size_t) cc])
                    param->setValueNotifyingHost ((float) value / 127.0f);
                break;
        }
    }
}


// --- Lyrics mode -------------------------------------------------
void ReviChoirENAudioProcessor::setLyricsText (const juce::String& text)
{
    bool changed = false;
    {
        const juce::ScopedLock lock (lyricsLock);
        changed = lyricsText != text;
        lyricsText = text;
        parsedLyrics = std::make_shared<const keisoplug::ParsedLyrics> (
            keisoplug::parseLyrics (text));
        parsedLyricsAutoSplit =
            std::make_shared<const keisoplug::ParsedLyrics> (
                keisoplug::parseLyrics (text, true));
    }
    lyricLineIndex.store (0);
    lyricSyllableIndex.store (0);
    lyricSyncPending.store (true); // re-anchor at next note
    lyricSyncCaptured.store (false);
    lyricWaitUntilBarIndex.store (-9999);
    lyricGapSkipArmed.store (false);
    lyricBeyondLyrics.store (false);
    afterLyricsIndex = 0;
    if (changed && ! restoringState)
        updateHostDisplay (ChangeDetails {}
                               .withNonParameterStateChanged (true));
}
juce::String ReviChoirENAudioProcessor::getLyricsText() const
{
    const juce::ScopedLock lock (lyricsLock);
    return lyricsText;
}
void ReviChoirENAudioProcessor::setLyricsStartBar (int bar)
{
    const int clamped = juce::jlimit (1, 999, bar);
    const bool changed = lyricsStartBar.exchange (clamped) != clamped;
    lyricLineIndex.store (0);
    lyricSyllableIndex.store (0);
    lyricSyncPending.store (true);
    lyricSyncCaptured.store (false);
    lyricWaitUntilBarIndex.store (-9999);
    lyricGapSkipArmed.store (false);
    lyricBeyondLyrics.store (false);
    afterLyricsIndex = 0;
    if (changed && ! restoringState)
        updateHostDisplay (ChangeDetails {}
                               .withNonParameterStateChanged (true));
}
void ReviChoirENAudioProcessor::setAfterLyricsMode (
    keisoplug::AfterLyricsMode mode)
{
    const bool changed = afterLyricsMode.exchange ((int) mode)
                         != (int) mode;
    // No position reset: the next note simply follows the
    // new mode (a beyond-lyrics position wraps in Loop,
    // sings the after behaviour otherwise).
    if (changed && ! restoringState)
        updateHostDisplay (ChangeDetails {}
                               .withNonParameterStateChanged (true));
}
void ReviChoirENAudioProcessor::setLyricsFilePath (
    const juce::String& path)
{
    bool changed = false;
    {
        const juce::ScopedLock lock (lyricsLock);
        changed = lyricsFilePath != path;
        lyricsFilePath = path;
    }
    if (changed && ! restoringState)
        updateHostDisplay (ChangeDetails {}
                               .withNonParameterStateChanged (true));
}
juce::String ReviChoirENAudioProcessor::getLyricsFilePath() const
{
    const juce::ScopedLock lock (lyricsLock);
    return lyricsFilePath;
}
juce::String ReviChoirENAudioProcessor::getCurrentLyricDisplay() const
{
    const juce::ScopedLock lock (lyricDisplayLock);
    return currentLyricDisplay;
}
juce::String ReviChoirENAudioProcessor::getDebugLastSungWord() const
{
    const juce::ScopedLock lock (lyricDisplayLock);
    return lastSungWord;
}
juce::StringArray ReviChoirENAudioProcessor::getUnknownLyricWords() const
{
    auto parsed = parsedLyricsSnapshot();
    return parsed != nullptr ? parsed->unknownWords : juce::StringArray {};
}
std::shared_ptr<const keisoplug::ParsedLyrics>
ReviChoirENAudioProcessor::parsedLyricsSnapshot() const
{
    const juce::ScopedLock lock (lyricsLock);
    // Auto Split (v1.9.0): pick the matching parse. The
    // raw parameter pointer is set in the constructor
    // before any snapshot can be taken.
    if (rawParams[20] != nullptr && rawParams[20]->load() > 0.5f
        && parsedLyricsAutoSplit != nullptr)
        return parsedLyricsAutoSplit;
    return parsedLyrics;
}
void ReviChoirENAudioProcessor::setTransportOverride (double ppq, int num,
                                                      int den, bool playing,
                                                      double bpm)
{
    transportOverridePpq.store (ppq);
    transportOverrideNumerator.store (juce::jmax (1, num));
    transportOverrideDenominator.store (juce::jmax (1, den));
    transportOverridePlaying.store (playing);
    transportOverrideBpm.store (bpm);
    transportOverrideSet.store (true);
}

void ReviChoirENAudioProcessor::updateTransportForBlock()
{
    bool known = false;
    double ppq = 0.0, beatsPerBar = 4.0, bpm = 120.0;
    bool playing = false;
    if (auto* playHead = getPlayHead())
    {
        if (auto position = playHead->getPosition())
        {
            if (auto ppqPos = position->getPpqPosition())
            {
                known = true;
                ppq = *ppqPos;
                playing = position->getIsPlaying();
                if (auto sig = position->getTimeSignature())
                    beatsPerBar = (double) sig->numerator * 4.0
                                  / (double) juce::jmax (1, sig->denominator);
                if (auto hostBpm = position->getBpm())
                    bpm = *hostBpm;
            }
        }
    }
    if (! known && transportOverrideSet.load())
    {
        known = true;
        ppq = transportOverridePpq.load();
        playing = transportOverridePlaying.load();
        beatsPerBar = (double) transportOverrideNumerator.load() * 4.0
                      / (double) transportOverrideDenominator.load();
        bpm = transportOverrideBpm.load();
    }
    if (known)
    {
        // Sync rule only: on a discontinuous transport jump
        // (playback start, loop fold-back, seek either way) the
        // next note re-anchors to its bar's line head. During
        // continuous playback the syllable stream carries over
        // bar lines and is never reset here. A ppq step over
        // one beat between blocks cannot be normal playback
        // (a 512-sample block is ~0.02 beats at 120 BPM).
        if ((playing && ! lastTransportPlaying)
            || ppq < lastTransportPpq - 0.01
            || ppq > lastTransportPpq + 1.0)
        {
            lyricSyncPending.store (true);
            lyricGapSkipArmed.store (false);
            // A fresh sync is a fresh articulation (v1.4.1):
            // the sample counter does not advance while the
            // host is stopped, so a silent articulation from
            // before the stop could otherwise swallow the
            // first note after the restart as a chord join.
            lastArticulationSample = -1000000000;
            lastArticulationSilent = false;
            // Mid-bar start (v1.4.0): capture where the sync
            // landed. If playback starts (or a loop/seek
            // lands) in the middle of a bar, notes stay
            // silent until the next bar head; starting at
            // the bar head sings at once even when the first
            // note is later in the bar (pickup). A jump while
            // stopped does not wait: pressing play re-captures
            // on the playing edge.
            lyricSyncCaptured.store (true);
            lyricWaitUntilBarIndex.store (
                playing && keisoplug::lyricMidBarStart (ppq, beatsPerBar)
                    ? keisoplug::lyricBarIndex (ppq, beatsPerBar) + 1
                    : -9999);
        }
        lastTransportPpq = ppq;
        lastTransportPlaying = playing;
    }
    transportKnown = known;
    transportPpq = ppq;
    transportBeatsPerBar = juce::jmax (0.25, beatsPerBar);
    transportBpm = bpm > 0.0 ? bpm : 120.0;
    transportPlaying = playing;
    followTransportKnown.store (known);
    followTransportPlaying.store (playing);
    followTransportPpq.store (ppq);
    followBeatsPerBar.store (transportBeatsPerBar);
}

void ReviChoirENAudioProcessor::singSilentNote (
    int note, const juce::String& display, const juce::String& word)
{
    // The note does not sound (Silence after-lyrics mode,
    // or waiting for the next bar after a mid-bar start).
    // Any lyric note still sounding is released (its pending
    // coda still sings, as at a normal note-off, then
    // silence), and this note is held as Silent so a chord
    // join stays silent and its note-off releases nothing.
    for (int i = 0; i < heldLyricCount; ++i)
        if (heldLyricKinds[i] == HeldKind::Sounding)
        {
            dsp.noteOff (heldLyricNotes[i]);
            heldLyricKinds[i] = HeldKind::Released;
        }
    if (retriggeredSoundingNote >= 0)
    {
        dsp.noteOff (retriggeredSoundingNote);
        retriggeredSoundingNote = -1;
    }
    if (heldLyricCount < 32)
    {
        heldLyricNotes[heldLyricCount] = note;
        heldLyricKinds[heldLyricCount] = HeldKind::Silent;
        ++heldLyricCount;
    }
    lastArticulationSample = sampleCounter;
    lastArticulationSilent = true;
    const juce::ScopedLock lock (lyricDisplayLock);
    lastSungWord = word;
    currentLyricDisplay = display;
}

void ReviChoirENAudioProcessor::singAfterLyricsNote (int note,
                                                     float velocity,
                                                     int lastSection)
{
    const auto mode = getAfterLyricsMode();
    const std::int64_t now = sampleCounter;
    // Stay beyond the lyrics until a sync/seek/loop lands
    // back inside (or the mode switches to Loop). Without
    // this, the exhausted stream position normalises back
    // to the first syllable on the next note.
    lyricBeyondLyrics.store (true);
    lyricLineIndex.store (juce::jmax (0, lastSection));
    lyricGapSkipArmed.store (false);
    lastArticulationSample = now;
    if (transportKnown)
        lyricLastNoteBarIndex = (int) std::floor (
            transportPpq / transportBeatsPerBar + 1.0e-6);
    auto addHeld = [this, note, velocity] (HeldKind kind)
    {
        if (heldLyricCount < 32)
        {
            heldLyricNotes[heldLyricCount] = note;
            heldLyricKinds[heldLyricCount] = kind;
            heldLyricVels[heldLyricCount] = velocity;
            ++heldLyricCount;
        }
    };
    if (mode == keisoplug::AfterLyricsMode::Silence)
    {
        singSilentNote (note, "After lyrics: silence", "(silence)");
        return;
    }
    const auto syl = keisoplug::afterLyricsSyllable (mode,
                                                     afterLyricsIndex);
    ++afterLyricsIndex;
    keisoplug::PluginDSP::SungSyllable sung;
    sung.onset = syl.onset;
    sung.onsetCount = syl.onsetCount;
    sung.vowel = syl.vowel;
    sung.coda = syl.coda;
    sung.codaCount = syl.codaCount;
    sung.glide = syl.glide;
    dsp.noteOnSyllable (note, velocity, sung);
    addHeld (HeldKind::Sounding);
    lastArticulationSilent = false;
    sungSyllableCount.fetch_add (1);
    juce::String ipa;
    for (int i = 0; i < syl.onsetCount; ++i)
        ipa += keisoplug::consonantIPA (syl.onset[(size_t) i]);
    ipa += keisoplug::vowelIPA (syl.vowel);
    const juce::ScopedLock lock (lyricDisplayLock);
    lastSungWord = syl.word;
    currentLyricDisplay = "After lyrics: " + syl.word
                          + "  (" + ipa + ")";
}

void ReviChoirENAudioProcessor::handleLyricNoteOn (int note, float velocity)
{
    const std::int64_t now = sampleCounter;
    // Same pitch still held: a retrigger, not a chord addition.
    retriggeredSoundingNote = -1;
    for (int i = 0; i < heldLyricCount; ++i)
        if (heldLyricNotes[i] == note)
        {
            if (heldLyricKinds[i] == HeldKind::Sounding)
                retriggeredSoundingNote = note;
            for (int j = i + 1; j < heldLyricCount; ++j)
            {
                heldLyricNotes[j - 1] = heldLyricNotes[j];
                heldLyricKinds[j - 1] = heldLyricKinds[j];
                heldLyricVels[j - 1] = heldLyricVels[j];
            }
            --heldLyricCount;
            break;
        }
    auto addHeld = [this, note, velocity] (HeldKind kind = HeldKind::Sounding)
    {
        if (heldLyricCount < 32)
        {
            heldLyricNotes[heldLyricCount] = note;
            heldLyricKinds[heldLyricCount] = kind;
            heldLyricVels[heldLyricCount] = velocity;
            ++heldLyricCount;
        }
    };
    // The note's own ppq (v1.4.1): block ppq plus the
    // note's sample offset inside the block, converted at
    // the host tempo. Judging by the block ppq alone filed
    // a bar-head note in a block starting just before the
    // bar head under the previous bar, and that bar's wait
    // / empty-line state silenced the first note of a
    // bar-head playback start.
    const double notePpq = keisoplug::lyricNotePpq (
        transportPpq,
        (int) juce::jmax<std::int64_t> (
            0, now - currentBlockStartSample),
        currentSampleRate, transportBpm);
    // Chord: notes arriving together sing the same syllable
    // (and stay silent together after a Silence note). The
    // first note at/after the mid-bar-start wait target is
    // not a chord join even if a silent wait note is held.
    const bool waitTargetReached = transportKnown
        && lyricWaitUntilBarIndex.load() != -9999
        && keisoplug::lyricNoteBarIndex (notePpq,
                                         transportBeatsPerBar)
               >= lyricWaitUntilBarIndex.load();
    if (heldLyricCount > 0 && ! waitTargetReached
        && now - lastArticulationSample <= (std::int64_t) (0.030 * currentSampleRate))
    {
        if (lastArticulationSilent)
            addHeld (HeldKind::Silent);
        else
        {
            dsp.joinNote (note, velocity);
            addHeld();
        }
        return;
    }

    auto parsed = parsedLyricsSnapshot();
    if (parsed == nullptr || parsed->lines.empty())
    {
        dsp.noteOnMelisma (note, velocity);
        lastArticulationSilent = false;
        addHeld();
        return;
    }
    const int numLines = (int) parsed->lines.size();
    const auto afterMode = getAfterLyricsMode();
    const bool loopAfter = afterMode == keisoplug::AfterLyricsMode::Loop;
    int totalSyllables = 0;
    for (const auto& l : parsed->lines)
        totalSyllables += (int) l.syllables.size();
    int lineIndex = lyricLineIndex.load();
    int syllableIndex = lyricSyllableIndex.load();
    const int barIndex = transportKnown
        ? keisoplug::lyricNoteBarIndex (notePpq,
                                        transportBeatsPerBar)
        : -9999;
    // A same-pitch retrigger (the usual coda-fragment
    // note) removed its own held entry above; the note
    // was sounding until this instant, so it is not a
    // gap. Without this, cluster fragments (nd/d/tch)
    // were skipped whenever the last all-notes-off was
    // over 300 ms ago (found v1.11.0).
    const bool gapOver300 = heldLyricCount == 0
        && retriggeredSoundingNote < 0 && lastNoteOffSample >= 0
        && now - lastNoteOffSample
               > (std::int64_t) (0.300 * currentSampleRate);

    // Mid-bar start wait (v1.4.0): a sync that landed in
    // the middle of a bar (playback start / loop fold-back /
    // seek, captured in updateTransportForBlock) keeps
    // notes silent - no melisma vowel either - until the
    // next bar head, where the sync below anchors to that
    // bar's line. A lyrics/start-bar edit during
    // playback has no captured position, so it is judged
    // from the current position the same way. Sync stays
    // pending while waiting; a note held across the bar
    // head does not start singing until re-struck.
    if (lyricSyncPending.load() && transportKnown && transportPlaying)
    {
        int waitUntil = lyricWaitUntilBarIndex.load();
        if (waitUntil == -9999 && ! lyricSyncCaptured.load()
            && keisoplug::lyricMidBarStart (notePpq,
                                            transportBeatsPerBar))
        {
            waitUntil = barIndex + 1;
            lyricWaitUntilBarIndex.store (waitUntil);
        }
        if (waitUntil != -9999 && barIndex < waitUntil)
        {
            singSilentNote (note, "Waiting for next bar", "(waiting)");
            lyricLastNoteBarIndex = barIndex;
            return;
        }
        if (waitUntil != -9999)
            lyricWaitUntilBarIndex.store (-9999);
    }

    if (totalSyllables == 0)
    {
        // No lyrics at all counts as already past the end
        // (Loop keeps the old plain-melisma behaviour).
        if (loopAfter)
        {
            dsp.noteOnMelisma (note, velocity);
            lastArticulationSample = now;
            lastArticulationSilent = false;
            addHeld();
        }
        else
            singAfterLyricsNote (note, velocity, numLines - 1);
        return;
    }

    // One line = one bar (v1.4.0): the line for a bar is
    // simply its offset from the start bar. Anchoring to an
    // empty line (sync landing there) starts at the head of
    // the previous lyric line, whose leftover syllables that
    // empty bar exists to carry; with no previous lyric line
    // (intro empty lines) the position stays on the empty
    // line and notes wait silently until a lyric line.
    auto lineHasSyllables = [&] (int li)
    {
        return li >= 0 && li < numLines
            && ! parsed->lines[(size_t) li].syllables.empty();
    };
    auto anchorLineForBar = [&] (int lineForBar)
    {
        if (lineHasSyllables (lineForBar))
            return lineForBar;
        for (int li = lineForBar - 1; li >= 0; --li)
            if (lineHasSyllables (li))
                return li;
        return lineForBar;
    };

    // Sync rule (only on discontinuous transport jumps, flagged
    // by updateTransportForBlock, or after a lyrics/start-bar
    // edit): re-anchor to the current bar's line head. A
    // mid-bar landing waits for the next bar head first
    // (above); which note of the bar it is, is not
    // estimated. Before the start bar sync stays pending.
    if (lyricSyncPending.load() && transportKnown)
    {
        const int lineForBar = barIndex - (lyricsStartBar.load() - 1);
        if (lineForBar < 0)
        {
            if (sungSyllableCount.load() == 0)
                singSilentNote (note, "Before start bar", "(silence)");
            else
            {
                dsp.noteOnMelisma (note, velocity);
                lastArticulationSample = now;
                lastArticulationSilent = false;
                addHeld();
            }
            return;
        }
        // Starting playback past the last line: non-Loop
        // modes sing the after-lyrics behaviour instead of
        // wrapping to the first lyric (v1.3.0). Trailing
        // empty lines are real carry-over bars, so they are
        // inside the lyrics range here.
        if (! loopAfter && lineForBar >= numLines)
        {
            lyricSyncPending.store (false);
            lyricSyncCaptured.store (false);
            lyricBeyondLyrics.store (true);
            lyricExhaustedBarIndex = -9999;
            lyricLastNoteBarIndex = barIndex;
            singAfterLyricsNote (note, velocity, numLines - 1);
            return;
        }
        lyricBeyondLyrics.store (false);
        afterLyricsIndex = 0;
        lineIndex = anchorLineForBar (loopAfter
                                          ? lineForBar % numLines
                                          : lineForBar);
        syllableIndex = 0;
        lyricSyncPending.store (false);
        lyricSyncCaptured.store (false);
        lyricGapSkipArmed.store (false);
        lyricExhaustedBarIndex = -9999;
        lyricLastNoteBarIndex = barIndex;
    }
    else if (transportKnown && transportPlaying
             && lyricLastNoteBarIndex != -9999
             && barIndex != lyricLastNoteBarIndex)
    {
        // Bar head crossed during continuous playback. A bar
        // whose line has lyrics always starts at that line's
        // first syllable, discarding any leftover. An empty
        // line's bar keeps the stream position, so leftover
        // syllables carry over. Past the last line, Loop
        // wraps to the first line; the other modes switch to
        // the after-lyrics behaviour and stay there until a
        // sync lands back inside (v1.3.0).
        const int lineForBar = barIndex - (lyricsStartBar.load() - 1);
        if (! loopAfter && lineForBar >= numLines)
        {
            lyricBeyondLyrics.store (true);
            lyricExhaustedBarIndex = -9999;
            singAfterLyricsNote (note, velocity, numLines - 1);
            return;
        }
        if (lineForBar >= 0)
        {
            const int target = loopAfter ? lineForBar % numLines
                                         : lineForBar;
            lyricBeyondLyrics.store (false);
            afterLyricsIndex = 0;
            if (lineHasSyllables (target))
            {
                lineIndex = target;
                syllableIndex = 0;
                lyricGapSkipArmed.store (false);
                lyricExhaustedBarIndex = -9999;
            }
            // Empty line: keep (lineIndex, syllableIndex) so
            // the leftover syllables sing in this bar.
        }
    }
    else if (lyricSyncPending.load())
    {
        // No transport: start from the stream head.
        lyricBeyondLyrics.store (false);
        afterLyricsIndex = 0;
        lineIndex = 0;
        syllableIndex = 0;
        lyricSyncPending.store (false);
        lyricSyncCaptured.store (false);
        lyricWaitUntilBarIndex.store (-9999);
        lyricGapSkipArmed.store (false);
        lyricExhaustedBarIndex = -9999;
    }

    // Already past the lyrics (continuous playback beyond
    // the last line, or the mode was switched while
    // there): every note follows the after-lyrics mode.
    // Switching to Loop here wraps to the first syllable.
    if (lyricBeyondLyrics.load())
    {
        if (! loopAfter)
        {
            singAfterLyricsNote (note, velocity, numLines - 1);
            return;
        }
        lyricBeyondLyrics.store (false);
        lineIndex = 0;
        syllableIndex = 0;
        lyricGapSkipArmed.store (false);
        lyricExhaustedBarIndex = -9999;
    }

    // Stream helpers. Position (line, syllable) is the next
    // syllable to sing. During playback it never advances
    // into a later line on its own: a line's leftover
    // syllables sing in the following empty line's bar, and
    // the bar-head alignment above resets to a lyric line's
    // head. Without transport (or stopped, keyboard check)
    // the stream simply flows line by line.
    auto syllableAt = [&] (int li, int si) -> const keisoplug::LyricSyllable*
    {
        if (li < 0 || li >= numLines)
            return nullptr;
        const auto& v = parsed->lines[(size_t) li].syllables;
        return si >= 0 && si < (int) v.size() ? &v[(size_t) si] : nullptr;
    };
    // Whether a syllable is ready at the current position.
    // During playback the position stays put at a line end
    // (extra notes melisma / wait for the bar head, where
    // alignment decides); otherwise it advances past empty
    // lines and line ends. Returns false when exhausted.
    auto normalize = [&] () -> bool
    {
        int guard = 0;
        while (guard++ <= numLines)
        {
            if (lineIndex >= numLines)
                return false;
            if (syllableIndex
                < (int) parsed->lines[(size_t) lineIndex].syllables.size())
                return true;
            if (transportKnown && transportPlaying)
                return false; // line done: wait for the bar head
            ++lineIndex;
            syllableIndex = 0;
        }
        return false;
    };
    auto advanceOne = [&]
    {
        ++syllableIndex;
        normalize();
    };
    // Same word across a line break: same line + word index, or
    // a hyphen continuation ("A-" -> "-ma-zing").
    auto sameWord = [] (const keisoplug::LyricSyllable& a, int lineA,
                        const keisoplug::LyricSyllable& b, int lineB)
    {
        if (lineA == lineB && a.wordIndex == b.wordIndex)
            return true;
        return a.word.endsWithChar ('-') || b.word.startsWithChar ('-');
    };

    if (! normalize())
    {
        // No syllable ready. During playback, extra notes
        // are melisma until the bar head (unchanged in every
        // mode; past the last line the bar-head handling
        // above switches to the after-lyrics behaviour) -
        // or silent when nothing has sung yet (intro empty
        // lines), so an intro does not hum a plain vowel.
        // Otherwise Loop keeps the old rule (melisma in the
        // same phrase, wrap after a >300 ms gap or in a
        // later bar) and the other modes sing the
        // after-lyrics behaviour from the first note past
        // the end (v1.3.0).
        const bool laterBar = transportKnown
            && lyricExhaustedBarIndex != -9999
            && barIndex > lyricExhaustedBarIndex;
        if (transportKnown && transportPlaying)
        {
            lyricLineIndex.store (lineIndex);
            lyricSyllableIndex.store (syllableIndex);
            lyricLastNoteBarIndex = barIndex;
            if (sungSyllableCount.load() == 0)
                singSilentNote (note, "Empty line", "(silence)");
            else
            {
                dsp.noteOnMelisma (note, velocity);
                lastArticulationSample = now;
                lastArticulationSilent = false;
                addHeld();
            }
            return;
        }
        if (! loopAfter)
        {
            lyricSyllableIndex.store (syllableIndex);
            singAfterLyricsNote (note, velocity, numLines - 1);
            return;
        }
        if (gapOver300 || laterBar)
        {
            lineIndex = 0;
            syllableIndex = 0;
            lyricExhaustedBarIndex = -9999;
            normalize();
        }
        else
        {
            if (lyricExhaustedBarIndex == -9999)
                lyricExhaustedBarIndex = barIndex;
            dsp.noteOnMelisma (note, velocity);
            lyricLineIndex.store (lineIndex);
            lyricSyllableIndex.store (syllableIndex);
            lastArticulationSample = now;
            lastArticulationSilent = false;
            addHeld();
            return;
        }
    }

    // A gap of more than 300 ms since the last note-off skips
    // the rest of the current word (user rule): the next note
    // starts the next word even if syllables remain. The word
    // may continue across a line break (hyphen split). This
    // runs after the bar-head alignment and gap-skip is
    // disarmed by every alignment/sync, so it can never
    // skip into a line whose head reset just happened; at a
    // line end during playback it only reaches the melisma
    // path below, never the next line early.
    if (gapOver300 && lyricGapSkipArmed.load())
    {
        // Previous stream syllable (the one just sung).
        int prevLine = lineIndex, prevSyl = syllableIndex - 1;
        while (prevSyl < 0 && prevLine > 0)
        {
            --prevLine;
            prevSyl = (int) parsed->lines[(size_t) prevLine].syllables.size() - 1;
        }
        const auto* prev = syllableAt (prevLine, prevSyl);
        const auto* next = syllableAt (lineIndex, syllableIndex);
        if (prev != nullptr && next != nullptr
            && sameWord (*prev, prevLine, *next, lineIndex))
        {
            const int wordLine = lineIndex;
            const auto wordSyl = *next;
            while (true)
            {
                const auto* cur = syllableAt (lineIndex, syllableIndex);
                if (cur == nullptr
                    || ! sameWord (wordSyl, wordLine, *cur, lineIndex))
                    break;
                advanceOne();
            }
            if (! normalize()
                && ! (transportKnown && transportPlaying))
            {
                if (! loopAfter)
                {
                    // Skipped past the end: after-lyrics mode.
                    lyricSyllableIndex.store (syllableIndex);
                    singAfterLyricsNote (note, velocity, numLines - 1);
                    return;
                }
                // Skipped past the end: wrap to the first word.
                lineIndex = 0;
                syllableIndex = 0;
                normalize();
            }
        }
    }

    if (syllableAt (lineIndex, syllableIndex) == nullptr)
    {
        // At a line end (gap-skip crossed it): melisma
        // until the bar head aligns to the next line.
        dsp.noteOnMelisma (note, velocity);
        lyricLineIndex.store (lineIndex);
        lyricSyllableIndex.store (syllableIndex);
        if (transportKnown)
            lyricLastNoteBarIndex = barIndex;
        lastArticulationSample = now;
        lastArticulationSilent = false;
        addHeld();
        return;
    }
    const auto& syl = parsed->lines[(size_t) lineIndex]
                          .syllables[(size_t) syllableIndex];
    keisoplug::PluginDSP::SungSyllable sung;
    sung.onset = syl.onset;
    sung.onsetCount = syl.onsetCount;
    sung.vowel = syl.vowel;
    sung.coda = syl.coda;
    sung.codaCount = syl.codaCount;
    sung.glide = syl.glide;
    sung.shortVowel = syl.shortVowel;
    // Stress gain / reduction (v1.11.0) go to the DSP as
    // a direct amplitude scale; velocity itself is left
    // alone so portamento slide time still follows the
    // note velocity exactly.
    sung.gain = syl.gain;
    sung.reduction = syl.reduction;
    dsp.noteOnSyllable (note, velocity, sung);
    lyricLineIndex.store (lineIndex);
    lyricSyllableIndex.store (syllableIndex + 1);
    lyricGapSkipArmed.store (true);
    lastArticulationSilent = false;
    afterLyricsIndex = 0; // re-entering lyrics restarts do-re-mi
    if (transportKnown)
        lyricLastNoteBarIndex = barIndex;
    sungSyllableCount.fetch_add (1);
    lastArticulationSample = now;
    {
        juce::String ipa;
        for (int i = 0; i < syl.onsetCount; ++i)
            ipa += keisoplug::consonantIPA (syl.onset[(size_t) i]);
        ipa += keisoplug::vowelIPA (syl.vowel);
        if (syl.glide == keisoplug::Cons::Y || syl.glide == keisoplug::Cons::W)
            ipa += keisoplug::consonantIPA (syl.glide);
        for (int i = 0; i < syl.codaCount; ++i)
            ipa += keisoplug::consonantIPA (syl.coda[(size_t) i]);
        const juce::ScopedLock lock (lyricDisplayLock);
        lastSungWord = syl.word;
        currentLyricDisplay = "Line " + juce::String (lineIndex + 1)
                              + ": " + syl.word + "  (" + ipa + ")"
                              + (syl.unknown ? "  [unknown]" : "");
    }
    addHeld();
}

void ReviChoirENAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    dsp.setParams (readChoirParams());
    dsp.prepare (sampleRate, samplesPerBlock);
    // Remember the preset that is current at prepare time, so a
    // preset change made before the first processBlock still
    // applies. After a state restore, lastPreset is -1 and the
    // first block only records it, because the APVTS values were
    // restored along with the preset index.
    lastPreset = (int) presetParameter->load();
    heldLyricCount = 0;
    sampleCounter = 0;
    lastNoteOffSample = -1;
    lastArticulationSample = -1000000000;
    lyricLineIndex.store (0);
    lyricSyllableIndex.store (0);
    lyricSyncPending.store (true);
    lyricSyncCaptured.store (false);
    lyricWaitUntilBarIndex.store (-9999);
    lyricGapSkipArmed.store (false);
    lyricBeyondLyrics.store (false);
    afterLyricsIndex = 0;
    lastArticulationSilent = false;
    lyricExhaustedBarIndex = -9999;
    lyricLastNoteBarIndex = -9999;
    lastTransportPlaying = false;
    lastTransportPpq = -1.0e18;
    setLatencySamples (dsp.getLatencySamples());
}

void ReviChoirENAudioProcessor::releaseResources() {}

bool ReviChoirENAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono()
        || out == juce::AudioChannelSet::stereo();
}

void ReviChoirENAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                            juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    applyPresetIfChanged();
    dsp.setParams (readChoirParams());
    dsp.applyPendingSelectionChanges();
    if (panicRequested.exchange (false))
    {
        dsp.panic();
        heldLyricCount = 0;
        lastArticulationSilent = false;
        lastNoteOffSample = -1;
    }
    updateTransportForBlock();

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0)
        return;

    int pos = 0;
    const std::int64_t blockStartSample = sampleCounter;
    currentBlockStartSample = blockStartSample;
    auto renderRange = [&] (int from, int to)
    {
        for (int n = from; n < to; ++n)
        {
            float l, r;
            dsp.processSampleStereo (l, r);
            buffer.setSample (0, n, l);
            if (numChannels > 1)
                buffer.setSample (1, n, r);
        }
    };

    for (const auto metadata : midiMessages)
    {
        const int at = juce::jlimit (0, numSamples, metadata.samplePosition);
        if (at > pos)
        {
            renderRange (pos, at);
            pos = at;
        }
        sampleCounter = blockStartSample + at;
        handleMidiMessage (metadata.getMessage());
        // A CC in this block should be audible in this block.
        dsp.setParams (readChoirParams());
    }
    renderRange (pos, numSamples);
    sampleCounter = blockStartSample + numSamples;
}

juce::AudioProcessorEditor* ReviChoirENAudioProcessor::createEditor()
{
    return new ReviChoirENAudioProcessorEditor (*this);
}

namespace
{
// ABState / LyricsState live OUTSIDE the APVTS tree; they
// are attached only to the copy being serialised. They must
// never be left in the tree handed to apvts.replaceState():
// copyState() would then carry the restored (old) children
// into the next save alongside the fresh ones, the children
// would accumulate on every save/restore cycle, and
// getChildWithName() returns the FIRST match - the oldest
// snapshot. That was the real cause of lyrics reverting to
// the first typed fragment after reopening a song (the
// v1.2.3 host-notification fix was necessary but not
// sufficient). Strip them on both sides, and when reading
// a state that already contains duplicates (saved by an
// older version), take the LAST child: each save appended
// the then-current snapshot, so the last one is newest.
void removeStateChildren (juce::ValueTree& tree)
{
    for (int i = tree.getNumChildren(); --i >= 0;)
    {
        const auto type = tree.getChild (i).getType();
        if (type == juce::Identifier ("ABState")
            || type == juce::Identifier ("LyricsState"))
            tree.removeChild (i, nullptr);
    }
}
juce::ValueTree lastChildWithName (const juce::ValueTree& tree,
                                   const char* name)
{
    for (int i = tree.getNumChildren(); --i >= 0;)
        if (tree.getChild (i).hasType (name))
            return tree.getChild (i);
    return {};
}
} // namespace

void ReviChoirENAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    // Belt and braces (v1.2.3): pull the editor's current
    // text in before serialising, so even an edit whose
    // change notification was somehow missed is saved. The
    // flush only pushes what the user edited since the
    // editor last synced, so it cannot overwrite a state
    // restored after the editor opened (v1.3.0).
    if (auto* editor = dynamic_cast<ReviChoirENAudioProcessorEditor*> (
            getActiveEditor()))
        editor->flushLyricsToProcessor();
    if (auto state = apvts.copyState(); state.isValid())
    {
        removeStateChildren (state); // never duplicate (above)
        juce::ValueTree ab ("ABState");
        ab.setProperty ("activeSlot", activeABSlot, nullptr);
        ab.setProperty ("slotA", keisoplug::snapshotToJSONString (abSlotA), nullptr);
        ab.setProperty ("slotB", keisoplug::snapshotToJSONString (abSlotB), nullptr);
        state.addChild (ab, -1, nullptr);
        juce::ValueTree lyrics ("LyricsState");
        lyrics.setProperty ("text", getLyricsText(), nullptr);
        lyrics.setProperty ("startBar", lyricsStartBar.load(), nullptr);
        lyrics.setProperty ("afterLyrics", afterLyricsMode.load(),
                            nullptr);
        lyrics.setProperty ("lyricsFile", getLyricsFilePath(), nullptr);
        state.addChild (lyrics, -1, nullptr);
        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        copyXmlToBinary (*xml, dest);
    }
}

void ReviChoirENAudioProcessor::setStateInformation (const void* data, int size)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, size));
    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        auto ab = lastChildWithName (tree, "ABState");
        abSlotA = {};
        abSlotB = {};
        activeABSlot = 0;
        if (ab.isValid())
        {
            abSlotA = keisoplug::snapshotFromJSONString (ab.getProperty ("slotA", "").toString());
            abSlotB = keisoplug::snapshotFromJSONString (ab.getProperty ("slotB", "").toString());
            activeABSlot = juce::jlimit (0, 1, (int) ab.getProperty ("activeSlot", 0));
        }
        auto lyrics = lastChildWithName (tree, "LyricsState");
        if (lyrics.isValid())
        {
            restoringState = true;
            setLyricsText (lyrics.getProperty ("text",
                                               keisoplug::defaultLyricsText())
                               .toString());
            setLyricsStartBar ((int) lyrics.getProperty ("startBar", 1));
            // States saved before v1.3.0 have no afterLyrics
            // entry: they read as the default (La la la).
            setAfterLyricsMode (keisoplug::afterLyricsModeFromInt (
                (int) lyrics.getProperty (
                    "afterLyrics",
                    (int) keisoplug::defaultAfterLyricsMode)));
            setLyricsFilePath (lyrics.getProperty ("lyricsFile", "")
                                   .toString());
            restoringState = false;
        }
        // Keep ABState/LyricsState out of the live APVTS
        // tree, or the next copyState() duplicates them.
        removeStateChildren (tree);
        apvts.replaceState (tree);
        lastPreset = -1;
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ReviChoirENAudioProcessor();
}
