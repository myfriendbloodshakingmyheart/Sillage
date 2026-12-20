// End-to-end check of the plugin: loads a generated sound, waits for the
// analysis, plays MIDI through processBlock, saves the audio and a snapshot
// of the interface. Usage: SillagePluginCheck <output folder>

#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <cmath>
#include <cstdio>
#include <random>

static juce::File writeTestSound (const juce::File& folder)
{
    const double sr = 48000.0;
    const int n = (int) (sr * 6.0);
    juce::AudioBuffer<float> b (2, n);
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        double s = 0.0;
        // slightly inharmonic string-like tone on A2 (110 Hz)
        for (int h = 1; h <= 14; ++h)
        {
            const double f = 110.0 * h * std::sqrt (1.0 + 0.0004 * h * h);
            s += std::sin (juce::MathConstants<double>::twoPi * f * t) / h * std::exp (-t * (0.3 + 0.08 * h));
        }
        if (t < 0.03) s += noise (rng) * 2.0 * (1.0 - t / 0.03);
        s += noise (rng) * 0.003;
        b.setSample (0, i, (float) (0.4 * s));
        b.setSample (1, i, (float) (0.4 * s));
    }
    auto file = folder.getChildFile ("test-corde.wav");
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
    auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    writer->writeFromAudioSampleBuffer (b, 0, n);
    return file;
}

static void pump (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < end)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    out.createDirectory();

    auto processor = std::make_unique<SillageProcessor>();
    processor->setPlayConfigDetails (0, 2, 48000.0, 512);
    processor->prepareToPlay (48000.0, 512);

    if (! processor->loadSample (writeTestSound (out)))
        return 1;
    for (int i = 0; i < 200 && processor->isBusy(); ++i) pump (50);

    auto analysis = processor->getAnalysis();
    std::printf ("statut : %s\n", processor->getStatus().toRawUTF8());
    std::printf ("fondamentale : %.2f Hz, note : %s\n", analysis->fundamental,
                 SillageProcessor::noteName (processor->getDetectedRootNote()).toRawUTF8());
    for (auto& p : analysis->partials) std::printf ("  %.1f Hz  %.1f dB\n", p.freq, p.db);

    // Keep only the odd harmonics, as the "Impairs" button would.
    uint64_t odd = 0;
    for (size_t i = 0; i < analysis->partials.size(); ++i)
        if (((int) std::round (analysis->partials[i].freq / analysis->fundamental)) % 2 == 1) odd |= uint64_t (1) << i;
    processor->setSelection (odd);
    pump (600);
    for (int i = 0; i < 200 && processor->isBusy(); ++i) pump (50);

    // Play: A2, then E3 and A3 on top, hold, release.
    juce::AudioBuffer<float> rendered (2, 48000 * 8);
    rendered.clear();
    auto play = [&] (int fromBlock, int toBlock, std::initializer_list<juce::MidiMessage> events)
    {
        for (int blk = fromBlock; blk < toBlock; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            if (blk == fromBlock) for (auto& e : events) midi.addEvent (e, 0);
            processor->processBlock (buf, midi);
            for (int c = 0; c < 2; ++c) rendered.copyFrom (c, blk * 512, buf, c, 0, 512);
        }
    };
    const int perSecond = 48000 / 512;
    play (0, perSecond, { juce::MidiMessage::noteOn (1, 45, 0.9f) });
    play (perSecond, 2 * perSecond, { juce::MidiMessage::noteOn (1, 52, 0.7f), juce::MidiMessage::noteOn (1, 57, 0.7f) });
    play (2 * perSecond, 5 * perSecond, {});
    play (5 * perSecond, 8 * perSecond - 1, { juce::MidiMessage::noteOff (1, 45), juce::MidiMessage::noteOff (1, 52), juce::MidiMessage::noteOff (1, 57) });

    float peak = 0.0f, jump = 0.0f;
    for (int i = 1; i < rendered.getNumSamples(); ++i)
    {
        peak = std::max (peak, std::abs (rendered.getSample (0, i)));
        jump = std::max (jump, std::abs (rendered.getSample (0, i) - rendered.getSample (0, i - 1)));
    }
    std::printf ("rendu : crete %.3f, plus grand saut %.4f (%.1f %% de la crete)\n", peak, jump, 100.0f * jump / peak);

    {
        auto wavFile = out.getChildFile ("rendu-plugin.wav");
        wavFile.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (wavFile.createOutputStream());
        auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (rendered, 0, rendered.getNumSamples());
    }

    // Interface snapshot
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
        editor->setVisible (true);
        pump (300);
        auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        auto pngFile = out.getChildFile ("interface.png");
        pngFile.deleteFile();
        juce::PNGImageFormat png;
        std::unique_ptr<juce::OutputStream> os (pngFile.createOutputStream());
        png.writeImageToStream (image, *os);
        editor.reset();
    }

    // State round trip
    juce::MemoryBlock state;
    processor->getStateInformation (state);
    auto other = std::make_unique<SillageProcessor>();
    other->setStateInformation (state.getData(), (int) state.getSize());
    pump (200);
    for (int i = 0; i < 200 && other->isBusy(); ++i) pump (50);
    std::printf ("etat restaure : selection %s (attendu %s), son %s\n",
                 juce::String::toHexString ((juce::int64) other->getSelection()).toRawUTF8(),
                 juce::String::toHexString ((juce::int64) odd).toRawUTF8(),
                 other->getSource() != nullptr ? other->getSource()->name.toRawUTF8() : "absent");
    other.reset();
    processor.reset();
    return 0;
}
