#include "PluginProcessor.h"
#include "PluginEditor.h"

// Layout budget (verified arithmetically before building; a knob
// row once overflowed the window in an earlier plugin).
// Window 940x560 (SPEC section 8), padding 16 -> inner 908 wide,
// y 16..544 (528 high):
//  title 30 + gap6 + selector 28 + gap10 + engine/syllable 56
//  + gap10 + consonant (caption 18 + buttons 36) + gap6
//  + vowel row 40 + gap10 + knob row 1: 110 (label 20 + slider 90)
//  + gap8 + knob row 2: 110
//  = 478 <= 528, 50 px spare at the bottom; the version label
//  sits in the bottom-right corner strip.
// Selector row: Preset label 56+6 + trigger 260 = 322 from the
//  left; PANIC 76 + gap8 + A26+4+copy28+4+B26 = 172 from the
//  right; 494 <= 908.
// Engine/syllable row: engine buttons 3x92+2x6 = 288 + gap16
//  + syllable display 220 + gap16 + hint 368 = 908.
// Consonant buttons: 24 buttons x 34 + gaps 23x4 = 816+92 = 908.
// Vowel row: caption 56 + vowels 12x52+11x4 = 668 + gap16
//  + clear 64 + gap6 + breath 64 = 874 <= 908.
// Knob rows: 9 columns, 8x101 + 100 = 908. Row 1 has nine knobs;
//  row 2 has seven knobs, one empty column, then Output in the
//  last column (bottom-right, standing rule).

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

    // --- Engine buttons (next sounded note uses the new engine) ---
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
            refreshSelectionButtons();
        };
    }

    // --- Syllable selection ---
    syllableCaption.setText ("Onset + Vowel + Coda", juce::dontSendNotification);
    syllableCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    syllableCaption.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (syllableCaption);
    syllableLabel.setText (audioProcessor.getSyllableDisplay(), juce::dontSendNotification);
    syllableLabel.setFont (juce::FontOptions (30.0f, juce::Font::bold));
    syllableLabel.setColour (juce::Label::textColourId, accentBlue);
    syllableLabel.setColour (juce::Label::backgroundColourId, juce::Colour (0xff232a33));
    syllableLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (syllableLabel);
    hintLabel.setText ("MIDI: pitch 48+ / consonant 24-47 / vowel 12-23\n"
                       "Consonants before a note queue the onset (max 3);\n"
                       "during a vowel they sing the coda (y/w glide)",
                       juce::dontSendNotification);
    hintLabel.setFont (juce::FontOptions (11.5f));
    hintLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    hintLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (hintLabel);

    consonantCaption.setText ("Consonant", juce::dontSendNotification);
    consonantCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible (consonantCaption);
    for (int i = 0; i < 24; ++i)
    {
        const auto cons = (keisoplug::Cons) i;
        setupSelectButton (consonantButtons[(size_t) i],
                           keisoplug::consonantLabel (cons));
        consonantButtons[(size_t) i].setTooltip (
            keisoplug::consonantIPA (cons)
            + " - queue onset / sing coda");
        consonantButtons[(size_t) i].onClick = [this, i]
        {
            audioProcessor.selectConsonant ((keisoplug::Cons) i);
            refreshSelectionButtons();
        };
    }

    vowelCaption.setText ("Vowel", juce::dontSendNotification);
    vowelCaption.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    vowelCaption.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (vowelCaption);
    for (int i = 0; i < 12; ++i)
    {
        setupSelectButton (vowelButtons[(size_t) i],
                           keisoplug::vowelIPA (i));
        vowelButtons[(size_t) i].setTooltip (
            keisoplug::vowelIPA (i) + " as in "
            + keisoplug::vowelExample (i));
        vowelButtons[(size_t) i].onClick = [this, i]
        {
            audioProcessor.selectVowel (i);
            refreshSelectionButtons();
        };
    }
    setupSelectButton (clearButton, "clear");
    clearButton.setTooltip ("Clear the queued onset (MIDI note 11)");
    clearButton.onClick = [this]
    {
        audioProcessor.clearSelection();
        refreshSelectionButtons();
    };
    setupSelectButton (breathButton, "breath");
    breathButton.setTooltip ("Whispered vowel, noise only (MIDI note 10)");
    breathButton.onClick = [this]
    {
        audioProcessor.selectBreath();
        refreshSelectionButtons();
    };
    refreshSelectionButtons();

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

    versionLabel.setText ("v" + juce::String (ProjectInfo::versionString),
                          juce::dontSendNotification);
    versionLabel.setFont (juce::FontOptions (11.0f));
    versionLabel.setJustificationType (juce::Justification::bottomRight);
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
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 88, 18);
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

void ReviChoirENAudioProcessorEditor::refreshSelectionButtons()
{
    const int engine = (int) audioProcessor.getValueTreeState()
        .getRawParameterValue (ReviChoirENAudioProcessor::engineParameterID)->load();
    for (int i = 0; i < 3; ++i)
        engineButtons[(size_t) i].setToggleState (engine == i,
                                                  juce::dontSendNotification);
    // Consonant buttons are actions (queue onset / trigger
    // coda), not a latched selection, so they never stay lit;
    // the syllable display shows the queued/sounding phonemes.
    for (int i = 0; i < 24; ++i)
        consonantButtons[(size_t) i].setToggleState (
            false, juce::dontSendNotification);
    for (int i = 0; i < 12; ++i)
        vowelButtons[(size_t) i].setToggleState (
            audioProcessor.getSelectedVowel() == i, juce::dontSendNotification);
    clearButton.setToggleState (false, juce::dontSendNotification);
    breathButton.setToggleState (audioProcessor.isBreathPending(),
                                 juce::dontSendNotification);
    syllableLabel.setText (audioProcessor.getSyllableDisplay(),
                           juce::dontSendNotification);
}

void ReviChoirENAudioProcessorEditor::timerCallback()
{
    updateABButtons();
    refreshSelectionButtons();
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
    auto area = getLocalBounds().reduced (16); // 908 wide, 528 high at 940x560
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

    // Engine buttons + syllable display + hint.
    auto engineRow = area.removeFromTop (56);
    {
        auto engineArea = engineRow.removeFromLeft (288);
        engineCaption.setBounds (engineArea.removeFromTop (16));
        for (int i = 0; i < 3; ++i)
        {
            engineButtons[(size_t) i].setBounds (engineArea.removeFromLeft (92));
            if (i < 2)
                engineArea.removeFromLeft (6);
        }
    }
    engineRow.removeFromLeft (16);
    {
        auto display = engineRow.removeFromLeft (220);
        syllableCaption.setBounds (display.removeFromTop (16));
        syllableLabel.setBounds (display);
    }
    engineRow.removeFromLeft (16);
    hintLabel.setBounds (engineRow);
    area.removeFromTop (10);

    // Consonant buttons, one row of 24 (24x34 + 23x4 = 908).
    consonantCaption.setBounds (area.removeFromTop (18));
    {
        auto row = area.removeFromTop (36);
        for (int i = 0; i < 24; ++i)
        {
            consonantButtons[(size_t) i].setBounds (row.removeFromLeft (34));
            if (i < 23)
                row.removeFromLeft (4);
        }
    }
    area.removeFromTop (6);

    // Vowel buttons + clear/breath.
    {
        auto row = area.removeFromTop (40);
        vowelCaption.setBounds (row.removeFromLeft (56));
        for (int i = 0; i < 12; ++i)
        {
            vowelButtons[(size_t) i].setBounds (row.removeFromLeft (52));
            if (i < 11)
                row.removeFromLeft (4);
        }
        row.removeFromLeft (16);
        clearButton.setBounds (row.removeFromLeft (64));
        row.removeFromLeft (6);
        breathButton.setBounds (row.removeFromLeft (64));
    }
    area.removeFromTop (10);

    // Knob rows: 9 columns (8x101 + 100 = 908).
    auto layoutKnobRow = [] (juce::Rectangle<int> row,
                             SliderWithLabel* const* items, int count,
                             int firstColumn)
    {
        for (int col = 0; col < 9; ++col)
        {
            const int w = col < 8 ? 101 : 100;
            auto cell = row.removeFromLeft (w);
            const int idx = col - firstColumn;
            if (idx >= 0 && idx < count && items[idx] != nullptr)
            {
                items[idx]->label.setBounds (cell.removeFromTop (20));
                items[idx]->slider.setBounds (cell.removeFromTop (90));
            }
        }
    };
    SliderWithLabel* row1[] = { &formantSlider, &bandwidthSlider, &grainSlider,
                                &brightnessSlider, &breathSlider, &consLevelSlider,
                                &consTimeSlider, &codaLevelSlider, &diphthongSlider };
    layoutKnobRow (area.removeFromTop (110), row1, 9, 0);
    area.removeFromTop (8);
    SliderWithLabel* row2[] = { &glideSlider, &voicesSlider, &detuneSlider,
                                &widthSlider, &vibRateSlider, &vibDepthSlider,
                                &velSensSlider, nullptr, &outputSlider };
    layoutKnobRow (area.removeFromTop (110), row2, 9, 0);

    versionLabel.setBounds (getWidth() - 8 - 70, getHeight() - 16, 70, 14);
}
