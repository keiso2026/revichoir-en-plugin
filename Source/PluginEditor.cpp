#include "PluginProcessor.h"
#include "PluginEditor.h"

// Layout budget (v1.5.0 left/right layout, user-approved
// mock layout-mock-leftright2.png). Window 940 x 560,
// padding 16. Left column x16 w438: title 30, preset row
// 32, lyrics caption 18, lyrics editor 438 x 288 (about 13
// lines; one bar holds at most ~16 syllables, so the old
// 908 width was mostly empty), Start bar / After lyrics
// row, file buttons row, current lyric + unknown + hint.
// Right column x470 w454: engine row 32, VOICE and
// ARTICULATION frames 112 each (main knob large, four
// small), ENSEMBLE (272 wide) + VIBRATO frames 112, bottom
// row with Vel Sens small, PANIC, A / ">" (28 px) / B and
// Output large at the bottom-right. No Sound panel: the
// knobs are always visible.

namespace
{
constexpr int userPresetIdBase = 1000;
constexpr int saveActionId = 9001;
constexpr int deleteActionId = 9002;
const juce::Colour accentBlue { 0xff8fc3e8 };
const juce::Colour panelColour { 0xff1a1e24 };
const juce::Colour buttonColour { 0xff2c333d };
const juce::Colour darkText { 0xff10161d };

// User presets continue the factory numbering: the first user
// preset is program change 14, displayed as "015: User: <name>".
juce::String numberedUserPresetName (int userIndex, const juce::String& name,
                                     int numFactory)
{
    return juce::String (numFactory + userIndex + 1).paddedLeft ('0', 3)
           + ": User: " + name;
}
// Consonant button labels are ASCII (th/dh/sh/zh/ch/ng) so they
// render in any font; the syllable display uses IPA (SPEC 8).
} // namespace

ReviChoirENAudioProcessorEditor::ReviChoirENAudioProcessorEditor (ReviChoirENAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    auto& apvts = audioProcessor.getValueTreeState();
    // Factory preset names come from the preset parameter itself, so
    // the menu can never drift from the processor's list.
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ReviChoirENAudioProcessor::presetParameterID)))
        factoryPresetNames = choice->choices;

    titleLabel.setText (JucePlugin_Name, juce::dontSendNotification);
    titleLabel.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, accentBlue);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    presetLabel.setText ("Preset", juce::dontSendNotification);
    presetLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    presetLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (presetLabel);
    addAndMakeVisible (presetBox);
    rebuildPresetMenu();
    // The preset trigger is a plain button (see PresetMenuButton
    // in the header): onClick -> openPresetMenu(), no latched
    // popup state anywhere, so the menu opens on every click.
    presetBox.onClick = [this] { openPresetMenu(); };

    for (auto* b : { &abButtonA, &abButtonB })
    {
        b->setColour (juce::TextButton::buttonColourId, buttonColour);
        b->setColour (juce::TextButton::buttonOnColourId, accentBlue);
        b->setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
        b->setColour (juce::TextButton::textColourOnId, darkText);
        b->setClickingTogglesState (true);
        addAndMakeVisible (*b);
    }
    abButtonA.onClick = [this] { audioProcessor.setActiveABSlot (0); updateABButtons(); };
    abButtonB.onClick = [this] { audioProcessor.setActiveABSlot (1); updateABButtons(); };
    // ">" ASCII at 28 px wide - do NOT change back to U+2192: it
    // rendered as "..." in Studio One (earlier plugin bug).
    abCopyButton.setButtonText (">");
    abCopyButton.setTitle ("Copy A to B");
    abCopyButton.setTooltip ("Copy A to B");
    abCopyButton.setColour (juce::TextButton::buttonColourId, buttonColour);
    abCopyButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    abCopyButton.onClick = [this] { audioProcessor.copyABSlotAToB(); updateABButtons(); };
    addAndMakeVisible (abCopyButton);
    updateABButtons();

    panicButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff5a2d2d));
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    panicButton.onClick = [this] { audioProcessor.panic(); };
    addAndMakeVisible (panicButton);

    // --- Lyrics (main control; lines carry over bar lines) ---
    lyricsCaption.setText ("Lyrics (1 line = 1 bar; right = notes)",
                           juce::dontSendNotification);
    lyricsCaption.setFont (juce::FontOptions (13.0f));
    lyricsCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible (lyricsCaption);
    lyricsEditor.setMultiLine (true, true);
    lyricsEditor.setReturnKeyStartsNewLine (true);
    lyricsEditor.setScrollbarsShown (true);
    lyricsEditor.setFont (juce::FontOptions (16.0f));
    lyricsEditor.setColour (juce::TextEditor::backgroundColourId,
                            juce::Colour (0xff232a33));
    lyricsEditor.setColour (juce::TextEditor::textColourId,
                            juce::Colours::whitesmoke);
    lyricsEditor.setColour (juce::TextEditor::outlineColourId,
                            juce::Colour (0xff5c718a));
    lyricsEditor.setColour (juce::TextEditor::focusedOutlineColourId, accentBlue);
    lyricsEditor.setStartBar (audioProcessor.getLyricsStartBar());
    lyricsEditor.setText (audioProcessor.getLyricsText(),
                          juce::dontSendNotification);
    syncedLyricsText = lyricsEditor.getText();
    lyricsEditor.onTextChange = [this]
    {
        // Actual edit: pause follow briefly (v1.3.0). The
        // insertion itself also stamps activity, covering
        // the async delivery of this callback.
        lyricsEditor.noteEditActivity (
            juce::Time::getMillisecondCounter());
        audioProcessor.setLyricsText (lyricsEditor.getText());
        syncedLyricsText = lyricsEditor.getText();
        refreshSyllableCounts();
        refreshLyricDisplay();
    };
    lyricsEditor.onFocusLost = [this] { flushLyricsToProcessor(); };
    addAndMakeVisible (lyricsEditor);
    startBarLabel.setText ("Start bar", juce::dontSendNotification);
    startBarLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    startBarLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (startBarLabel);
    startBarEditor.setInputRestrictions (3, "0123456789");
    startBarEditor.setFont (juce::FontOptions (13.5f));
    startBarEditor.setColour (juce::TextEditor::backgroundColourId,
                              juce::Colour (0xff232a33));
    startBarEditor.setColour (juce::TextEditor::textColourId,
                              juce::Colours::whitesmoke);
    startBarEditor.setText (juce::String (audioProcessor.getLyricsStartBar()),
                            juce::dontSendNotification);
    syncedStartBarText = startBarEditor.getText();
    startBarEditor.onTextChange = [this]
    {
        const int bar = startBarEditor.getText().getIntValue();
        if (bar >= 1)
        {
            audioProcessor.setLyricsStartBar (bar);
            lyricsEditor.setStartBar (bar); // gutter follows at once
            syncedStartBarText = startBarEditor.getText();
        }
    };
    addAndMakeVisible (startBarEditor);
    // After-lyrics mode (v1.3.0): non-parameter state, so a
    // plain ComboBox is right here (no preset re-apply
    // semantics to preserve). Item ids are mode + 1.
    afterLyricsLabel.setText ("After lyrics:", juce::dontSendNotification);
    afterLyricsLabel.setColour (juce::Label::textColourId,
                                juce::Colours::lightgrey);
    afterLyricsLabel.setJustificationType (
        juce::Justification::centredRight);
    addAndMakeVisible (afterLyricsLabel);
    afterLyricsBox.addItem ("Loop", 1);
    afterLyricsBox.addItem ("Silence", 2);
    afterLyricsBox.addItem ("La la la", 3);
    afterLyricsBox.addItem ("Do re mi", 4);
    afterLyricsBox.setColour (juce::ComboBox::backgroundColourId,
                              juce::Colour (0xff232a33));
    afterLyricsBox.setColour (juce::ComboBox::textColourId,
                              juce::Colours::whitesmoke);
    afterLyricsBox.setColour (juce::ComboBox::outlineColourId,
                              juce::Colour (0xff5c718a));
    afterLyricsBox.setSelectedId (
        (int) audioProcessor.getAfterLyricsMode() + 1,
        juce::dontSendNotification);
    syncedAfterMode = audioProcessor.getAfterLyricsMode();
    afterLyricsBox.onChange = [this]
    {
        setAfterLyricsModeFromUi (getAfterLyricsModeFromUi());
    };
    addAndMakeVisible (afterLyricsBox);
    currentLyricLabel.setFont (juce::FontOptions (17.0f, juce::Font::bold));
    currentLyricLabel.setColour (juce::Label::textColourId, accentBlue);
    currentLyricLabel.setColour (juce::Label::backgroundColourId,
                                 juce::Colour (0xff232a33));
    currentLyricLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (currentLyricLabel);
    unknownLabel.setFont (juce::FontOptions (12.5f));
    unknownLabel.setColour (juce::Label::textColourId,
                            juce::Colour (0xffe08a8a));
    addAndMakeVisible (unknownLabel);
    hintLabel.setText ("Right number = notes in that bar. Split: gra-ce.",
                       juce::dontSendNotification);
    hintLabel.setFont (juce::FontOptions (11.5f));
    hintLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    hintLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (hintLabel);

    // --- Lyrics file buttons (v1.3.0) ---
    for (auto* b : { &saveLyricsButton, &reloadLyricsButton,
                     &openLyricsButton })
    {
        b->setColour (juce::TextButton::buttonColourId, buttonColour);
        b->setColour (juce::TextButton::textColourOffId,
                      juce::Colours::lightgrey);
        addAndMakeVisible (*b);
    }
    saveLyricsButton.setTooltip (
        "Save lyrics to a text file (asks where the first time)");
    reloadLyricsButton.setTooltip (
        "Re-read the lyrics text file, replacing the lyrics");
    openLyricsButton.setTooltip (
        "Open a lyrics text file");
    saveLyricsButton.onClick = [this]
    {
        const auto path = audioProcessor.getLyricsFilePath();
        if (path.isNotEmpty())
        {
            saveLyricsToFile (juce::File (path));
            return;
        }
        lyricsFileChooser = std::make_unique<juce::FileChooser> (
            "Save lyrics text file",
            juce::File::getSpecialLocation (
                juce::File::userDocumentsDirectory)
                .getChildFile ("lyrics.txt"),
            "*.txt");
        juce::Component::SafePointer<
            ReviChoirENAudioProcessorEditor> safeThis (this);
        lyricsFileChooser->launchAsync (
            juce::FileBrowserComponent::saveMode
                | juce::FileBrowserComponent::canSelectFiles
                | juce::FileBrowserComponent::warnAboutOverwriting,
            [safeThis] (const juce::FileChooser& chooser)
            {
                if (auto* self = safeThis.getComponent())
                    if (chooser.getResult() != juce::File())
                        self->saveLyricsToFile (chooser.getResult());
            });
    };
    reloadLyricsButton.onClick = [this] { reloadLyricsFromFile(); };
    openLyricsButton.onClick = [this]
    {
        const auto path = audioProcessor.getLyricsFilePath();
        lyricsFileChooser = std::make_unique<juce::FileChooser> (
            "Open lyrics text file",
            path.isNotEmpty() ? juce::File (path)
                              : juce::File::getSpecialLocation (
                                    juce::File::userDocumentsDirectory),
            "*.txt");
        juce::Component::SafePointer<
            ReviChoirENAudioProcessorEditor> safeThis (this);
        lyricsFileChooser->launchAsync (
            juce::FileBrowserComponent::openMode
                | juce::FileBrowserComponent::canSelectFiles,
            [safeThis] (const juce::FileChooser& chooser)
            {
                if (auto* self = safeThis.getComponent())
                    if (chooser.getResult() != juce::File())
                        self->loadLyricsFromFile (chooser.getResult());
            });
    };
    lyricsFileLabel.setFont (juce::FontOptions (11.5f));
    lyricsFileLabel.setColour (juce::Label::textColourId,
                               juce::Colours::grey);
    addAndMakeVisible (lyricsFileLabel);
    refreshLyricsFileLabel();

    // --- Engine buttons (right half, always visible) ---
    engineCaption.setText ("Engine", juce::dontSendNotification);
    engineCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible (engineCaption);
    const char* engineLabels[3] = { "FOF", "VOSIM", "PAF" };
    for (int i = 0; i < 3; ++i)
    {
        setupSelectButton (engineButtons[(size_t) i], engineLabels[i]);
        engineButtons[(size_t) i].onClick = [this, i]
        {
            if (auto* param = audioProcessor.getValueTreeState().getParameter (
                    ReviChoirENAudioProcessor::engineParameterID))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (param->convertTo0to1 ((float) i));
                param->endChangeGesture();
            }
            refreshEngineButtons();
        };
    }
    refreshEngineButtons();
    // Portamento toggle (v1.8.0): a plain toggle button
    // bound to the appended bool parameter. Destruction
    // order: the attachment member is declared after the
    // button, so it is destroyed first.
    setupSelectButton (portamentoButton, "Portamento");
    portamentoButton.setTooltip (
        "Overlapping notes slide in pitch; slide time "
        "follows the new note's velocity (higher = faster)");
    portamentoAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            apvts, ReviChoirENAudioProcessor::portamentoParameterID,
            portamentoButton);
    setupSelectButton (monoButton, "Mono");
    monoButton.setTooltip (
        "Monophonic: one pitch at a time, last note wins");
    monoAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            apvts, ReviChoirENAudioProcessor::monoParameterID,
            monoButton);
    setupSelectButton (autoSplitButton, "Auto Split");
    autoSplitButton.setTooltip (
        "Words ending in a stop or consonant cluster take "
        "an extra note for the final consonant "
        "(sweet = swee + t), no hyphens needed");
    autoSplitAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            apvts, ReviChoirENAudioProcessor::autoSplitParameterID,
            autoSplitButton);
    refreshSyllableCounts();
    refreshLyricDisplay();

    // --- Knobs, category order (SPEC section 6) ---
    struct KnobDef { SliderWithLabel* item; const char* name; const char* id; };
    const KnobDef knobs[] = {
        { &formantSlider,    "Formant",    ReviChoirENAudioProcessor::formantParameterID },
        { &bandwidthSlider,  "Bandwidth",  ReviChoirENAudioProcessor::bandwidthParameterID },
        { &grainSlider,      "Grain",      ReviChoirENAudioProcessor::grainParameterID },
        { &brightnessSlider, "Brightness", ReviChoirENAudioProcessor::brightnessParameterID },
        { &breathSlider,     "Breath",     ReviChoirENAudioProcessor::breathParameterID },
        { &consLevelSlider,  "Cons Level", ReviChoirENAudioProcessor::consonantLevelParameterID },
        { &consTimeSlider,   "Cons Time",  ReviChoirENAudioProcessor::consonantTimeParameterID },
        { &codaLevelSlider,  "Coda Level", ReviChoirENAudioProcessor::codaLevelParameterID },
        { &diphthongSlider,  "Diphthong",  ReviChoirENAudioProcessor::diphthongParameterID },
        { &glideSlider,      "Glide",      ReviChoirENAudioProcessor::glideParameterID },
        { &voicesSlider,     "Voices",     ReviChoirENAudioProcessor::voicesParameterID },
        { &detuneSlider,     "Detune",     ReviChoirENAudioProcessor::detuneParameterID },
        { &widthSlider,      "Width",      ReviChoirENAudioProcessor::widthParameterID },
        { &vibRateSlider,    "Vib Rate",   ReviChoirENAudioProcessor::vibratoRateParameterID },
        { &vibDepthSlider,   "Vib Depth",  ReviChoirENAudioProcessor::vibratoDepthParameterID },
        { &velSensSlider,    "Vel Sens",   ReviChoirENAudioProcessor::velSensParameterID },
        { &outputSlider,     "Output",     ReviChoirENAudioProcessor::outputParameterID },
    };
    int attIdx = 0;
    for (const auto& k : knobs)
    {
        setupRotarySlider (k.item->slider, k.item->label, k.name);
        attachments[(size_t) attIdx++] = std::make_unique<SliderAttachment> (
            apvts, k.id, k.item->slider);
    }

    versionLabel.setText ("v" + juce::String (ProjectInfo::versionString),
                          juce::dontSendNotification);
    versionLabel.setFont (juce::FontOptions (11.0f));
    versionLabel.setJustificationType (juce::Justification::centredRight);
    versionLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    addAndMakeVisible (versionLabel);

    seenPresetDisplayVersion = audioProcessor.getPresetDisplayVersion();
    currentUserPresetName = audioProcessor.getCurrentUserPresetName();
    refreshPresetSelectionDisplay();
    setSize (940, 560);
    startTimerHz (15);
}

ReviChoirENAudioProcessorEditor::~ReviChoirENAudioProcessorEditor() { stopTimer(); }

void ReviChoirENAudioProcessorEditor::setupRotarySlider (juce::Slider& slider,
                                                       juce::Label& label,
                                                       const juce::String& name)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, 15);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accentBlue);
    slider.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff333c47));
    slider.setColour (juce::Slider::thumbColourId, juce::Colours::whitesmoke);
    slider.setColour (juce::Slider::textBoxTextColourId, juce::Colours::lightgrey);
    addAndMakeVisible (slider);
    label.setText (name, juce::dontSendNotification);
    label.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    label.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (label);
}

void ReviChoirENAudioProcessorEditor::setupSelectButton (juce::TextButton& button,
                                                       const juce::String& text)
{
    button.setButtonText (text);
    button.setClickingTogglesState (true);
    button.setColour (juce::TextButton::buttonColourId, buttonColour);
    button.setColour (juce::TextButton::buttonOnColourId, accentBlue);
    button.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    button.setColour (juce::TextButton::textColourOnId, darkText);
    addAndMakeVisible (button);
}

void ReviChoirENAudioProcessorEditor::refreshEngineButtons()
{
    const int engine = (int) audioProcessor.getValueTreeState()
        .getRawParameterValue (ReviChoirENAudioProcessor::engineParameterID)->load();
    for (int i = 0; i < 3; ++i)
        engineButtons[(size_t) i].setToggleState (engine == i,
                                                  juce::dontSendNotification);
}

void ReviChoirENAudioProcessorEditor::refreshLyricDisplay()
{
    const auto display = audioProcessor.getCurrentLyricDisplay();
    if (currentLyricLabel.getText() != display)
        currentLyricLabel.setText ("  " + display, juce::dontSendNotification);
    const auto unknown = audioProcessor.getUnknownLyricWords();
    const auto text = unknown.isEmpty()
        ? juce::String()
        : "Unknown words (sing \"la\"): " + unknown.joinIntoString (", ");
    if (unknownLabel.getText() != text)
        unknownLabel.setText (text, juce::dontSendNotification);
}

void ReviChoirENAudioProcessorEditor::setAfterLyricsModeFromUi (
    keisoplug::AfterLyricsMode mode)
{
    afterLyricsBox.setSelectedId ((int) mode + 1,
                                  juce::dontSendNotification);
    audioProcessor.setAfterLyricsMode (mode);
    syncedAfterMode = mode;
}
keisoplug::AfterLyricsMode
ReviChoirENAudioProcessorEditor::getAfterLyricsModeFromUi() const
{
    return keisoplug::afterLyricsModeFromInt (
        afterLyricsBox.getSelectedId() - 1);
}

void ReviChoirENAudioProcessorEditor::refreshSyllableCounts()
{
    const auto text = lyricsEditor.getText();
    const bool autoSplit = audioProcessor.getValueTreeState()
        .getRawParameterValue (
            ReviChoirENAudioProcessor::autoSplitParameterID)->load()
        > 0.5f;
    if (countValid && text == countParsedText
        && autoSplit == countAutoSplit)
        return;
    countValid = true;
    countParsedText = text;
    countAutoSplit = autoSplit;
    lyricsEditor.setSyllableCounts (keisoplug::lyricLineSyllableCounts (
        keisoplug::parseLyrics (text, autoSplit)));
}

void ReviChoirENAudioProcessorEditor::updateLyricFollow()
{
    updateLyricFollowAt (juce::Time::getMillisecondCounter());
}

void ReviChoirENAudioProcessorEditor::updateLyricFollowAt (juce::int64 nowMs)
{
    const auto text = lyricsEditor.getText();
    if (text != followParsedText)
    {
        followParsedText = text;
        followParsed = keisoplug::parseLyrics (text);
    }
    const auto state = audioProcessor.getLyricFollowState();
    const int section = keisoplug::lyricCurrentSection (
        followParsed, state.transportKnown, state.playing,
        state.ppqPosition, state.beatsPerBar,
        audioProcessor.getLyricsStartBar(),
        state.lastSungSection, state.sungSyllableCount,
        audioProcessor.getAfterLyricsMode());
    const int line = keisoplug::lyricSectionTextLine (followParsed, section);
    lyricsEditor.setCurrentLine (line);
    // Manual-scroll detection: the view Y moved since the
    // last tick without us moving it (we record our own
    // result below). Hold follow off for the current line
    // only; the next line change resumes it. Edit-induced
    // scrolling (caret chase while typing) does not hold:
    // follow resumes once the edit pause expires.
    const bool editing = keisoplug::lyricFollowEditing (
        nowMs, lyricsEditor.getLastEditMs(),
        lyricsEditor.isImeComposing());
    const int viewY = lyricsEditor.getViewPositionY();
    if (followObservedViewY >= 0 && viewY != followObservedViewY
        && ! editing && line >= 0)
        followManualHoldLine = line;
    if (line != followManualHoldLine)
        followManualHoldLine = -2;
    // Every tick: if the current line is out of view and
    // nothing holds follow off, scroll to it. followLine
    // itself no-ops while the line is fully visible, and
    // moves only the view (caret / selection / IME text
    // untouched).
    if (! editing && line >= 0 && followManualHoldLine != line)
        lyricsEditor.followLine (line, false);
    followObservedViewY = lyricsEditor.getViewPositionY();
}

void ReviChoirENAudioProcessorEditor::refreshLyricsFileLabel (
    const juce::String& status)
{
    const auto path = audioProcessor.getLyricsFilePath();
    reloadLyricsButton.setEnabled (path.isNotEmpty());
    if (status.isNotEmpty())
    {
        lyricsFileLabel.setColour (juce::Label::textColourId,
                                   juce::Colour (0xffe08a8a));
        lyricsFileLabel.setText (status, juce::dontSendNotification);
        return;
    }
    lyricsFileLabel.setColour (juce::Label::textColourId,
                               juce::Colours::grey);
    lyricsFileLabel.setText (
        path.isEmpty() ? "No lyrics file yet (Save asks where)"
                       : path,
        juce::dontSendNotification);
}

bool ReviChoirENAudioProcessorEditor::saveLyricsToFile (
    const juce::File& file)
{
    // Save what is in the editor now, even if its change
    // notification has not been delivered yet.
    const auto text = lyricsEditor.getText();
    if (! file.replaceWithText (keisoplug::lyricsTextForFile (text),
                                false, false, "\n"))
    {
        refreshLyricsFileLabel ("Save failed: "
                                + file.getFullPathName());
        return false;
    }
    audioProcessor.setLyricsText (text);
    syncedLyricsText = text;
    audioProcessor.setLyricsFilePath (file.getFullPathName());
    refreshLyricsFileLabel();
    lyricsFileLabel.setText ("Saved: " + file.getFullPathName(),
                             juce::dontSendNotification);
    return true;
}

bool ReviChoirENAudioProcessorEditor::loadLyricsFromFile (
    const juce::File& file)
{
    if (! file.existsAsFile())
    {
        refreshLyricsFileLabel ("Load failed (not found): "
                                + file.getFullPathName());
        return false;
    }
    const auto text = keisoplug::lyricsTextFromFile (
        file.loadFileAsString());
    // Replace editor + processor together and reset the
    // follow state, so a load while focused cannot leave
    // stale text to be flushed back over it.
    lyricsEditor.setText (text, juce::dontSendNotification);
    lyricsEditor.moveCaretToTop (false);
    syncedLyricsText = text;
    audioProcessor.setLyricsText (text); // resets singing position
    audioProcessor.setLyricsFilePath (file.getFullPathName());
    lyricsEditor.setCurrentLine (-1);
    followObservedViewY = -1;
    followManualHoldLine = -2;
    refreshLyricDisplay();
    refreshLyricsFileLabel();
    lyricsFileLabel.setText ("Loaded: " + file.getFullPathName(),
                             juce::dontSendNotification);
    return true;
}

bool ReviChoirENAudioProcessorEditor::reloadLyricsFromFile()
{
    const auto path = audioProcessor.getLyricsFilePath();
    if (path.isEmpty())
    {
        refreshLyricsFileLabel();
        return false;
    }
    return loadLyricsFromFile (juce::File (path));
}

void ReviChoirENAudioProcessorEditor::flushLyricsToProcessor()
{
    // Push only edits made since the editor last synced
    // with the processor. If the editor still shows the
    // synced value while the processor holds a newer one
    // (state restored after the editor opened), pull the
    // processor value into the editor instead of
    // overwriting it with stale text (v1.3.0).
    if (lyricsEditor.getText() != syncedLyricsText)
    {
        audioProcessor.setLyricsText (lyricsEditor.getText());
        syncedLyricsText = lyricsEditor.getText();
    }
    else if (lyricsEditor.getText() != audioProcessor.getLyricsText())
    {
        lyricsEditor.setText (audioProcessor.getLyricsText(),
                              juce::dontSendNotification);
        syncedLyricsText = lyricsEditor.getText();
        followObservedViewY = -1;
    }
    if (startBarEditor.getText() != syncedStartBarText)
    {
        const int bar = startBarEditor.getText().getIntValue();
        if (bar >= 1)
        {
            audioProcessor.setLyricsStartBar (bar);
            syncedStartBarText = startBarEditor.getText();
        }
    }
    else if (startBarEditor.getText().getIntValue()
             != audioProcessor.getLyricsStartBar())
    {
        startBarEditor.setText (
            juce::String (audioProcessor.getLyricsStartBar()),
            juce::dontSendNotification);
        syncedStartBarText = startBarEditor.getText();
    }
    if (getAfterLyricsModeFromUi() != syncedAfterMode)
    {
        audioProcessor.setAfterLyricsMode (getAfterLyricsModeFromUi());
        syncedAfterMode = getAfterLyricsModeFromUi();
    }
    else if (getAfterLyricsModeFromUi()
             != audioProcessor.getAfterLyricsMode())
    {
        afterLyricsBox.setSelectedId (
            (int) audioProcessor.getAfterLyricsMode() + 1,
            juce::dontSendNotification);
        syncedAfterMode = audioProcessor.getAfterLyricsMode();
    }
}

void ReviChoirENAudioProcessorEditor::timerCallback()
{
    updateABButtons();
    refreshEngineButtons();
    refreshLyricDisplay();
    updateLyricFollow();
    {
        const auto path = audioProcessor.getLyricsFilePath();
        const auto shown = lyricsFileLabel.getText();
        if ((shown.startsWith ("No lyrics file") && path.isNotEmpty())
            || (path.isNotEmpty() && shown == path))
            refreshLyricsFileLabel();
        else
            reloadLyricsButton.setEnabled (path.isNotEmpty());
    }
    // State restore while the editor is open: if the user
    // has not edited since the last sync, follow the
    // processor at once (even with keyboard focus, so a
    // later flush cannot resurrect the stale text); while
    // the user has unsynced edits, leave their text alone.
    if (lyricsEditor.getText() == syncedLyricsText
        && ! lyricsEditor.isImeComposing()
        && lyricsEditor.getText() != audioProcessor.getLyricsText())
    {
        lyricsEditor.setText (audioProcessor.getLyricsText(),
                              juce::dontSendNotification);
        syncedLyricsText = lyricsEditor.getText();
        followObservedViewY = -1; // restore scroll is not manual
    }
    if (startBarEditor.getText() == syncedStartBarText
        && startBarEditor.getText().getIntValue()
               != audioProcessor.getLyricsStartBar())
    {
        startBarEditor.setText (
            juce::String (audioProcessor.getLyricsStartBar()),
            juce::dontSendNotification);
        syncedStartBarText = startBarEditor.getText();
    }
    if (getAfterLyricsModeFromUi() == syncedAfterMode
        && getAfterLyricsModeFromUi()
               != audioProcessor.getAfterLyricsMode())
    {
        afterLyricsBox.setSelectedId (
            (int) audioProcessor.getAfterLyricsMode() + 1,
            juce::dontSendNotification);
        syncedAfterMode = audioProcessor.getAfterLyricsMode();
    }
    // Gutter: follow Start bar restores and keep the numbers
    // glued to the text while scrolling.
    lyricsEditor.setStartBar (audioProcessor.getLyricsStartBar());
    refreshSyllableCounts();
    lyricsEditor.repaintGutters();
    // Program change / user preset load on the processor side:
    // sync the displayed preset name.
    const int version = audioProcessor.getPresetDisplayVersion();
    if (version != seenPresetDisplayVersion)
    {
        seenPresetDisplayVersion = version;
        currentUserPresetName = audioProcessor.getCurrentUserPresetName();
        userPresetNames = audioProcessor.getUserPresetNames();
        refreshPresetSelectionDisplay();
    }
    else
    {
        // Every tick, so knob edits / A/B switches / automation
        // update the preset-modified asterisk for factory and
        // user presets alike (reference is cached).
        refreshPresetSelectionDisplay();
    }
}

void ReviChoirENAudioProcessorEditor::openPresetMenu()
{
    // The editor's own preset menu, with the currently shown
    // item ticked. A PopupMenu reports every chosen id -
    // including the currently shown preset - and reports 0 when
    // dismissed, so re-selecting applies and cancelling changes
    // nothing. Reached from a plain button click with no
    // ComboBox menuActive latch in between (see the header), so
    // it runs on every click, indefinitely.
    juce::PopupMenu menu;
    const int currentId = currentPresetMenuId();
    for (int i = 0; i < factoryPresetNames.size(); ++i)
        menu.addItem (i + 1, factoryPresetNames[i], true, currentId == i + 1);
    if (! userPresetNames.isEmpty())
    {
        menu.addSeparator();
        menu.addSectionHeader ("User Presets");
        for (int i = 0; i < userPresetNames.size(); ++i)
            menu.addItem (userPresetIdBase + i,
                          numberedUserPresetName (i, userPresetNames[i],
                                                  factoryPresetNames.size()),
                          true, currentId == userPresetIdBase + i);
    }
    menu.addSeparator();
    menu.addItem (saveActionId, "Save Current as User Preset...");
    menu.addItem (deleteActionId, "Delete User Preset...");
    ++presetMenuOpenCount;
    juce::Component::SafePointer<ReviChoirENAudioProcessorEditor> safeThis (this);
    auto callback = [safeThis] (int result)
    {
        if (auto* self = safeThis.getComponent())
            self->handlePresetMenuResult (result);
    };
    if (presetMenuPresenter != nullptr)
        presetMenuPresenter (menu, callback);   // test hook only
    else
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetBox), callback);
}

void ReviChoirENAudioProcessorEditor::handlePresetMenuResult (int result)
{
    if (result == 0) return;   // dismissed: change nothing
    displayedPresetId = result;
    applyPresetMenuChoice (result);
    refreshPresetSelectionDisplay();
}

int ReviChoirENAudioProcessorEditor::currentPresetMenuId()
{
    if (currentUserPresetName.isNotEmpty())
    {
        const int idx = userPresetNames.indexOf (currentUserPresetName);
        if (idx >= 0)
            return userPresetIdBase + idx;
        currentUserPresetName.clear();
    }
    const int fi = (int) audioProcessor.getValueTreeState()
        .getRawParameterValue (ReviChoirENAudioProcessor::presetParameterID)->load();
    return juce::jlimit (0, factoryPresetNames.size() - 1, fi) + 1;
}

void ReviChoirENAudioProcessorEditor::rebuildPresetMenu()
{
    // The menu items live only in openPresetMenu()'s PopupMenu
    // (the trigger button holds no item list), so rebuilding
    // just refreshes the names and the display.
    userPresetNames = audioProcessor.getUserPresetNames();
    presetReferenceValid = false;   // a save may have replaced the file
    refreshPresetSelectionDisplay();
}

void ReviChoirENAudioProcessorEditor::refreshPresetSelectionDisplay()
{
    displayedPresetId = currentPresetMenuId();
    juce::String text;
    const bool isUserPreset = displayedPresetId >= userPresetIdBase
        && displayedPresetId < userPresetIdBase + userPresetNames.size();
    if (isUserPreset)
        text = numberedUserPresetName (displayedPresetId - userPresetIdBase,
                                       userPresetNames[displayedPresetId - userPresetIdBase],
                                       factoryPresetNames.size());
    else if (displayedPresetId >= 1 && displayedPresetId <= factoryPresetNames.size())
        text = factoryPresetNames[displayedPresetId - 1];
    // Modified asterisk (v1.0.2): compare the live settings
    // against the displayed preset's reference values. The
    // reference is reloaded only when the displayed preset
    // changes; the comparison runs every timer tick, so
    // returning a knob to its preset value clears it again.
    if (! presetReferenceValid || presetReferenceId != displayedPresetId
        || presetReferenceUserName != currentUserPresetName)
    {
        presetReferenceId = displayedPresetId;
        presetReferenceUserName = currentUserPresetName;
        if (isUserPreset)
            presetReferenceValid = audioProcessor.getUserPresetReference (
                currentUserPresetName, presetReference);
        else if (displayedPresetId >= 1
                 && displayedPresetId <= factoryPresetNames.size())
        {
            presetReference = audioProcessor.getFactoryPresetReference (
                displayedPresetId - 1);
            presetReferenceValid = true;
        }
        else
            presetReferenceValid = false;
    }
    if (text.isNotEmpty() && presetReferenceValid
        && ! audioProcessor.currentSettingsMatchReference (presetReference))
        text += " *";
    if (presetBox.getDisplayedText() != text)
        presetBox.setDisplayedText (text);
}

void ReviChoirENAudioProcessorEditor::applyPresetMenuChoice (int id)
{
    if (id >= 1 && id <= factoryPresetNames.size())
    {
        currentUserPresetName.clear();
        audioProcessor.clearCurrentUserPresetName();
        if (auto* param = audioProcessor.getValueTreeState().getParameter (
                ReviChoirENAudioProcessor::presetParameterID))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 ((float) (id - 1)));
            param->endChangeGesture();
            // If this preset was already current, setting the
            // parameter changed nothing, so the processor's
            // change poll would never re-apply it without this.
            // When the value DID change, the request is harmless:
            // the poll applies the preset exactly once either way.
            audioProcessor.requestPresetReapply (id - 1);
        }
        return;
    }
    if (id >= userPresetIdBase && id < userPresetIdBase + userPresetNames.size())
    {
        const auto name = userPresetNames[id - userPresetIdBase];
        if (audioProcessor.loadUserPreset (name))
            currentUserPresetName = name;
        presetReferenceValid = false;
        refreshPresetSelectionDisplay();
        return;
    }
    if (id == saveActionId) { saveUserPresetFlow(); return; }
    if (id == deleteActionId) { deleteUserPresetFlow(); return; }
}

void ReviChoirENAudioProcessorEditor::saveUserPresetFlow()
{
    auto* window = new juce::AlertWindow ("Save User Preset",
                                          "Enter a name for the current settings:",
                                          juce::AlertWindow::NoIcon);
    window->addTextEditor ("name", currentUserPresetName);
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, window] (int result)
        {
            if (result != 1) { refreshPresetSelectionDisplay(); return; }
            const auto name = keisoplug::sanitiseUserPresetName (
                window->getTextEditorContents ("name"));
            if (name.isEmpty()) { refreshPresetSelectionDisplay(); return; }
            auto doSave = [this, name]
            {
                if (audioProcessor.saveUserPreset (name))
                    currentUserPresetName = name;
                rebuildPresetMenu();
            };
            if (audioProcessor.userPresetExists (name) && name != currentUserPresetName)
                juce::AlertWindow::showOkCancelBox (
                    juce::AlertWindow::QuestionIcon, "Overwrite User Preset?",
                    "A user preset named \"" + name + "\" already exists. Overwrite it?",
                    "Overwrite", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create ([this, doSave] (int c)
                    {
                        if (c == 1) doSave();
                        else refreshPresetSelectionDisplay();
                    }));
            else
                doSave();
        }), true);
}

void ReviChoirENAudioProcessorEditor::deleteUserPresetFlow()
{
    if (userPresetNames.isEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                "Delete User Preset",
                                                "There are no user presets to delete.");
        refreshPresetSelectionDisplay();
        return;
    }
    auto* window = new juce::AlertWindow ("Delete User Preset",
                                          "Choose the user preset to delete:",
                                          juce::AlertWindow::NoIcon);
    window->addComboBox ("presetList", userPresetNames);
    if (currentUserPresetName.isNotEmpty())
        if (auto* box = window->getComboBoxComponent ("presetList"))
            box->setSelectedItemIndex (userPresetNames.indexOf (currentUserPresetName),
                                       juce::dontSendNotification);
    window->addButton ("Delete", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, window] (int result)
        {
            if (result != 1) { refreshPresetSelectionDisplay(); return; }
            juce::String name;
            if (auto* box = window->getComboBoxComponent ("presetList"))
            {
                const int idx = box->getSelectedItemIndex();
                if (idx >= 0 && idx < userPresetNames.size())
                    name = userPresetNames[idx];
            }
            if (name.isEmpty()) { refreshPresetSelectionDisplay(); return; }
            juce::AlertWindow::showOkCancelBox (
                juce::AlertWindow::WarningIcon, "Delete User Preset?",
                "Delete the user preset \"" + name + "\"? This cannot be undone.",
                "Delete", "Cancel", nullptr,
                juce::ModalCallbackFunction::create ([this, name] (int c)
                {
                    if (c == 1)
                    {
                        audioProcessor.deleteUserPreset (name);
                        if (currentUserPresetName == name)
                            currentUserPresetName.clear();
                    }
                    rebuildPresetMenu();
                }));
        }), true);
}

void ReviChoirENAudioProcessorEditor::updateABButtons()
{
    const bool aActive = audioProcessor.getActiveABSlot() == 0;
    if (abButtonA.getToggleState() != aActive)
        abButtonA.setToggleState (aActive, juce::dontSendNotification);
    if (abButtonB.getToggleState() == aActive)
        abButtonB.setToggleState (! aActive, juce::dontSendNotification);
}

void ReviChoirENAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (panelColour);
    // Knob category frames (v1.5.0): square outline with the
    // category name breaking the top-left edge.
    for (const auto& frame : knobFrames)
    {
        if (frame.bounds.isEmpty())
            continue;
        g.setColour (juce::Colour (0xff4a586a));
        g.drawRoundedRectangle (frame.bounds.toFloat().reduced (0.5f),
                                8.0f, 1.0f);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        const int textW = (int) g.getCurrentFont().getStringWidthFloat (
                              frame.title) + 8;
        g.setColour (panelColour);
        g.fillRect (frame.bounds.getX() + 10, frame.bounds.getY() - 7,
                    textW, 14);
        g.setColour (juce::Colour (0xffa9bfd6));
        g.drawText (frame.title,
                    frame.bounds.getX() + 14, frame.bounds.getY() - 7,
                    textW, 14, juce::Justification::centredLeft, false);
    }
}

void ReviChoirENAudioProcessorEditor::resized()
{
    // Left column: lyrics side. Right column: engine + knobs.
    const int leftX = 16, leftW = 438;
    const int rightX = 470, rightW = 454;

    titleLabel.setBounds (leftX, 10, leftW, 30);
    versionLabel.setBounds (getWidth() - 16 - 70, 14, 70, 14);

    // --- Left: preset, lyrics, rows below ---
    presetLabel.setBounds (leftX, 48, 56, 32);
    presetBox.setBounds (leftX + 62, 48, leftW - 62, 32);
    lyricsCaption.setBounds (leftX, 84, leftW, 18);
    lyricsEditor.setBounds (leftX, 104, leftW, 288);
    {
        auto row = juce::Rectangle<int> (leftX, 400, leftW, 26);
        startBarLabel.setBounds (row.removeFromLeft (64));
        row.removeFromLeft (4);
        startBarEditor.setBounds (row.removeFromLeft (44));
        row.removeFromLeft (16);
        afterLyricsLabel.setBounds (row.removeFromLeft (84));
        row.removeFromLeft (4);
        afterLyricsBox.setBounds (row.removeFromLeft (110));
        row.removeFromLeft (8);
        autoSplitButton.setBounds (row);
    }
    {
        auto row = juce::Rectangle<int> (leftX, 432, leftW, 24);
        saveLyricsButton.setBounds (row.removeFromLeft (64));
        row.removeFromLeft (6);
        reloadLyricsButton.setBounds (row.removeFromLeft (76));
        row.removeFromLeft (6);
        openLyricsButton.setBounds (row.removeFromLeft (76));
        row.removeFromLeft (10);
        lyricsFileLabel.setBounds (row);
    }
    currentLyricLabel.setBounds (leftX, 464, leftW, 26);
    unknownLabel.setBounds (leftX, 492, leftW, 18);
    hintLabel.setBounds (leftX, 512, leftW, 16);

    // --- Right: engine row ---
    engineCaption.setBounds (rightX, 48, 56, 32);
    for (int i = 0; i < 3; ++i)
        engineButtons[(size_t) i].setBounds (
            rightX + 62 + i * 78, 48, 72, 32);
    // Portamento + Mono toggles fill the rest of the
    // engine row (rightX + 302 .. rightX + rightW).
    portamentoButton.setBounds (rightX + 302, 48, 84, 32);
    monoButton.setBounds (rightX + 392, 48, rightW - 392, 32);

    // Knob placement: label on top, rotary below (its value
    // box is part of the slider bounds). Large knobs get a
    // 92 x 84 slider, medium 84 x 76, small 76 x 68.
    auto placeKnob = [] (SliderWithLabel& item, int centreX, int top,
                         int sliderW, int sliderH)
    {
        item.label.setBounds (centreX - 48, top, 96, 16);
        item.slider.setBounds (centreX - sliderW / 2, top + 16,
                               sliderW, sliderH);
    };
    auto frameRow = [&] (int frameIndex, const char* title,
                         int x, int y, int w,
                         SliderWithLabel& mainKnob,
                         SliderWithLabel* const* small, int numSmall)
    {
        knobFrames[(size_t) frameIndex] = { { x, y, w, 112 }, title };
        placeKnob (mainKnob, x + 58, y + 10, 92, 84);
        for (int i = 0; i < numSmall; ++i)
            placeKnob (*small[i], x + 150 + i * 82, y + 18, 76, 68);
    };

    SliderWithLabel* voiceSmall[] = { &bandwidthSlider, &grainSlider,
                                      &brightnessSlider, &breathSlider };
    frameRow (0, "VOICE", rightX, 92, rightW, formantSlider, voiceSmall, 4);
    SliderWithLabel* artSmall[] = { &consTimeSlider, &codaLevelSlider,
                                    &diphthongSlider, &glideSlider };
    frameRow (1, "ARTICULATION", rightX, 216, rightW,
              consLevelSlider, artSmall, 4);

    // ENSEMBLE (272 wide) + VIBRATO side by side.
    knobFrames[2] = { { rightX, 340, 272, 112 }, "ENSEMBLE" };
    placeKnob (voicesSlider, rightX + 56, 352, 84, 76);
    placeKnob (detuneSlider, rightX + 148, 358, 76, 68);
    placeKnob (widthSlider, rightX + 224, 358, 76, 68);
    knobFrames[3] = { { rightX + 284, 340, rightW - 284, 112 }, "VIBRATO" };
    placeKnob (vibRateSlider, rightX + 284 + 46, 358, 76, 68);
    placeKnob (vibDepthSlider, rightX + 284 + 126, 358, 76, 68);

    // Bottom row: Vel Sens small, PANIC, A / ">" / B, Output
    // large at the bottom-right.
    placeKnob (velSensSlider, rightX + 44, 462, 76, 68);
    panicButton.setBounds (rightX + 104, 486, 76, 32);
    abButtonA.setBounds (rightX + 192, 486, 26, 32);
    abCopyButton.setBounds (rightX + 222, 486, 28, 32);
    abButtonB.setBounds (rightX + 254, 486, 26, 32);
    placeKnob (outputSlider, rightX + rightW - 52, 456, 92, 84);
}
