#include "PluginProcessor.h"
#include "PluginEditor.h"

// Layout budget (v1.1.0 lyrics mode, file row v1.3.0).
// Window 940 wide, padding 16 -> inner 908. Closed height
// 404: title 30 + gap6 + preset row 28 + gap10 + lyrics
// caption 18 + lyrics editor 110 (908 wide, about 4 lines)
// + gap6 + file buttons row 24 + gap6 + current lyric 26
// + unknown words 18 + gap6 + bottom row 76 (Sound toggle
// left, Output bottom-right) + padding 32 = 398 <= 404.
// Open Sound panel adds engine row 52 + two small knob rows
// (16 label + 68 slider) + gaps = 228 -> height 632.
// Preset row: label 56+6 + trigger 260; PANIC 76 + A26+4+copy28
// +4+B26 from the right. Knob rows: 8 columns of 113/114 = 908
// (Output stays in the bottom row, bottom-right).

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
    titleLabel.setJustificationType (juce::Justification::centred);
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
    lyricsCaption.setText ("Lyrics (1 line = 1 bar; empty line = carry over; kana OK)",
                           juce::dontSendNotification);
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
    hintLabel.setText ("1 line = 1 bar; empty line carries over. Kana: 1 mora = 1 note.",
                       juce::dontSendNotification);
    hintLabel.setFont (juce::FontOptions (11.5f));
    hintLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    hintLabel.setJustificationType (juce::Justification::centredRight);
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

    // --- Sound panel toggle (closed by default) ---
    soundToggleButton.setClickingTogglesState (true);
    soundToggleButton.setColour (juce::TextButton::buttonColourId, buttonColour);
    soundToggleButton.setColour (juce::TextButton::buttonOnColourId, accentBlue);
    soundToggleButton.setColour (juce::TextButton::textColourOffId,
                                 juce::Colours::lightgrey);
    soundToggleButton.setColour (juce::TextButton::textColourOnId, darkText);
    soundToggleButton.onClick = [this]
    {
        setSoundPanelOpen (soundToggleButton.getToggleState());
    };
    addAndMakeVisible (soundToggleButton);

    // --- Engine buttons (inside Sound panel) ---
    engineCaption.setText ("Engine", juce::dontSendNotification);
    engineCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addChildComponent (engineCaption);
    const char* engineLabels[3] = { "FOF", "VOSIM", "PAF" };
    for (int i = 0; i < 3; ++i)
    {
        setupSelectButton (engineButtons[(size_t) i], engineLabels[i]);
        engineButtons[(size_t) i].setVisible (false);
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
    refreshLyricDisplay();

    // --- Knobs, signal-flow order (SPEC section 6) ---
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

    // Sound-panel knobs start hidden; Output stays visible.
    for (auto* item : { &formantSlider, &bandwidthSlider, &grainSlider,
                        &brightnessSlider, &breathSlider, &consLevelSlider,
                        &consTimeSlider, &codaLevelSlider, &diphthongSlider,
                        &glideSlider, &voicesSlider, &detuneSlider,
                        &widthSlider, &vibRateSlider, &vibDepthSlider,
                        &velSensSlider })
    {
        item->slider.setVisible (false);
        item->label.setVisible (false);
    }

    versionLabel.setText ("v" + juce::String (ProjectInfo::versionString),
                          juce::dontSendNotification);
    versionLabel.setFont (juce::FontOptions (11.0f));
    versionLabel.setJustificationType (juce::Justification::bottomRight);
    versionLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    addAndMakeVisible (versionLabel);

    seenPresetDisplayVersion = audioProcessor.getPresetDisplayVersion();
    currentUserPresetName = audioProcessor.getCurrentUserPresetName();
    refreshPresetSelectionDisplay();
    setSize (940, 404);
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

void ReviChoirENAudioProcessorEditor::setSoundPanelOpen (bool open)
{
    soundPanelOpen = open;
    soundToggleButton.setToggleState (open, juce::dontSendNotification);
    engineCaption.setVisible (open);
    for (auto& b : engineButtons)
        b.setVisible (open);
    for (auto* item : { &formantSlider, &bandwidthSlider, &grainSlider,
                        &brightnessSlider, &breathSlider, &consLevelSlider,
                        &consTimeSlider, &codaLevelSlider, &diphthongSlider,
                        &glideSlider, &voicesSlider, &detuneSlider,
                        &widthSlider, &vibRateSlider, &vibDepthSlider,
                        &velSensSlider })
    {
        item->slider.setVisible (open);
        item->label.setVisible (open);
    }
    setSize (940, open ? 632 : 404);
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
    lyricsEditor.repaint (0, 0, LyricsTextEditor::gutterWidth,
                          lyricsEditor.getHeight());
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
}

void ReviChoirENAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16); // 908 wide
    titleLabel.setBounds (area.removeFromTop (30));
    area.removeFromTop (6);

    auto selectorRow = area.removeFromTop (28);
    abButtonB.setBounds (selectorRow.removeFromRight (26));
    selectorRow.removeFromRight (4);
    abCopyButton.setBounds (selectorRow.removeFromRight (28));
    selectorRow.removeFromRight (4);
    abButtonA.setBounds (selectorRow.removeFromRight (26));
    selectorRow.removeFromRight (8);
    panicButton.setBounds (selectorRow.removeFromRight (76));
    presetLabel.setBounds (selectorRow.removeFromLeft (56));
    selectorRow.removeFromLeft (6);
    presetBox.setBounds (selectorRow.removeFromLeft (260));
    area.removeFromTop (10);

    // Lyrics caption row: caption left, After lyrics mode
    // and Start bar right (908 = caption ~472 + After label
    // 84 + combo 104 + gaps 30 + Start label 64 + field 48,
    // with slack; checked in the UI capture).
    {
        auto row = area.removeFromTop (18);
        startBarEditor.setBounds (row.removeFromRight (48));
        row.removeFromRight (6);
        startBarLabel.setBounds (row.removeFromRight (64));
        row.removeFromRight (14);
        afterLyricsBox.setBounds (row.removeFromRight (104));
        row.removeFromRight (6);
        afterLyricsLabel.setBounds (row.removeFromRight (84));
        lyricsCaption.setBounds (row);
    }
    lyricsEditor.setBounds (area.removeFromTop (110)); // 908 x 110
    area.removeFromTop (6);
    {
        auto row = area.removeFromTop (24);
        saveLyricsButton.setBounds (row.removeFromLeft (64));
        row.removeFromLeft (6);
        reloadLyricsButton.setBounds (row.removeFromLeft (76));
        row.removeFromLeft (6);
        openLyricsButton.setBounds (row.removeFromLeft (76));
        row.removeFromLeft (10);
        lyricsFileLabel.setBounds (row);
    }
    area.removeFromTop (6);
    currentLyricLabel.setBounds (area.removeFromTop (26));
    {
        auto row = area.removeFromTop (18);
        hintLabel.setBounds (row.removeFromRight (430));
        unknownLabel.setBounds (row);
    }
    area.removeFromTop (6);

    if (soundPanelOpen)
    {
        auto engineRow = area.removeFromTop (52);
        engineCaption.setBounds (engineRow.removeFromLeft (64));
        for (int i = 0; i < 3; ++i)
        {
            engineButtons[(size_t) i].setBounds (
                engineRow.removeFromLeft (92).withHeight (36));
            engineRow.removeFromLeft (6);
        }
        area.removeFromTop (4);
        // Small knob rows: 8 columns (4x114 + 4x113 = 908).
        auto layoutKnobRow = [] (juce::Rectangle<int> row,
                                 SliderWithLabel* const* items, int count)
        {
            for (int col = 0; col < 8; ++col)
            {
                auto cell = row.removeFromLeft (col < 4 ? 114 : 113);
                if (col < count && items[col] != nullptr)
                {
                    items[col]->label.setBounds (cell.removeFromTop (16));
                    items[col]->slider.setBounds (cell.removeFromTop (68));
                }
            }
        };
        SliderWithLabel* row1[] = { &formantSlider, &bandwidthSlider,
                                    &grainSlider, &brightnessSlider,
                                    &breathSlider, &consLevelSlider,
                                    &consTimeSlider, &codaLevelSlider };
        layoutKnobRow (area.removeFromTop (84), row1, 8);
        area.removeFromTop (4);
        SliderWithLabel* row2[] = { &diphthongSlider, &glideSlider,
                                    &voicesSlider, &detuneSlider,
                                    &widthSlider, &vibRateSlider,
                                    &vibDepthSlider, &velSensSlider };
        layoutKnobRow (area.removeFromTop (84), row2, 8);
        area.removeFromTop (6);
    }

    // Bottom row: Sound toggle left, Output bottom-right.
    {
        auto row = area.removeFromTop (76);
        soundToggleButton.setBounds (row.removeFromLeft (110).withHeight (32));
        auto outputCell = row.removeFromRight (100);
        outputSlider.label.setBounds (outputCell.removeFromTop (16));
        outputSlider.slider.setBounds (outputCell.removeFromTop (60));
    }

    versionLabel.setBounds (getWidth() - 8 - 70, getHeight() - 16, 70, 14);
}
