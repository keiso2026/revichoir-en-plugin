#pragma once
#include <JuceHeader.h>
#include <array>
#include "ParameterSnapshot.h"
#include "PluginDSP.h"
#include "Lyrics.h"
#include <memory>

// ReviChoir EN processor. Instrument (VSTi): no ON checkbox / bypass,
// no Mix (standing instrument rule). Output and, since v1.10.0,
// the Portamento / Mono / Auto Split switches are excluded from
// factory presets, user presets and A/B snapshots: snapshot
// capture/apply only touches the explicit ID list in the .cpp, so
// entries for them in an older snapshot file are ignored. The
// switches default ON on a fresh instance.
// Program change: the audio thread only records the number, the
// message thread applies it (AsyncUpdater).
class ReviChoirENAudioProcessor final : public juce::AudioProcessor,
                                      private juce::AsyncUpdater
{
public:
    ReviChoirENAudioProcessor();
    ~ReviChoirENAudioProcessor() override;
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.7; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorValueTreeState& getValueTreeState() { return apvts; }

    keisoplug::ParameterSnapshot captureParameterSnapshot();
    void applyParameterSnapshot (const keisoplug::ParameterSnapshot& snapshot);
    int getActiveABSlot() const { return activeABSlot; }
    void setActiveABSlot (int slot);
    void copyABSlotAToB();
    const keisoplug::ParameterSnapshot& getABSlot (int slot) const { return slot == 1 ? abSlotB : abSlotA; }
    juce::StringArray getUserPresetNames() const { return keisoplug::listUserPresetNames(); }
    bool userPresetExists (const juce::String& name) const { return keisoplug::userPresetExists (name); }
    bool saveUserPreset (const juce::String& name);
    bool loadUserPreset (const juce::String& name);
    bool deleteUserPreset (const juce::String& name);
    // Editor preset-menu re-selection: choosing the already-current
    // factory preset must re-apply it (template pattern; the editor
    // half is a plain button trigger + the editor's own PopupMenu).
    void requestPresetReapply (int index) { pendingPresetReapply.store (index); }
    // Preset-modified indicator (v1.0.2, shared template /
    // ReviModal pattern): the editor appends " *" to the preset
    // name while the current settings differ from the loaded
    // preset. The reference getters return the values that
    // preset sets (Output and the preset selector are never
    // part of a reference), and currentSettingsMatchReference()
    // compares live parameters against such a reference in
    // normalised (0..1) space with a small tolerance.
    // Message-thread / editor use only.
    keisoplug::ParameterSnapshot getFactoryPresetReference (int index) const;
    bool getUserPresetReference (const juce::String& name,
                                 keisoplug::ParameterSnapshot& outReference) const;
    bool currentSettingsMatchReference (const keisoplug::ParameterSnapshot& reference) const;
    // Applies a program change recorded by processBlock. Called on
    // the message thread via AsyncUpdater; public for the tests.
    void applyPendingProgramChange();
    // Display name of the loaded user preset ("" = factory preset).
    // presetDisplayVersion bumps whenever it changes so the editor
    // timer can sync after a program change.
    juce::String getCurrentUserPresetName() const { return currentUserPresetName; }
    int getPresetDisplayVersion() const { return presetDisplayVersion.load(); }
    void clearCurrentUserPresetName()
    {
        if (currentUserPresetName.isNotEmpty())
        {
            currentUserPresetName.clear();
            presetDisplayVersion.fetch_add (1);
        }
    }

    // Lyrics mode (v1.1.0): keyswitch phoneme input is retired;
    // melody notes sing syllables from the lyrics text as one
    // continuous stream (lines are a visual grouping, syllables
    // carry over bar lines). "Bar 1 = line 1" is only a sync
    // rule for discontinuous transport jumps. Selector notes
    // below 48 are ignored.
    // Lyrics text / start bar are NON-parameter state: the
    // host only re-saves them if told the state changed.
    // setLyricsText / setLyricsStartBar therefore call
    // updateHostDisplay (nonParameterStateChanged) on every
    // real change (v1.2.3; without it Studio One kept the
    // last captured state and later typing was lost on
    // project save). Suppressed while restoring state.
    void setLyricsText (const juce::String& text);
    juce::String getLyricsText() const;
    void setLyricsStartBar (int bar); // DAW bar of lyrics line 1
    int getLyricsStartBar() const { return lyricsStartBar.load(); }
    // After-lyrics mode (v1.3.0): what notes sing once the
    // lyrics run out (Loop / Silence / La la la / Do re mi,
    // default La la la). Non-parameter state like the text
    // and start bar, with the same host notification; it is
    // deliberately NOT a parameter, so presets and A/B never
    // touch it. Changing it does not reset the lyric
    // position.
    void setAfterLyricsMode (keisoplug::AfterLyricsMode mode);
    keisoplug::AfterLyricsMode getAfterLyricsMode() const
    {
        return keisoplug::afterLyricsModeFromInt (afterLyricsMode.load());
    }
    // Lyrics text file path (v1.3.0): remembered so Save /
    // Reload are one button after the first dialog. The
    // plugin cannot know the DAW song file's folder (no
    // such VST3/AU API), so the user picks the file once.
    // Non-parameter state like the lyrics themselves; if it
    // fails to restore, the buttons simply ask again.
    void setLyricsFilePath (const juce::String& path);
    juce::String getLyricsFilePath() const;
    juce::String getCurrentLyricDisplay() const;
    juce::StringArray getUnknownLyricWords() const;
    // Editor follow-scroll / gutter highlight (v1.2.2): the
    // last transport position seen in processBlock, plus the
    // last sung line, so the editor can derive the current
    // line with keisoplug::lyricCurrentSection(). Display
    // only; assignment and sync are unchanged.
    struct LyricFollowState
    {
        bool transportKnown = false;
        bool playing = false;
        double ppqPosition = 0.0;
        double beatsPerBar = 4.0;
        int lastSungSection = 0;
        int sungSyllableCount = 0;
    };
    LyricFollowState getLyricFollowState() const
    {
        LyricFollowState s;
        s.transportKnown = followTransportKnown.load();
        s.playing = followTransportPlaying.load();
        s.ppqPosition = followTransportPpq.load();
        s.beatsPerBar = followBeatsPerBar.load();
        s.lastSungSection = lyricLineIndex.load();
        s.sungSyllableCount = sungSyllableCount.load();
        return s;
    }
    void panic() { panicRequested.store (true); }
    // Test / offline-render transport override (used only when
    // the host provides no playhead position).
    void setTransportOverride (double ppqPosition, int numerator,
                               int denominator, bool isPlaying,
                               double bpm = 120.0);
    void clearTransportOverride() { transportOverrideSet.store (false); }

    // Test introspection (not used by the editor).
    int getDebugArticulationCount() const { return dsp.getArticulationCount(); }
    int getDebugActiveVoiceCount() const { return dsp.getActiveVoiceCount(); }
    int getDebugActiveGrainCount() const { return dsp.getActiveGrainCount(); }
    float getDebugActiveVoiceEnvSum() const { return dsp.getActiveVoiceEnvSum(); }
    int getDebugHeldVoiceCount() const { return dsp.getHeldVoiceCount(); }
    int getDebugDspHeldCount() const { return dsp.getHeldCount(); }
    std::uint64_t getDebugGrainLaunchCount() const { return dsp.getGrainLaunchCount(); }
    int getDebugOnsetQueueCount() const { return dsp.getOnsetQueueCount(); }
    int getDebugLyricLine() const { return lyricLineIndex.load(); }
    int getDebugLyricSyllableIndex() const { return lyricSyllableIndex.load(); }
    bool getDebugBeyondLyrics() const { return lyricBeyondLyrics.load(); }
    int getDebugWaitUntilBarIndex() const
    { return lyricWaitUntilBarIndex.load(); }
    int getDebugHeldLyricCount() const { return heldLyricCount; }
    juce::String getDebugLastSungWord() const;
    int getDebugSungSyllableCount() const { return sungSyllableCount.load(); }
    int getDebugPendingCodaCount() const { return dsp.getPendingCodaCount(); }
    bool getDebugCodaActive() const { return dsp.isCodaActive(); }
    float getDebugLastOnsetDurationSec() const { return dsp.getLastOnsetDurationSec(); }
    std::int64_t getDebugLastSyllableArticulationSample() const
    { return dsp.getLastSyllableArticulationSample(); }
    std::int64_t getDebugDspSampleCount() const { return dsp.getSampleCount(); }
    float getDebugLastCodaDurationSec() const { return dsp.getLastCodaDurationSec(); }
    float getDebugFormantFreq (int i) const { return dsp.getFormantFreq (i); }
    float getDebugFormantTarget (int i) const { return dsp.getFormantTarget (i); }
    float getDebugHeldVoiceNoteFloat() const
    { return dsp.getHeldVoiceNoteFloat(); }
    float getDebugLastPortamentoTimeMs() const
    { return dsp.getLastPortamentoTimeMs(); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    static const juce::StringArray& factoryPresetNames();
    // Parameter IDs (identifiers: never change after shipping).
    static constexpr const char* engineParameterID = "engine";
    static constexpr const char* formantParameterID = "formant";
    static constexpr const char* bandwidthParameterID = "bandwidth";
    static constexpr const char* grainParameterID = "grain";
    static constexpr const char* brightnessParameterID = "brightness";
    static constexpr const char* breathParameterID = "breath";
    static constexpr const char* consonantLevelParameterID = "consonantLevel";
    static constexpr const char* consonantTimeParameterID = "consonantTime";
    static constexpr const char* codaLevelParameterID = "codaLevel";
    static constexpr const char* diphthongParameterID = "diphthong";
    static constexpr const char* glideParameterID = "glide";
    static constexpr const char* voicesParameterID = "voices";
    static constexpr const char* detuneParameterID = "detune";
    static constexpr const char* widthParameterID = "width";
    static constexpr const char* vibratoRateParameterID = "vibratoRate";
    static constexpr const char* vibratoDepthParameterID = "vibratoDepth";
    static constexpr const char* velSensParameterID = "velSens";
    static constexpr const char* outputParameterID = "output";
    static constexpr const char* presetParameterID = "preset";
    // Appended in v1.8.0 (existing IDs / order unchanged).
    static constexpr const char* portamentoParameterID = "portamento";
    static constexpr const char* monoParameterID = "mono";
    // Appended in v1.9.0 (existing IDs / order unchanged).
    static constexpr const char* autoSplitParameterID = "autoSplit";

private:
    void handleAsyncUpdate() override { applyPendingProgramChange(); }
    void applyPresetIfChanged();
    void applyFactoryPreset (int index);
    void setParameterValue (const char* parameterID, float plainValue);
    keisoplug::ChoirParams readChoirParams();
    void handleMidiMessage (const juce::MidiMessage& msg);
    void handleLyricNoteOn (int note, float velocity);
    // Sings one after-lyrics note (Silence / La la la /
    // Do re mi; Loop never reaches here). lastSection is the
    // final line index, kept as the current line so
    // the gutter highlight stays on the last line.
    void singAfterLyricsNote (int note, float velocity, int lastSection);
    // Holds one note silent (Silence after-lyrics mode and
    // the mid-bar-start wait share this): sounding lyric
    // notes are released, the note is held as Silent so a
    // chord join stays silent and its note-off releases
    // nothing.
    void singSilentNote (int note, const juce::String& display,
                         const juce::String& word);
    void updateTransportForBlock();
    std::shared_ptr<const keisoplug::ParsedLyrics> parsedLyricsSnapshot() const;

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<float>* presetParameter = nullptr;
    int lastPreset = -1;
    std::atomic<int> pendingPresetReapply { -1 };
    std::atomic<int> pendingProgram { -1 };
    std::atomic<bool> panicRequested { false };
    keisoplug::ParameterSnapshot abSlotA, abSlotB;
    int activeABSlot = 0;
    juce::String currentUserPresetName;
    std::atomic<int> presetDisplayVersion { 0 };
    double currentSampleRate = 44100.0;
    // Lyrics state. Text/parsed form are message-thread owned;
    // the audio thread copies the shared_ptr under a brief lock
    // on note-on only.
    mutable juce::CriticalSection lyricsLock;
    juce::String lyricsText;
    juce::String lyricsFilePath; // guarded by lyricsLock
    std::shared_ptr<const keisoplug::ParsedLyrics> parsedLyrics;
    // Same text parsed with Auto Split on (v1.9.0). Both
    // parses are kept so toggling the parameter never needs
    // a re-parse on the audio thread; the snapshot picks by
    // the parameter's current value. Toggling mid-song
    // keeps the line/syllable position indices, so it is
    // meant to be set before playing (like editing lyrics).
    std::shared_ptr<const keisoplug::ParsedLyrics> parsedLyricsAutoSplit;
    std::atomic<int> lyricsStartBar { 1 }; // DAW bar 1 = line 1
    std::atomic<int> afterLyricsMode {
        (int) keisoplug::defaultAfterLyricsMode };
    bool restoringState = false; // suppress dirty notify on load
    // Assignment state (audio thread).
    std::atomic<int> lyricLineIndex { 0 };
    std::atomic<int> lyricSyllableIndex { 0 };
    std::atomic<int> sungSyllableCount { 0 };
    // Carry-over stream state: a pending sync re-anchors the
    // stream to the current bar's line head at the next note;
    // continuous playback never resets it. Gap-skip is armed
    // only after a syllable was actually sung (not after sync).
    std::atomic<bool> lyricSyncPending { true };
    std::atomic<bool> lyricGapSkipArmed { false };
    // Mid-bar start wait (v1.4.0): when a transport jump
    // (playback start / loop fold-back / seek) lands in the
    // middle of a bar, notes stay silent until this bar
    // index and singing starts at its head, instead of
    // singing the current bar's line from its first
    // syllable out of alignment. -9999 = not waiting. The
    // captured sync ppq distinguishes "playback started
    // mid-bar" from "playback started at the bar head and
    // the first note is later in the bar" (pickup).
    std::atomic<int> lyricWaitUntilBarIndex { -9999 };
    std::atomic<bool> lyricSyncCaptured { false };
    int lyricExhaustedBarIndex = -9999;
    int lyricLastNoteBarIndex = -9999;
    // Playback / sync landed past the last line
    // in a non-Loop after-lyrics mode: notes sing the
    // after-lyrics behaviour until a sync lands back inside
    // the lyrics (v1.3.0).
    std::atomic<bool> lyricBeyondLyrics { false };
    int afterLyricsIndex = 0; // do-re-mi cycle position
    bool lastArticulationSilent = false;
    // Same-pitch retrigger removed a sounding held note at
    // the start of handleLyricNoteOn; if the new note turns
    // out silent, that voice must still be released.
    int retriggeredSoundingNote = -1;
    mutable juce::CriticalSection lyricDisplayLock;
    juce::String currentLyricDisplay;
    juce::String lastSungWord;
    // Held melody notes and how each is sounding. Silence
    // after-lyrics notes are held as Silent so chord joins
    // stay silent and their note-off never releases a voice;
    // a sounding note cut off by a Silence note becomes
    // Released so its later physical note-off is a no-op.
    enum class HeldKind { Sounding, Silent, Released };
    int heldLyricNotes[32] = {};
    float heldLyricVels[32] = {}; // for mono note-off return
    HeldKind heldLyricKinds[32] = {};
    int heldLyricCount = 0;
    std::int64_t sampleCounter = 0;
    std::int64_t lastNoteOffSample = -1;
    std::int64_t lastArticulationSample = -1000000000;
    bool transportKnown = false;
    double transportPpq = 0.0;
    double transportBeatsPerBar = 4.0;
    double transportBpm = 120.0;
    bool transportPlaying = false;
    // Sample counter at the current block's start, so a
    // note's offset inside the block can be turned into a
    // ppq offset (v1.4.1, first-note-at-bar-head fix).
    std::int64_t currentBlockStartSample = 0;
    // Mirrors of the above for the editor (v1.2.2 follow).
    std::atomic<bool> followTransportKnown { false };
    std::atomic<bool> followTransportPlaying { false };
    std::atomic<double> followTransportPpq { 0.0 };
    std::atomic<double> followBeatsPerBar { 4.0 };
    bool lastTransportPlaying = false;
    double lastTransportPpq = -1.0e18;
    std::atomic<bool> transportOverrideSet { false };
    std::atomic<double> transportOverridePpq { 0.0 };
    std::atomic<int> transportOverrideNumerator { 4 };
    std::atomic<int> transportOverrideDenominator { 4 };
    std::atomic<bool> transportOverridePlaying { false };
    std::atomic<double> transportOverrideBpm { 120.0 };
    keisoplug::PluginDSP dsp;
    // Cached parameter pointers (v1.0.3): readChoirParams() runs
    // per block and per MIDI event, and CC handling per CC event;
    // APVTS string lookups there are wasted audio-thread work.
    // Order matches snapIDs in the .cpp, then Output.
    std::array<std::atomic<float>*, 21> rawParams {};
    // CC number -> parameter (nullptr = unassigned). Filled in
    // the constructor; see the CC table in SPEC 3.1 / README.
    std::array<juce::RangedAudioParameter*, 128> ccParams {};
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReviChoirENAudioProcessor)
};
