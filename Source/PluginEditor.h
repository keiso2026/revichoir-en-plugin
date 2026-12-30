#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <array>

// ReviChoir EN editor (v1.1.0 lyrics mode): dark panel, pale blue
// accent. The lyrics text (one line = one bar, 908 x 110) is the
// main control; sound shaping is preset-first, with the engine
// buttons and knobs hidden in a closed-by-default Sound panel.
// Title is the plugin name ONLY (no vendor name, standing rule);
// version label bottom-right; no ON checkbox (instrument);
// Output knob bottom-right; A / ">" copy / B buttons (">" is
// ASCII on purpose: U+2192 showed as "..." in Studio One).

// Preset menu trigger - a plain juce::Button, NOT a ComboBox.
// Why: re-selecting the currently shown preset must re-apply
// it, but a stock ComboBox never fires onChange for an
// unchanged id (setSelectedId suppresses the notification).
// An earlier plugin first worked around that by overriding
// ComboBox::showPopup() to show the editor's own PopupMenu -
// which introduced a worse bug: every route to a ComboBox
// menu funnels through ComboBox::showPopupIfNotActive(),
// which latches the private menuActive flag and only calls
// showPopup() while it is false; only the STOCK showPopup
// clears the latch (finished callback -> hidePopup()), so the
// override left menuActive true forever and the menu opened
// exactly once. Corrected since: the trigger is a button
// carrying NO popup state - every click fires onClick, the
// editor shows its own PopupMenu (which reports EVERY chosen
// id, including the current preset, and 0 on dismiss), and
// the processor half (requestPresetReapply()) makes the
// re-apply land. Keep the two halves together, and do not
// "simplify" this back into a ComboBox.
class PresetMenuButton final : public juce::Button
{
public:
    PresetMenuButton() : juce::Button ({}) {}
    void setDisplayedText (const juce::String& text) { displayedText = text; repaint(); }
    juce::String getDisplayedText() const { return displayedText; }
    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour (juce::Colour (0xff232a33));
        g.fillRoundedRectangle (bounds, 3.0f);
        g.setColour (juce::Colour (0xff5c718a));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 3.0f, 1.0f);
        const float arrowW = 26.0f;
        g.setColour (highlighted || down ? juce::Colour (0xff8fc3e8)
                                         : juce::Colour (0xff66809c));
        juce::Path arrow;
        const float cx = bounds.getRight() - arrowW * 0.5f, cy = bounds.getCentreY();
        arrow.addTriangle (cx - 5.0f, cy - 3.0f, cx + 5.0f, cy - 3.0f, cx, cy + 4.0f);
        g.fillPath (arrow);
        g.setColour (juce::Colours::whitesmoke);
        g.setFont (juce::FontOptions (13.5f));
        g.drawText (displayedText, getLocalBounds().withWidth ((int) (bounds.getWidth() - arrowW - 4)).reduced (8, 0),
                    juce::Justification::centredLeft, true);
    }
private:
    juce::String displayedText;
};

class ReviChoirENAudioProcessorEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ReviChoirENAudioProcessorEditor (ReviChoirENAudioProcessor& processor);
    ~ReviChoirENAudioProcessorEditor() override;
    void paint (juce::Graphics& g) override;
    void resized() override;
    // Applies one preset-menu choice (factory / user / Save /
    // Delete item id, same ids as the menu carries). Called by
    // the editor's popup-result handler; public so the test
    // harness can drive the exact menu path headlessly.
    void applyPresetMenuChoice (int itemId);
    // The preset menu path: the trigger button's onClick calls
    // openPresetMenu() and nothing else (no latched state, so
    // it works on every click); the async result lands in
    // handlePresetMenuResult() (0 = dismissed, change nothing).
    // Public, with a presenter test hook, so the headless
    // tests can verify the menu opens repeatedly.
    void openPresetMenu();
    void handlePresetMenuResult (int result);
    int getPresetMenuOpenCount() const noexcept { return presetMenuOpenCount; }
    // Refreshes the preset trigger text, including the
    // "modified" asterisk (v1.0.2): while the current settings
    // differ from the loaded preset, the name is shown with
    // " *" appended. Called by the editor timer (knob edits,
    // A/B switches, host automation all track) and public so
    // the headless tests can drive the exact display path.
    void refreshPresetSelectionDisplay();
    juce::String getDisplayedPresetText() const { return presetBox.getDisplayedText(); }
    void setSoundPanelOpen (bool open);
    bool isSoundPanelOpen() const { return soundPanelOpen; }
    juce::Rectangle<int> getLyricsBounds() const { return lyricsEditor.getBounds(); }
    using PresetMenuPresenter = std::function<void (juce::PopupMenu, std::function<void (int)>)>;
    void setPresetMenuPresenter (PresetMenuPresenter presenter) { presetMenuPresenter = std::move (presenter); }
private:
    void timerCallback() override;
    void setupRotarySlider (juce::Slider& slider, juce::Label& label,
                            const juce::String& name);
    void setupSelectButton (juce::TextButton& button, const juce::String& text);
    void refreshEngineButtons();
    void refreshLyricDisplay();
    int currentPresetMenuId();
    void rebuildPresetMenu();
    void saveUserPresetFlow();
    void deleteUserPresetFlow();
    void updateABButtons();

    ReviChoirENAudioProcessor& audioProcessor;
    juce::Label titleLabel, presetLabel, versionLabel;
    PresetMenuButton presetBox;
    int displayedPresetId = 0;
    int presetMenuOpenCount = 0;
    PresetMenuPresenter presetMenuPresenter;
    juce::TextButton abButtonA { "A" }, abCopyButton, abButtonB { "B" };
    juce::TextButton panicButton { "PANIC" };
    juce::StringArray userPresetNames;
    juce::StringArray factoryPresetNames; // read from the preset parameter
    juce::String currentUserPresetName;
    int seenPresetDisplayVersion = 0;
    // Preset-modified asterisk reference (v1.0.2), reloaded
    // only when the displayed preset changes.
    keisoplug::ParameterSnapshot presetReference;
    bool presetReferenceValid = false;
    int presetReferenceId = 0;
    juce::String presetReferenceUserName;

    // Lyrics (main control) + current syllable display.
    juce::Label lyricsCaption, currentLyricLabel, unknownLabel, hintLabel;
    juce::TextEditor lyricsEditor;
    juce::Label startBarLabel;
    juce::TextEditor startBarEditor;
    juce::TextButton soundToggleButton { "Sound" };
    bool soundPanelOpen = false;
    // Engine selection lives inside the Sound panel.
    std::array<juce::TextButton, 3> engineButtons;
    juce::Label engineCaption;

    struct SliderWithLabel { juce::Slider slider; juce::Label label; };
    // Knob row 1 (tone + consonant/coda), signal-flow order.
    SliderWithLabel formantSlider, bandwidthSlider, grainSlider, brightnessSlider;
    SliderWithLabel breathSlider, consLevelSlider, consTimeSlider, codaLevelSlider;
    SliderWithLabel diphthongSlider;
    // Knob row 2 (glide + ensemble + vibrato), Output bottom-right.
    SliderWithLabel glideSlider, voicesSlider, detuneSlider, widthSlider;
    SliderWithLabel vibRateSlider, vibDepthSlider, velSensSlider;
    SliderWithLabel outputSlider;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::array<std::unique_ptr<SliderAttachment>, 17> attachments;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReviChoirENAudioProcessorEditor)
};
