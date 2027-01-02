#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <array>

// ReviChoir EN editor (v1.5.0 left/right layout): dark panel,
// pale blue accent, 940 x 560. Left half is the lyrics side
// (preset, lyrics editor about 438 x 288 with the bar-number
// gutter, Start bar / After lyrics, file buttons, current
// syllable display); right half always shows the engine
// buttons and the knobs, grouped in four category frames
// (VOICE / ARTICULATION / ENSEMBLE / VIBRATO, main knob of
// each frame larger). The old closed-by-default Sound panel
// is gone. Title is the plugin name ONLY (no vendor name,
// standing rule); version label top-right; no ON checkbox
// (instrument); Output knob bottom-right; A / ">" copy / B
// buttons (">" is ASCII on purpose: U+2192 showed as "..."
// in Studio One).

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

// Lyrics editor with a bar-number gutter (v1.2.1) on the
// left and, since v1.10.0, a syllable-count gutter on the
// right: how many melody notes each line (= bar) needs
// under the current Auto Split setting, "-" for an empty
// carry-over line. Both gutters live INSIDE the editor's
// width: wide left/right borders reserve them, so text
// editing,
// selection, copy/paste and IME behave exactly as in a stock
// TextEditor (the numbers are painted, never part of the
// text). Each number is Start bar + line index, which with
// the one-line-one-bar rule (v1.4.0) is the DAW bar that
// line belongs to (keisoplug::lyricLineStartBars).
// y position comes from the line-start caret rectangle, which
// already includes the scroll offset and points at the first
// display row of a wrapped line, so numbers track scrolling
// and appear once per text line. The editor timer repaints
// the gutter strip so scrolling updates it promptly.
class LyricsTextEditor final : public juce::TextEditor
{
public:
    static constexpr int gutterWidth = 48;
    static constexpr int countWidth = 44;
    LyricsTextEditor()
    {
        setBorder (juce::BorderSize<int> (1, gutterWidth, 1, countWidth));
    }
    // Per-line syllable counts from the editor (parsed
    // under the current Auto Split setting). Lines past
    // the parsed list (the terminator line after a final
    // newline) show "-".
    void setSyllableCounts (std::vector<int> counts)
    {
        if (counts != syllableCounts)
        {
            syllableCounts = std::move (counts);
            repaint (getWidth() - countWidth, 0, countWidth, getHeight());
        }
    }
    const std::vector<int>& getSyllableCounts() const
    {
        return syllableCounts;
    }
    void repaintGutters()
    {
        repaint (0, 0, gutterWidth, getHeight());
        repaint (getWidth() - countWidth, 0, countWidth, getHeight());
    }
    void setStartBar (int bar)
    {
        if (bar != startBar) { startBar = bar; repaint (0, 0, gutterWidth, getHeight()); }
    }
    // Current playback line (v1.2.2): its gutter number is
    // drawn in the accent colour, bold. Body text is NOT
    // recoloured: per-range text colour in a stock TextEditor
    // fights selection / IME composition, so the gutter is
    // the highlight. -1 = none.
    void setCurrentLine (int line)
    {
        if (line != currentLine)
        {
            currentLine = line;
            repaintGutters();
        }
    }
    int getCurrentLine() const { return currentLine; }
    // Scrolls the VIEW only (caret, selection and any IME
    // composition are untouched) so the given text line is
    // visible, per keisoplug::lyricFollowScrollDelta: no move
    // while fully visible or while editing; otherwise the
    // line lands one line-height below the top. Returns true
    // if the view actually moved.
    bool followLine (int line, bool editing)
    {
        if (line < 0 || editing)
            return false;
        const auto text = getText();
        int charIndex = 0, seen = 0;
        while (seen < line && charIndex < text.length())
            if (text[charIndex++] == '\n')
                ++seen;
        if (seen < line)
            return false;
        const auto rect = getCaretRectangleForCharIndex (charIndex);
        const int delta = keisoplug::lyricFollowScrollDelta (
            rect.getY(), rect.getHeight(), getHeight(), editing);
        if (delta == 0)
            return false;
        if (auto* viewport = findViewport())
        {
            const auto pos = viewport->getViewPosition();
            const int maxY = juce::jmax (0, getTextHeight()
                                             - viewport->getMaximumVisibleHeight());
            const int newY = juce::jlimit (0, maxY, pos.y + delta);
            if (newY == pos.y)
                return false;
            viewport->setViewPosition (pos.x, newY);
            repaintGutters();
            return true;
        }
        return false;
    }
    int getViewPositionY() { return getViewPositionYForTest(); }
    int getViewPositionYForTest()
    {
        if (auto* viewport = findViewport())
            return viewport->getViewPositionY();
        return 0;
    }
    void setViewPositionYForTest (int y)
    {
        if (auto* viewport = findViewport())
            viewport->setViewPosition (viewport->getViewPositionX(), y);
    }
    // Edit activity for follow-scroll pausing (v1.3.0):
    // stamped on every actual text insertion (typing, paste,
    // IME commit) and while an IME composition is showing
    // temporary underlining. Focus alone stamps nothing.
    juce::int64 getLastEditMs() const { return lastEditMs; }
    bool isImeComposing() const { return imeComposing; }
    void noteEditActivity (juce::int64 nowMs) { lastEditMs = nowMs; }
    void insertTextAtCaret (const juce::String& text) override
    {
        lastEditMs = juce::Time::getMillisecondCounter();
        juce::TextEditor::insertTextAtCaret (text);
    }
    void setTemporaryUnderlining (
        const juce::Array<juce::Range<int>>& regions) override
    {
        imeComposing = ! regions.isEmpty();
        if (imeComposing)
            lastEditMs = juce::Time::getMillisecondCounter();
        juce::TextEditor::setTemporaryUnderlining (regions);
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        juce::TextEditor::paintOverChildren (g);
        const auto text = getText();
        const auto bars = keisoplug::lyricLineStartBars (text, startBar);
        // Character index of each line start.
        std::vector<int> lineStarts { 0 };
        for (int i = 0; i < text.length(); ++i)
            if (text[i] == '\n')
                lineStarts.push_back (i + 1);
        g.setColour (juce::Colour (0xff39434f));
        g.fillRect (gutterWidth - 1, 1, 1, getHeight() - 2);
        const int countX = getWidth() - countWidth;
        g.fillRect (countX, 1, 1, getHeight() - 2);
        for (size_t line = 0; line < bars.size() && line < lineStarts.size(); ++line)
        {
            const auto caret = getCaretRectangleForCharIndex (lineStarts[line]);
            if (caret.getBottom() <= 0 || caret.getY() >= getHeight())
                continue;
            const bool isCurrent = (int) line == currentLine;
            const bool repeat = line > 0 && bars[line] == bars[line - 1];
            if (isCurrent)
            {
                // Soft accent band behind the number so the
                // current bar reads at a glance.
                g.setColour (juce::Colour (0x338fc3e8));
                g.fillRect (1, caret.getY(), gutterWidth - 2,
                            caret.getHeight());
            }
            g.setFont (juce::FontOptions (12.5f,
                                          isCurrent ? juce::Font::bold
                                                    : juce::Font::plain));
            g.setColour (isCurrent ? juce::Colour (0xff8fc3e8)
                         : repeat  ? juce::Colour (0xff55636f)
                                   : juce::Colour (0xff8fa5ba));
            g.drawText (juce::String (bars[line]),
                        juce::Rectangle<int> (2, caret.getY(),
                                              gutterWidth - 10, caret.getHeight()),
                        juce::Justification::centredRight, false);
            // Right-edge syllable count (v1.10.0): notes
            // needed in this bar; "-" when the line has
            // none of its own (empty carry-over line, or
            // the terminator line after a final newline).
            const int count = line < syllableCounts.size()
                                  ? syllableCounts[line] : 0;
            if (isCurrent)
            {
                g.setColour (juce::Colour (0x338fc3e8));
                g.fillRect (countX + 1, caret.getY(), countWidth - 2,
                            caret.getHeight());
            }
            g.setColour (isCurrent ? juce::Colour (0xff8fc3e8)
                         : count > 0 ? juce::Colour (0xff8fa5ba)
                                     : juce::Colour (0xff55636f));
            g.drawText (count > 0 ? juce::String (count)
                                  : juce::String ("-"),
                        juce::Rectangle<int> (countX + 4, caret.getY(),
                                              countWidth - 12,
                                              caret.getHeight()),
                        juce::Justification::centredRight, false);
        }
    }
private:
    // The stock TextEditor's internal viewport is its child
    // component; moving its view position scrolls the display
    // without touching caret / selection / IME state.
    juce::Viewport* findViewport()
    {
        for (auto* child : getChildren())
            if (auto* viewport = dynamic_cast<juce::Viewport*> (child))
                return viewport;
        return nullptr;
    }
    int startBar = 1;
    int currentLine = -1;
    std::vector<int> syllableCounts;
    juce::int64 lastEditMs = 0;
    bool imeComposing = false;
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
    // Playback follow (v1.2.2, reworked v1.3.0): highlights
    // the current line's gutter number and keeps it
    // visible. Every timer tick re-checks visibility, so a
    // scroll missed for any reason is retried on the next
    // tick instead of being lost. Scrolling pauses only
    // briefly after an actual text edit (and during IME
    // composition) - keyboard focus alone no longer pauses
    // it, which used to stop follow for good after a single
    // click into the field. A manual scroll (wheel /
    // scrollbar / click-scroll) is detected from the view
    // position changing behind our back and holds follow
    // off until the current line next changes, so looking
    // ahead mid-line is not fought. Public so tests / the
    // capture tool can drive the exact path; the At variant
    // takes the clock for tests.
    void updateLyricFollow();
    void updateLyricFollowAt (juce::int64 nowMs);
    // After-lyrics mode control (v1.3.0), public for tests.
    void setAfterLyricsModeFromUi (keisoplug::AfterLyricsMode mode);
    keisoplug::AfterLyricsMode getAfterLyricsModeFromUi() const;
    // Pushes the lyrics editor's current text (and the
    // Start bar field) into the processor. Called on focus
    // loss and by the processor right before it serialises
    // state (v1.2.3), so a save can never miss the latest
    // edit even if a change notification was dropped.
    void flushLyricsToProcessor();
    // Lyrics text file (v1.3.0): Save writes the current
    // lyrics to the remembered file (dialog first time),
    // Reload re-reads it, Open... picks another file. The
    // file operations are separate from the dialogs so
    // tests can drive them headlessly. Failures are shown
    // in the file label, never silent.
    bool saveLyricsToFile (const juce::File& file);
    bool loadLyricsFromFile (const juce::File& file);
    bool reloadLyricsFromFile();
    juce::String getLyricsFileDisplayText() const
    {
        return lyricsFileLabel.getText();
    }
    int getLyricsCurrentLine() const { return lyricsEditor.getCurrentLine(); }
    // Right-edge syllable counts (v1.10.0): re-parses only
    // when the text or the Auto Split setting changed, so
    // toggling Auto Split updates the numbers at once.
    // Public so tests can drive the exact display path.
    void refreshSyllableCounts();
    std::vector<int> getDisplayedSyllableCounts() const
    {
        return lyricsEditor.getSyllableCounts();
    }
    int getLyricsViewPositionY() { return lyricsEditor.getViewPositionYForTest(); }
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
    LyricsTextEditor lyricsEditor;
    // Follow-scroll state: cached parse of the editor text,
    // the view Y last observed (manual-scroll detection) and
    // the line a manual scroll holds follow off for.
    juce::String followParsedText;
    keisoplug::ParsedLyrics followParsed;
    juce::String countParsedText;
    bool countAutoSplit = false;
    bool countValid = false;
    int followObservedViewY = -1;
    int followManualHoldLine = -2;
    juce::Label startBarLabel;
    juce::TextEditor startBarEditor;
    juce::Label afterLyricsLabel;
    juce::ComboBox afterLyricsBox;
    // Last values the editor and processor agreed on
    // (v1.3.0). flushLyricsToProcessor() pushes only what
    // the user edited since then; if the editor still shows
    // the synced value but the processor has a newer one
    // (state restored after the editor opened), the editor
    // pulls it instead of overwriting it with stale text.
    juce::TextButton saveLyricsButton { "Save" };
    juce::TextButton reloadLyricsButton { "Reload" };
    juce::TextButton openLyricsButton { "Open..." };
    juce::Label lyricsFileLabel;
    std::unique_ptr<juce::FileChooser> lyricsFileChooser;
    void refreshLyricsFileLabel (const juce::String& status = {});
    juce::String syncedLyricsText;
    juce::String syncedStartBarText;
    keisoplug::AfterLyricsMode syncedAfterMode =
        keisoplug::defaultAfterLyricsMode;
    // Knob category frames (v1.5.0), painted in paint();
    // resized() fills the rectangles.
    struct KnobFrame { juce::Rectangle<int> bounds; const char* title; };
    std::array<KnobFrame, 4> knobFrames {};
    // Engine selection, top of the right half.
    std::array<juce::TextButton, 3> engineButtons;
    juce::Label engineCaption;
    // Portamento toggle (v1.8.0), right end of the engine
    // row. Since v1.10.0 the three switches default ON
    // and are independent of presets.
    juce::TextButton portamentoButton { "Portamento" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
        portamentoAttachment;
    juce::TextButton monoButton { "Mono" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
        monoAttachment;
    // Auto Split toggle (v1.9.0), in the Start bar / After
    // lyrics row under the lyrics field.
    juce::TextButton autoSplitButton { "Auto Split" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
        autoSplitAttachment;

    struct SliderWithLabel { juce::Slider slider; juce::Label label; };
    // VOICE frame.
    SliderWithLabel formantSlider, bandwidthSlider, grainSlider, brightnessSlider;
    SliderWithLabel breathSlider;
    // ARTICULATION frame.
    SliderWithLabel consLevelSlider, consTimeSlider, codaLevelSlider;
    SliderWithLabel diphthongSlider, glideSlider;
    // ENSEMBLE / VIBRATO frames, Vel Sens unframed, Output
    // bottom-right.
    SliderWithLabel voicesSlider, detuneSlider, widthSlider;
    SliderWithLabel vibRateSlider, vibDepthSlider, velSensSlider;
    SliderWithLabel outputSlider;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::array<std::unique_ptr<SliderAttachment>, 17> attachments;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReviChoirENAudioProcessorEditor)
};
