// UI capture tool (template): renders the editor without a window
// frame to ui-capture.png in the CURRENT directory. Build with
// -DREVICHOIREN_BUILD_CAPTURE=ON, run the console app from the
// project folder, then present ui-capture.png in the plugin's chat
// and check it for layout overflow / overlap / clipped labels
// (standing rule, 2026-12-07 - applies to every plugin).
#include <JuceHeader.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI init;
    ReviChoirENAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    if (editor == nullptr) { std::fprintf (stderr, "no editor\n"); return 1; }
    editor->setVisible (true);
    // Optional second argument "sound": capture with the Sound
    // panel open (both states need a visual check).
    if (argc > 2 && juce::String (argv[2]) == "sound")
        if (auto* ed = dynamic_cast<ReviChoirENAudioProcessorEditor*> (editor.get()))
            ed->setSoundPanelOpen (true);
    // Optional second argument "kana": capture with a kana
    // lyrics example (v1.2.0 kana input check).
    if (argc > 2 && juce::String (argv[2]) == "kana")
    {
        processor.setLyricsText (juce::String::fromUTF8 (
            "\xe3\x81\x82\xe3\x82\x81\xe3\x81\x84\xe3\x81\x98\xe3\x82\x93"
            "\xe3\x81\x90 ||\n"
            "\xe3\x81\x90\xe3\x82\x8c\xe3\x81\x84\xe3\x81\x99 "
            "\xe3\x81\xaf\xe3\x81\x86 |\n"
            "\xe3\x81\x99\xe3\x81\x84\xe3\x83\xbc\xe3\x81\xa8 "
            "\xe3\x81\x96 |\n"
            "\xe3\x82\xb5\xe3\x82\xa6\xe3\x83\xb3\xe3\x83\x89 "
            "\xe3\x81\x96\xe3\x81\xa3\xe3\x81\xa8 |"));
        // Recreate the editor so it picks up the kana text.
        editor.reset (processor.createEditor());
        editor->setVisible (true);
    }
    // Optional second argument "scroll": long lyrics scrolled
    // to the end, to check the bar-number gutter (v1.2.1)
    // tracks scrolling.
    if (argc > 2 && juce::String (argv[2]) == "scroll")
    {
        juce::String text;
        for (int i = 0; i < 24; ++i)
            text += "grace how |\n";
        text += "see |";
        processor.setLyricsText (text);
        editor.reset (processor.createEditor());
        editor->setVisible (true);
        for (auto* child : editor->getChildren())
            if (auto* te = dynamic_cast<juce::TextEditor*> (child))
                te->moveCaretToEnd (false);
    }
    // Optional second argument "follow": long lyrics with the
    // transport playing at bar 12, to check the playback
    // follow scroll + gutter highlight (v1.2.2). Lines are
    // numbered by their bar via distinct words is not possible
    // with the tiny dictionary, so the gutter numbers carry it.
    if (argc > 2 && juce::String (argv[2]) == "follow")
    {
        juce::String text;
        for (int i = 0; i < 24; ++i)
            text += "grace how |\n";
        text += "see |";
        processor.setLyricsText (text);
        editor.reset (processor.createEditor());
        editor->setVisible (true);
        processor.setTransportOverride (11 * 3.0, 3, 4, true); // bar 12, 3/4
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        processor.processBlock (buf, midi);
        if (auto* ed = dynamic_cast<ReviChoirENAudioProcessorEditor*> (editor.get()))
            ed->updateLyricFollow();
    }
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), false, 2.0f);
    juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile ("ui-capture.png");
    if (argc > 1) out = juce::File (argv[1]);
    juce::PNGImageFormat png;
    out.deleteFile(); // FileOutputStream does not truncate an existing file
    juce::FileOutputStream stream (out);
    if (! stream.openedOk() || ! png.writeImageToStream (image, stream)) { std::fprintf (stderr, "could not write %s\n", out.getFullPathName().toRawUTF8()); return 1; }
    std::printf ("wrote %s (%d x %d)\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    return 0;
}
