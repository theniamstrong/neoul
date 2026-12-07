// EGHostCheck - offline verification for the EG Engine signal chain and for real VST3 plug-ins.
//
//   EGHostCheck                          engine self-tests only (no plug-in, no audio device)
//   EGHostCheck --plugin <file.vst3>     + load/render/state tests on that plug-in
//   EGHostCheck --find <name>            + scan default VST3 folders and test the first plug-in so named
//   EGHostCheck ... --app-state          also apply the plug-in state the GUI app saved on exit
//                                        (%APPDATA%\EGEngine\EGEngine.settings) and check it
//                                        changes the sound compared with the default state
//   EGHostCheck --devices                list audio device types/devices (no audio is opened)
//   EGHostCheck --check-setlist <preset-dir> <name>  render every slot offline in setlist order
//   EGHostCheck --check-setlist ... --snapshot <png>  also capture the preset screen
//   EGHostCheck --check-delay-tempo <file.vst3> <sync> <division> <mix> <feedback>
//                                        measure a delay plug-in's echo timing (its parameter IDs)
//   EGHostCheck ... --opaque <name>      a plug-in whose state cannot be read back through parameters
//   EGHostCheck ... --warmup <seconds>   pump the message loop after loading, before rendering
//
// Exit code 0 = every check passed.

#include "core/AudioEngine.h"
#include "core/DelayPresets.h"
#include "core/NeoulSpatial.h"
#include "core/PedalModels.h"
#include "core/ReverbPresets.h"
#include "app/CaptureCalibration.h"
#include "app/CapturePedals.h"
#include "core/PluginLibrary.h"
#include "core/PluginStateRestorer.h"
#include "app/KeyBindings.h"
#include "app/MidiMap.h"
#include "app/PluginParameters.h"
#include "app/Rig.h"
#include "app/SetlistPresetView.h"
#include "app/TakeLog.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <new>
#include <thread>
#include <vector>

//==============================================================================
// Global allocation counter: armed only around AudioEngine::processBlock, to prove the
// real-time path never touches the heap.
static std::atomic<bool> countAllocations { false };
static std::atomic<int> allocationCount { 0 };

void* operator new (std::size_t size)
{
    if (countAllocations.load (std::memory_order_relaxed))
        allocationCount.fetch_add (1, std::memory_order_relaxed);

    if (auto* p = std::malloc (size == 0 ? 1 : size))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t size)                    { return operator new (size); }
void operator delete (void* p) noexcept                    { std::free (p); }
void operator delete[] (void* p) noexcept                  { std::free (p); }
void operator delete (void* p, std::size_t) noexcept       { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept     { std::free (p); }

using namespace juce;
using namespace eg;

namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int kBlockSize = 128;

    int failures = 0;

    /** Plug-ins named with --opaque: their state cannot be read back through their parameters. */
    StringArray opaquePlugins;

    /** The .vst3 a preset's hosted-plug-in node was saved with. */
    File presetPluginFile (const XmlElement& pluginNode)
    {
        if (const auto* description = pluginNode.getChildByName ("PLUGIN"))
            return File (description->getStringAttribute ("file"));

        return {};
    }

    void check (bool ok, const String& what, const String& detail = {})
    {
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << what;

        if (detail.isNotEmpty())
            std::cout << "  (" << detail << ")";

        std::cout << std::endl;

        if (! ok)
            ++failures;
    }

    void info (const String& text)  { std::cout << "       " << text << std::endl; }

    // Isolate each built-in with the same stereo DI and preset settings. Leave
    // the input gain alone so a listening comparison preserves level differences.
    bool renderSpatialDI (const File& presetFile, const File& input, const File& folder)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (input));
        const auto xml = parseXML (presetFile);
        if (! reader || ! xml || folder.createDirectory().failed()) return false;
        const auto preset = ValueTree::fromXml (*xml);
        if (! preset.hasType ("Preset")) return false;
        const auto rate = reader->sampleRate;
        const int count = (int) jmin (reader->lengthInSamples, (int64) (rate * 20));
        const int total = count + roundToInt (4 * rate);
        AudioBuffer<float> dry (2, total);
        dry.clear();
        if (! reader->read (&dry, 0, count, 0, true, true)) return false;
        if (reader->numChannels == 1) dry.copyFrom (1, 0, dry, 0, 0, count);
        Transport tempo;
        tempo.setBpm ((float) preset.getProperty ("tempo", 120));
        for (const auto id : { BlockId::modulation, BlockId::delay, BlockId::reverb })
        {
            ChainBlock slot (id);
            slot.fromValueTree (preset.getChildWithProperty ("id", getBlockInfo (id).key));
            slot.setSource (ChainBlock::Source::builtIn);
            slot.setEnabled (true);
            slot.setTransport (&tempo);
            constexpr int chunk = 128;
            slot.prepare (rate, chunk);
            AudioBuffer<float> output;
            output.makeCopyOf (dry);
            for (int pos = 0; pos < total; pos += chunk)
            {
                const int n = jmin (total - pos, chunk);
                AudioBuffer<float> block (output.getArrayOfWritePointers(), 2, pos, n);
                slot.process (block, n);
            }
            const File file = folder.getChildFile (getBlockInfo (id).key + ".wav");
            if (file.exists()) return false;
            std::unique_ptr<OutputStream> stream = file.createOutputStream();
            auto options = AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24);
            auto writer = WavAudioFormat().createWriterFor (stream, options);
            if (! writer || ! writer->writeFromAudioSampleBuffer (output, 0, total)) return false;
        }
        return true;
    }

    void checkSpatialVoices (const File& renders)
    {
        auto old = ValueTree::fromXml (*parseXML (R"(<Preset><Block id="modulation"><Params mode="0" rate="0.84" depth="58" mix="57"/></Block>
          <Block id="delay"><Params time="400" feedback="35" sync="2" mix="28"/></Block>
          <Block id="reverb"><Params mode="0" predelay="17" decay="33" mix="14"/></Block>
          <Scenes><Scene><Override block="delay" param="sync" value="1"/><Override block="reverb" param="mix" value="21"/></Scene></Scenes></Preset>)"));
        for (auto id : { BlockId::modulation, BlockId::delay, BlockId::reverb })
        {
            ChainBlock slot (id);
            const auto block = old.getChildWithProperty ("id", getBlockInfo (id).key);
            slot.fromValueTree (block);
            const auto& p = slot.getParameters();
            const auto get = [&] (const char* key) { return p.get (p.indexOf (key)); };
            if (id == BlockId::modulation)
                check (get ("naraeMode") == 1 && std::abs (get ("naraeRate") - 0.84f) < 0.001f
                       && get ("naraeDepth") == 58 && get ("naraeMix") == 57, "old chorus restores its speed, depth and mix");
            if (id == BlockId::delay)
                check (get ("gyeolVoice") == 1 && get ("gyeolTime") == 400 && get ("gyeolSync") == 2
                       && get ("gyeolRepeats") == 35, "old dotted eighth restores its division and repeats");
            if (id == BlockId::reverb)
                check (get ("saiVoice") == 4 && get ("saiGap") == 17 && get ("saiMix") == 14, "old room restores pre-delay and mix");
            restoredSpatialParameters (id, block.getChildWithName ("Params"), old.getChildWithName ("Scenes"));
        }
        const auto scene = Scene::fromValueTree (old.getChildWithName ("Scenes").getChild (0), "A");
        check (scene.findOverride ("delay", "gyeolSync") && scene.findOverride ("reverb", "saiMix"),
               "scene changes address the same migrated spatial controls as the preset");
        constexpr int blockSize = 127;
        const bool exportAudio = renders != File();
        if (exportAudio) renders.createDirectory();
        for (const int rate : { 44100, 48000, 96000 })
            for (const auto id : { BlockId::modulation, BlockId::reverb, BlockId::delay })
            {
                ChainBlock slot (id);
                const auto mod = id == BlockId::modulation, reverb = id == BlockId::reverb;
                const String prefix = mod ? "narae" : reverb ? "sai" : "gyeol";
                const String key = prefix + (mod ? "Mode" : "Voice");
                auto& p = slot.getParameters();
                const auto voice = p.indexOf (key);
                const auto set = [&] (const String& param, float v) { p.set (p.indexOf (prefix + param), v); };
                check (p.get (voice) == (mod ? 3 : 1), prefix + " new default");
                auto preset = slot.toValueTree();
                preset.getChildWithName ("Params").removeProperty (key, nullptr);
                slot.fromValueTree (preset);
                check (p.get (voice) == 0, prefix + " missing voice restores original");
                set ("Mix", 100);
                if (mod) { set ("Rate", 2); set ("Depth", 100); set ("Travel", 0); }
                if (reverb) { set ("Gap", 45); set ("Tail", 3.2f); set ("Response", 50); set ("Tone", 55); set ("Mod", 24); }
                if (id == BlockId::delay) { set ("Time", 250); set ("Repeats", 50); set ("Weave", 50); set ("Tone", 100); }
                slot.setEnabled (true);
                const int voices = p.spec (voice).choices.size();
                for (int variant = mod ? 0 : 1; variant < voices + (id == BlockId::delay ? 1 : 0); ++variant)
                {
                    const bool parallel = variant == voices;
                    const int mode = parallel ? 2 : variant;
                    if (mod) set ("Travel", mode == 0 ? 75.0f : 0.0f);
                    if (id == BlockId::delay) set ("Routing", parallel ? 1.0f : 0.0f);
                    p.set (voice, (float) mode);
                    slot.prepare (rate, blockSize);
                    AudioBuffer<float> block (2, blockSize);
                    const int onset = rate / 2;
                    const int length = (mod ? 4 : reverb ? 6 : 2) * rate;
                    std::vector<float> stereo ((size_t) length * 2);
                    double energy = 0, early = 0;
                    bool finite = true;
                    for (int pos = 0; pos < length; pos += blockSize)
                    {
                        const int n = jmin (blockSize, length - pos);
                        for (int i = 0; i < n; ++i)
                        {
                            const auto t = pos + i - onset;
                            const float sample = mod && t >= 0
                                ? (float) (0.12 * (std::sin (MathConstants<double>::twoPi * 80 * t / rate)
                                                 + std::sin (MathConstants<double>::twoPi * 2400 * t / rate)))
                                : t == 0 ? 0.25f : 0.0f;
                            for (int ch = 0; ch < 2; ++ch) block.setSample (ch, i, sample);
                        }
                        slot.process (block, n);
                        for (int i = 0; i < n; ++i)
                            for (int ch = 0; ch < 2; ++ch)
                            {
                                const auto sample = block.getSample (ch, i);
                                stereo[2 * (size_t) (pos + i) + (size_t) ch] = sample;
                                finite &= std::isfinite (sample);
                                if (pos + i >= onset) energy += sample * sample;
                                if (pos + i < onset + rate * 0.044) early += sample * sample;
                            }
                    }
                    const String label = prefix + " " + p.spec (voice).choices[mode] + (parallel ? " Parallel " : " ") + String (rate);
                    check (finite && energy > 1.0e-7 && (mod || early < 1.0e-12), label + " wet output");
                    if (mod && (mode == 3 || mode == 0))
                    {
                        // A half LFO period exchanges the loud and quiet bands.
                        const auto amplitude = [&] (int start, double hz) {
                            double sine = 0, cosine = 0;
                            for (int i = start; i < start + rate / 20; ++i)
                            {
                                const double a = MathConstants<double>::twoPi * hz * i / rate;
                                sine += stereo[2 * (size_t) i] * std::sin (a);
                                cosine += stereo[2 * (size_t) i] * std::cos (a);
                            }
                            return std::hypot (sine, cosine);
                        };
                        const auto lowOpen = amplitude (rate, 80), lowClosed = amplitude (rate + rate / 4, 80);
                        const auto highOpen = amplitude (rate, 2400), highClosed = amplitude (rate + rate / 4, 2400);
                        if (mode == 3)
                            check (lowOpen > 3 * lowClosed && highClosed > 3 * highOpen, label + " bass and treble alternate at 2 Hz");
                        else
                            check (lowOpen > 3 * lowClosed && std::abs (lowClosed / lowOpen - highClosed / highOpen) < 0.02,
                                   label + " the whole chord shares one tremolo envelope");
                    }
                    if (reverb)
                    {
                        // Extrapolate RT60 from the -5 to -25 dB energy interval.
                        double remaining = 0;
                        int atMinus5 = 0, atMinus25 = 0;
                        for (int i = length - 1; i >= onset && atMinus5 == 0; --i)
                        {
                            for (int ch = 0; ch < 2; ++ch)
                                remaining += square ((double) stereo[2 * (size_t) i + ch]);
                            if (atMinus25 == 0 && remaining >= energy * 0.00316228) atMinus25 = i;
                            if (remaining >= energy * 0.316228) atMinus5 = i;
                        }
                        const double rt60 = 3.0 * (atMinus25 - atMinus5) / rate;
                        check (rt60 > (mode == 3 ? 1.5 : 3.0) && rt60 < (mode == 3 ? 3.3 : 6.5),
                               label + " integrated decay", String (rt60, 2) + " s");
                    }
                    if (id == BlockId::delay && (mode == 1 || mode == 2))
                    {
                        const auto at = [&] (int ch, double seconds) {
                            const int before = onset + (int) std::floor (seconds * rate);
                            return stereo[2 * (size_t) before + ch] + stereo[2 * (size_t) (before + 1) + ch];
                        };
                        const double first = mode == 2 && ! parallel ? 0.4375 : 0.25;
                        const double right = parallel ? 0.1875 : first;
                        check (std::abs (at (0, first) - 0.205f) < 0.001f
                               && std::abs (at (0, first + 0.25) / at (0, first) - (mode == 2 ? 0.36f : 0.32f)) < 0.01f
                               && std::abs (at (1, right) - 0.205f) < 0.001f,
                               label + " repeat timing and feedback");
                    }
                    if (exportAudio && rate == 48000)
                    {
                        const auto file = renders.getChildFile (prefix + "-" + String (variant) + ".f32");
                        check (file.replaceWithData (stereo.data(), stereo.size() * sizeof (float)), label + " render");
                    }
                }
            }
    }

    Component* findDescendant (Component& parent, const String& id)
    {
        for (auto* child : parent.getChildren())
        {
            if (child->getComponentID() == id)
                return child;
            if (auto* match = findDescendant (*child, id))
                return match;
        }
        return nullptr;
    }

    /** A repeating plucked 110 Hz tone - closer to a guitar than a steady sine. */
    std::vector<float> makeGuitarLikeInput (double seconds, float amplitude)
    {
        std::vector<float> x ((size_t) (seconds * kSampleRate));
        const auto period = (size_t) (0.5 * kSampleRate);

        for (size_t i = 0; i < x.size(); ++i)
        {
            const auto t = (double) (i % period) / kSampleRate;
            const auto env = std::exp (-t * 6.0);
            const auto phase = MathConstants<double>::twoPi * 110.0 * (double) i / kSampleRate;
            x[i] = (float) (amplitude * env * (std::sin (phase) + 0.3 * std::sin (2.0 * phase)));
        }

        return x;
    }

    struct Render
    {
        std::vector<float> left, right;
        double meanBlockMs = 0.0, maxBlockMs = 0.0;
    };

    /** Runs a whole input signal through an AudioEngine exactly as the device callback would. */
    Render render (AudioEngine& engine, const std::vector<float>& input, int numDeviceInputs = 2, int inputIndex = 0,
                   int deviceBlock = kBlockSize, const std::function<void (size_t)>& beforeBlock = {},
                   bool armAllocationCounter = false)
    {
        Render r;
        r.left.resize (input.size());
        r.right.resize (input.size());

        std::vector<float> silence ((size_t) deviceBlock, 0.0f);
        std::vector<float> inBlock ((size_t) deviceBlock), outL ((size_t) deviceBlock), outR ((size_t) deviceBlock);
        double totalMs = 0.0;
        int blocks = 0;

        std::vector<const float*> ins ((size_t) numDeviceInputs, silence.data());
        ins[(size_t) inputIndex] = inBlock.data();
        float* outs[] = { outL.data(), outR.data() };

        for (size_t pos = 0; pos + (size_t) deviceBlock <= input.size(); pos += (size_t) deviceBlock)
        {
            std::copy (input.begin() + (long) pos, input.begin() + (long) pos + deviceBlock, inBlock.begin());

            if (beforeBlock)
                beforeBlock (pos);

            const auto start = std::chrono::high_resolution_clock::now();
            countAllocations.store (armAllocationCounter);
            engine.processBlock (ins.data(), numDeviceInputs, outs, 2, deviceBlock);
            countAllocations.store (false);
            const auto ms = std::chrono::duration<double, std::milli> (std::chrono::high_resolution_clock::now() - start).count();

            totalMs += ms;
            r.maxBlockMs = jmax (r.maxBlockMs, ms);
            ++blocks;

            std::copy (outL.begin(), outL.end(), r.left.begin() + (long) pos);
            std::copy (outR.begin(), outR.end(), r.right.begin() + (long) pos);
        }

        // Only compare what was actually rendered (a trailing partial device block is skipped).
        r.left.resize ((size_t) (blocks * deviceBlock));
        r.right.resize ((size_t) (blocks * deviceBlock));
        r.meanBlockMs = blocks > 0 ? totalMs / blocks : 0.0;
        return r;
    }

    constexpr size_t settleSamples = (size_t) (0.2 * kSampleRate);   // skip gain ramps / plug-in warm-up

    float maxAbs (const std::vector<float>& v)
    {
        float m = 0.0f;
        for (size_t i = settleSamples; i < v.size(); ++i)
            m = jmax (m, std::abs (v[i]));
        return m;
    }

    double rms (const std::vector<float>& v)
    {
        double sum = 0.0;
        size_t n = 0;
        for (size_t i = settleSamples; i < v.size(); ++i, ++n)
            sum += (double) v[i] * v[i];
        return n > 0 ? std::sqrt (sum / (double) n) : 0.0;
    }

    float maxDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        float m = 0.0f;
        for (size_t i = settleSamples; i < jmin (a.size(), b.size()); ++i)
            m = jmax (m, std::abs (a[i] - b[i]));
        return m;
    }

    bool finite (const std::vector<float>& v)
    {
        return std::all_of (v.begin(), v.end(), [] (float x) { return std::isfinite (x); });
    }

    bool allFinite (const Render& r)
    {
        for (size_t i = 0; i < r.left.size(); ++i)
            if (! std::isfinite (r.left[i]) || ! std::isfinite (r.right[i]))
                return false;
        return true;
    }

    //==============================================================================
    void runEngineTests()
    {
        std::cout << "\n== Engine self-tests (no plug-in) ==" << std::endl;
        const auto input = makeGuitarLikeInput (1.0, 0.25f);

        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input);
            auto expected = input;
            check (maxDiff (r.left, expected) < 1.0e-4f && maxDiff (r.right, expected) < 1.0e-4f,
                   "pass-through at 0 dB is bit-accurate on L and R (mono -> stereo)",
                   "max diff " + String (jmax (maxDiff (r.left, expected), maxDiff (r.right, expected)), 7));
        }
        {
            AudioEngine e;
            check (e.getOutputGainDb() == 0.0f, "master volume starts at 0 dB",
                   String (e.getOutputGainDb(), 1) + " dB");
        }
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.setInputGainDb (6.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input);
            const auto ratio = rms (r.left) / rms (input);
            check (std::abs (ratio - Decibels::decibelsToGain (6.0)) < 0.01, "input gain +6 dB", "ratio " + String (ratio, 4));
        }
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.setInputChannel (1);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input, 2, 1);
            check (maxDiff (r.left, input) < 1.0e-4f, "input channel 2 selected (e.g. front DI input)");
        }
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.setMuted (true);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input);
            check (maxAbs (r.left) == 0.0f && maxAbs (r.right) == 0.0f, "mute silences the output");
        }
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            auto loud = std::vector<float> ((size_t) kSampleRate, 0.5f);
            render (e, loud);           // reach full volume
            e.panic();

            std::vector<float> in ((size_t) kBlockSize, 0.5f), outL ((size_t) kBlockSize), outR ((size_t) kBlockSize);
            const float* ins[] = { in.data() };
            float* outs[] = { outL.data(), outR.data() };
            e.processBlock (ins, 1, outs, 2, kBlockSize);

            float peak = 0.0f;
            for (auto s : outL) peak = jmax (peak, std::abs (s));
            check (peak == 0.0f && e.isMuted(), "panic cuts the very next block and latches mute");
        }
        {
            AudioEngine e;
            e.setOutputGainDb (6.0f);
            e.setInputGainDb (12.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, makeGuitarLikeInput (1.0, 0.9f));
            check (maxAbs (r.left) <= 1.0f && e.getClipCount() > 0, "safety clip keeps output within 0 dBFS",
                   String (e.getClipCount()) + " clipped blocks");
        }
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input, 2, 0, 1024);   // device block larger than prepared
            check (maxDiff (r.left, input) < 1.0e-4f, "device blocks larger than prepared size are chunked correctly");
        }
    }

    //==============================================================================
    //==============================================================================
    std::vector<float> makeSine (double frequency, double seconds, float amplitude)
    {
        std::vector<float> x ((size_t) (seconds * kSampleRate));

        for (size_t i = 0; i < x.size(); ++i)
            x[i] = amplitude * (float) std::sin (MathConstants<double>::twoPi * frequency * (double) i / kSampleRate);

        return x;
    }

    size_t at (double seconds) { return (size_t) (seconds * kSampleRate); }

    float maxStep (const std::vector<float>& v, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = jmax ((size_t) 1, from); i < jmin (to, v.size()); ++i)
            m = jmax (m, std::abs (v[i] - v[i - 1]));
        return m;
    }

    double rmsRange (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        to = jmin (to, v.size());
        for (size_t i = from; i < to; ++i)
            sum += (double) v[i] * v[i];
        return to > from ? std::sqrt (sum / (double) (to - from)) : 0.0;
    }

    /** Magnitude of one frequency component (Goertzel). */
    double toneMagnitude (const std::vector<float>& v, size_t from, size_t to, double frequency)
    {
        const auto w = MathConstants<double>::twoPi * frequency / kSampleRate;
        double re = 0.0, im = 0.0;

        for (size_t i = from; i < jmin (to, v.size()); ++i)
        {
            re += v[i] * std::cos (w * (double) i);
            im += v[i] * std::sin (w * (double) i);
        }

        return 2.0 * std::sqrt (re * re + im * im) / (double) (to - from);
    }

    double dB (double x) { return Decibels::gainToDecibels (x, -200.0); }

    void setParam (ChainBlock& b, const String& id, float value)
    {
        auto& p = b.getParameters();
        // Unknown ids are skipped (tests share settings lists between similar pedals).
        if (const auto index = p.indexOf (id); index >= 0)
            p.set (index, value);
    }

    /** Engine at unity output with exactly one block switched on. */
    std::unique_ptr<AudioEngine> makeEngineWith (BlockId id, bool on, bool trails)
    {
        auto e = std::make_unique<AudioEngine>();
        e->setOutputGainDb (0.0f);
        auto& block = e->getBlock (id);
        block.setEnabled (on);
        block.setTrails (trails);
        return e;
    }

    void runEffectTests()
    {
        std::cout << "\n== Built-in effects ==" << std::endl;

        //== Click-free switching: the jump between samples while toggling must not exceed what
        //   the signal itself does in steady state (a click shows up as a much larger step).
        for (int i = 0; i < numBlocks; ++i)
        {
            const auto id = blockIdFromIndex (i);
            auto e = makeEngineWith (id, false, false);
            auto& block = e->getBlock (id);

            if (id == BlockId::gate)
                setParam (block, "threshold", -90.0f);

            e->prepare (kSampleRate, kBlockSize);

            const auto input = makeSine (220.0, 1.5, 0.3f);
            const auto r = render (*e, input, 2, 0, kBlockSize, [&] (size_t pos)
            {
                if (pos == at (0.5)) block.setEnabled (true);
                if (pos == at (1.0)) block.setEnabled (false);
            });

            const auto steady = jmax (maxStep (r.left, at (0.3), at (0.5)), maxStep (r.left, at (0.8), at (1.0)),
                                      maxStep (r.left, at (1.2), at (1.5)));
            const auto transition = jmax (maxStep (r.left, at (0.5), at (0.55)), maxStep (r.left, at (1.0), at (1.05)));

            // Control: how big the jump would be with a hard switch (no ramp) = |on - off|.
            auto onEngine = makeEngineWith (id, true, false);
            if (id == BlockId::gate)
                setParam (onEngine->getBlock (id), "threshold", -90.0f);
            onEngine->prepare (kSampleRate, kBlockSize);
            const auto onRender = render (*onEngine, input);
            float hardJump = 0.0f;
            for (size_t n = at (0.3); n < jmin (at (1.5), onRender.left.size()); ++n)
                hardJump = jmax (hardJump, std::abs (onRender.left[n] - input[n]));

            check (transition <= steady * 1.25f + 1.0e-4f, block.getInfo().name + ": ON/OFF switching is click-free",
                   "max step while switching " + String (transition, 4) + ", steady " + String (steady, 4)
                     + ", a hard switch could jump up to " + String (hardJump, 4));
        }

        //== Everything off is a true bypass.
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto input = makeGuitarLikeInput (0.5, 0.25f);
            check (maxDiff (render (e, input).left, input) == 0.0f, "all blocks OFF = bit-exact bypass");
        }

        //== Delay: echo lands at the set time.
        {
            auto e = makeEngineWith (BlockId::delay, true, true);
            auto& b = e->getBlock (BlockId::delay);
            setParam (b, "gyeolTime", 250.0f);
            setParam (b, "gyeolRepeats", 0.0f);
            setParam (b, "gyeolMix", 100.0f);
            e->prepare (kSampleRate, kBlockSize);

            std::vector<float> impulse (at (0.6), 0.0f);
            impulse[1000] = 0.5f;
            const auto r = render (*e, impulse);

            size_t peakIndex = 0;
            for (size_t n = 1200; n < r.left.size(); ++n)
                if (std::abs (r.left[n]) > std::abs (r.left[peakIndex]))
                    peakIndex = n;

            const auto delayMs = 1000.0 * (double) (peakIndex - 1000) / kSampleRate;
            check (std::abs (delayMs - 250.0) < 0.2, "delay: echo arrives at the set time (250 ms)", String (delayMs, 2) + " ms");
        }

        //== Ambient reverb: separate stereo tails, a delayed bloom, and genuine octave energy.
        {
            const auto tone = makeSine (164.8, 2.4, 0.18f);
            const auto renderMode = [&] (ReverbMode mode)
            {
                auto engine = makeEngineWith (BlockId::reverb, true, true);
                auto& block = engine->getBlock (BlockId::reverb);
                setParam (block, "saiVoice", (float) mode);
                setParam (block, "saiMod", 0.0f);
                setParam (block, "saiResponse", 100.0f);
                setParam (block, "saiMix", 60.0f);
                engine->prepare (kSampleRate, kBlockSize);
                return render (*engine, tone);
            };
            const auto cloud = renderMode (ReverbMode::cloud);
            const auto shimmer = renderMode (ReverbMode::shimmer);
            const auto cloudOctave = toneMagnitude (cloud.left, at (0.8), at (2.2), 329.6);
            const auto shimmerOctave = toneMagnitude (shimmer.left, at (0.8), at (2.2), 329.6);
            check (shimmerOctave > 0.001 && shimmerOctave > 6.0 * cloudOctave,
                   "Shimmer adds a true octave above the input", String (dB (shimmerOctave), 1) + " dBFS at 329.6 Hz");

            for (const auto& preset : reverbPresets)
            {
                auto engine = makeEngineWith (BlockId::reverb, true, true);
                auto& block = engine->getBlock (BlockId::reverb);
                setParam (block, "saiVoice", (float) preset.mode);
                setParam (block, "saiGap", 150.0f);
                setParam (block, "saiMod", preset.modulation);
                setParam (block, "saiMix", preset.mix);
                engine->prepare (kSampleRate, kBlockSize);
                auto input = makeGuitarLikeInput (4.0, 0.25f);
                std::fill (input.begin(), input.begin() + (long) at (0.4), 0.0f);
                std::fill (input.begin() + (long) at (0.64), input.end(), 0.0f);
                allocationCount.store (0);
                const auto out = render (*engine, input, 2, 0, kBlockSize, {}, true);
                const auto dryUnchanged = std::equal (out.left.begin(), out.left.begin() + (long) at (0.54), input.begin());
                const auto tail = rmsRange (out.left, at (1.8), at (2.8));
                check (dryUnchanged && allFinite (out) && tail > 1.0e-5
                           && maxDiff (out.left, out.right) > 0.001f && allocationCount.load() == 0,
                       String (preset.name) + ": unity dry, delayed stereo tail, finite output, no callback allocations",
                       "late tail " + String (dB (tail), 1) + " dBFS");
                if (preset.mode == ReverbMode::bloom)
                    check (rmsRange (out.left, at (0.88), at (1.4)) > 1.2 * rmsRange (out.left, at (0.66), at (0.78)),
                           "Bloom builds after the dry attack");
            }
        }

        {
            const auto impulseCheck = [] (float diffusion, float decay)
            {
                auto engine = makeEngineWith (BlockId::reverb, true, true);
                auto& block = engine->getBlock (BlockId::reverb);
                setParam (block, "saiVoice", (float) ReverbMode::cloud);
                setParam (block, "saiResponse", diffusion);
                setParam (block, "saiTail", decay);
                setParam (block, "saiMod", 0.0f);
                setParam (block, "saiGap", 0.0f);
                setParam (block, "saiMix", 70.0f);
                engine->prepare (kSampleRate, kBlockSize);
                std::vector<float> input (at (8.0), 0.0f);
                input[at (0.4)] = 0.3f;
                return render (*engine, input);
            };
            const auto sparse = impulseCheck (0.0f, 15.0f);
            const auto dense = impulseCheck (90.0f, 15.0f);
            const auto shortDecay = impulseCheck (90.0f, 1.0f);
            const auto firstTap = [] (const Render& out) { return rmsRange (out.left, at (0.436), at (0.441)); };
            const auto density = [] (const Render& out)
            {
                return std::count_if (out.left.begin() + (long) at (0.55), out.left.begin() + (long) at (0.72),
                                      [] (float sample) { return std::abs (sample) > 1.0e-5f; });
            };
            check (firstTap (dense) < 0.6 * firstTap (sparse) && density (dense) > density (sparse),
                   "Cloud Diffusion softens the first reflection and fills gaps between echoes",
                   String ((int) density (sparse)) + " -> " + String ((int) density (dense)) + " active samples");
            const auto late = rmsRange (dense.left, at (5.5), at (7.5));
            check (allFinite (dense) && late > 1.0e-6 && late > 10.0 * rmsRange (shortDecay.left, at (5.5), at (7.5)),
                   "Cloud's extended decay sustains a stable long tail", String (dB (late), 1) + " dBFS late-tail RMS");
        }

        {
            auto engine = makeEngineWith (BlockId::reverb, true, true);
            auto& block = engine->getBlock (BlockId::reverb);
            auto classicSave = block.toValueTree();
            auto oldParams = classicSave.getChildWithName ("Params");
            for (const auto* key : { "mode", "modulation", "bloom", "shimmer", "diffusion" })
                oldParams.removeProperty (key, nullptr);
            reverbPresets[2].applyTo (block.getParameters(), [] (int) {});
            auto modernSave = block.toValueTree();
            block.fromValueTree (classicSave);
            const auto& p = block.getParameters();
            check (p.get (p.indexOf ("mode")) == 0.0f && p.get (p.indexOf ("shimmer")) == p.spec (p.indexOf ("shimmer")).defaultValue,
                   "a pre-ambient reverb preset restores Classic even after Shimmer");
            block.fromValueTree (modernSave);
            check (p.get (p.indexOf ("mode")) == (float) ReverbMode::shimmer && p.get (p.indexOf ("shimmer")) == reverbPresets[2].shimmer,
                   "ambient reverb mode and controls survive a preset round trip");
            engine->prepare (kSampleRate, kBlockSize);
            allocationCount.store (0);
            const auto switched = render (*engine, makeGuitarLikeInput (3.0, 0.2f), 2, 0, kBlockSize, [&] (size_t pos)
            {
                if (pos == at (0.8)) setParam (block, "mode", 0.0f);
                if (pos == at (1.6)) setParam (block, "mode", (float) ReverbMode::bloom);
            }, true);
            check (allFinite (switched) && allocationCount.load() == 0
                       && maxStep (switched.left, at (0.799), at (0.805)) < 0.03f,
                   "reverb modes switch smoothly without audio-thread allocation",
                   "mean block " + String (switched.meanBlockMs, 3) + " ms");
        }

        //== Trails: after switching off, echoes/tail keep ringing only when trails are on.
        for (const auto id : { BlockId::delay, BlockId::reverb })
        {
            for (const auto trails : { true, false })
            {
                auto e = makeEngineWith (id, true, trails);
                auto& b = e->getBlock (id);

                if (id == BlockId::delay)
                {
                    setParam (b, "time", 300.0f);
                    setParam (b, "feedback", 50.0f);
                    setParam (b, "mix", 50.0f);
                }
                else
                {
                    setParam (b, "decay", 80.0f);
                    setParam (b, "mix", 50.0f);
                }

                e->prepare (kSampleRate, kBlockSize);

                auto input = makeSine (440.0, 1.5, 0.3f);
                std::fill (input.begin() + (long) at (0.1), input.end(), 0.0f);

                const auto r = render (*e, input, 2, 0, kBlockSize, [&] (size_t pos)
                {
                    if (pos == at (0.12)) b.setEnabled (false);
                });

                const auto tail = rmsRange (r.left, at (0.35), at (1.4));
                const auto name = b.getInfo().name + (trails ? ": trails ON keeps the tail after switching off"
                                                             : ": trails OFF cuts the tail after switching off");
                check (trails ? tail > 1.0e-3 : tail < 1.0e-6, name, "tail RMS " + String (dB (tail), 1) + " dBFS");
            }
        }

        // A quiet gap while bypassed must not clear the delay before the next repeat.
        for (const float bpm : { 0.0f, 40.0f, Transport::minBpm })
        {
            auto e = makeEngineWith (BlockId::delay, true, true);
            auto& b = e->getBlock (BlockId::delay);
            setParam (b, "gyeolTime", 1500.0f);
            if (bpm > 0.0f)
            {
                e->getTransport().setBpm (bpm);
                setParam (b, "gyeolSync", 6.0f); // half note
            }
            setParam (b, "gyeolRepeats", 50.0f);
            setParam (b, "gyeolMix", 100.0f);
            e->prepare (kSampleRate, kBlockSize);

            const auto interval = bpm > 0.0f ? 120.0 / bpm : 1.5;
            std::vector<float> input (at (2.0 * interval + 0.3), 0.0f);
            input[at (0.1)] = 0.5f;
            const auto r = render (*e, input, 2, 0, kBlockSize, [&] (size_t pos)
            {
                if (pos == at (0.2))
                    b.setEnabled (false);
            });
            const auto first = at (0.1 + interval), second = at (0.1 + 2.0 * interval);
            check (! b.isEnabled() && rmsRange (r.left, first - 2, first + 32) > 0.01
                                   && rmsRange (r.left, second - 2, second + 32) > 0.005,
                   "delay trails: first and feedback repeats land on time after bypass", String (interval, 2) + " s");
        }

        //== Gate: attenuates hiss below threshold, passes playing above it.
        {
            auto e = makeEngineWith (BlockId::gate, true, false);
            e->prepare (kSampleRate, kBlockSize);

            Random rng (1);
            std::vector<float> input (at (2.0));
            for (size_t n = 0; n < input.size(); ++n)
                input[n] = n < at (1.0) ? (rng.nextFloat() * 2.0f - 1.0f) * 0.0005f              // ~ -72 dBFS RMS hiss
                                        : 0.1f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * (double) n / kSampleRate);

            const auto r = render (*e, input);
            const auto hissReduction = dB (rmsRange (input, at (0.5), at (1.0))) - dB (rmsRange (r.left, at (0.5), at (1.0)));
            const auto playLoss = dB (rmsRange (input, at (1.5), at (2.0))) - dB (rmsRange (r.left, at (1.5), at (2.0)));

            check (hissReduction > 20.0, "gate: hiss below threshold is attenuated", String (hissReduction, 1) + " dB");
            check (std::abs (playLoss) < 0.5, "gate: playing above threshold passes", String (playLoss, 2) + " dB change");
        }

        //== Compressor (FET and parallel modes): narrows the level difference between loud and soft playing.
        for (int mode = 0; mode < 2; ++mode)
        {
            auto e = makeEngineWith (BlockId::compressor, true, false);
            setParam (e->getBlock (BlockId::compressor), "mode", (float) mode);
            e->prepare (kSampleRate, kBlockSize);

            auto input = makeSine (220.0, 2.0, 1.0f);
            for (size_t n = 0; n < input.size(); ++n)
                input[n] *= ((n / at (0.5)) % 2 == 0) ? 0.5f : 0.0316f;   // -6 dBFS / -30 dBFS segments

            const auto r = render (*e, input);
            const auto inRange  = dB (rmsRange (input, at (1.1), at (1.5)))  - dB (rmsRange (input, at (1.6), at (2.0)));
            const auto outRange = dB (rmsRange (r.left, at (1.1), at (1.5))) - dB (rmsRange (r.left, at (1.6), at (2.0)));
            check (inRange - outRange > 6.0, String (mode == 0 ? "compressor FET (studio FET style)" : "compressor parallel")
                                               + ": reduces dynamic range",
                   "loud-soft difference " + String (inRange, 1) + " dB -> " + String (outRange, 1) + " dB");
        }

        // The same quiet note should recover sooner after a pick than after a sustained chord.
        {
            auto recoveryDb = [] (double loudSeconds)
            {
                auto e = makeEngineWith (BlockId::compressor, true, false);
                e->prepare (kSampleRate, kBlockSize);
                auto input = makeSine (220.0, 1.5, 1.0f);
                for (size_t n = 0; n < input.size(); ++n)
                    input[n] *= (n >= at (1.0 - loudSeconds) && n < at (1.0)) ? 0.5f : 0.006f;

                const auto result = render (*e, input);
                return dB (rmsRange (result.left, at (1.095), at (1.145)))
                     - dB (rmsRange (result.left, at (0.10), at (0.15)));
            };

            const auto afterPick = recoveryDb (0.015);
            const auto afterHold = recoveryDb (0.80);
            check (afterPick - afterHold > 3.0 && afterPick < 0.0,
                   "FET: a short accent releases sooner than a sustained note",
                   String (afterPick, 1) + " dB after pick, " + String (afterHold, 1) + " dB after hold");
        }

        //== Modulation: chorus is stereo; phaser and vibrato change the signal.
        for (int mode = 0; mode < 3; ++mode)
        {
            auto e = makeEngineWith (BlockId::modulation, true, false);
            setParam (e->getBlock (BlockId::modulation), "mode", (float) mode);
            e->prepare (kSampleRate, kBlockSize);
            const auto input = makeGuitarLikeInput (1.5, 0.25f);
            const auto r = render (*e, input);
            const String name = mode == 0 ? "chorus" : mode == 1 ? "phaser" : "vibrato";
            const auto changes = maxDiff (r.left, input) > 1.0e-3f && allFinite (r);

            if (mode == 0)
                check (changes && maxDiff (r.left, r.right) > 1.0e-3f, "modulation: chorus changes the sound and is stereo");
            else
                check (changes, "modulation: " + name + " changes the sound");
        }

        //== Everything on, with parameter changes while playing: real-time safety and CPU.
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);

            for (int i = 0; i < numBlocks; ++i)
                e.getBlock (blockIdFromIndex (i)).setEnabled (true);

            setParam (e.getBlock (BlockId::gate), "threshold", -90.0f);
            e.prepare (kSampleRate, kBlockSize);

            const auto input = makeGuitarLikeInput (3.0, 0.25f);
            allocationCount.store (0);

            const auto r = render (e, input, 2, 0, kBlockSize, [&] (size_t pos)
            {
                // Simulate the UI turning knobs and stomping while audio runs.
                if (pos % at (0.25) == 0)
                {
                    setParam (e.getBlock (BlockId::delay), "time", 100.0f + (float) (pos % at (1.0)) * 0.01f);
                    setParam (e.getBlock (BlockId::modulation), "mode", (float) ((pos / at (0.25)) % 3));
                    setParam (e.getBlock (BlockId::str), "drive", (float) (pos % 100));
                    setParam (e.getBlock (BlockId::kst), "boostOn", (float) ((pos / at (0.25)) % 2));
                    setParam (e.getBlock (BlockId::klt), "mode", (float) ((pos / at (0.5)) % 2));
                    e.getBlock (BlockId::reverb).toggle();
                }
            }, true);

            const auto budgetMs = 1000.0 * kBlockSize / kSampleRate;
            check (allocationCount.load() == 0, "no heap allocation in the audio callback (all blocks on, knobs moving)",
                   String (allocationCount.load()) + " allocations");
            check (allFinite (r), "all blocks on: output finite");
            check (r.meanBlockMs < budgetMs * 0.25, "all built-in blocks on: CPU well inside the 128-sample budget",
                   "mean " + String (r.meanBlockMs, 3) + " ms, max " + String (r.maxBlockMs, 3) + " ms of " + String (budgetMs, 3) + " ms");
        }
    }

    //==============================================================================
    /** Runs the message loop until the predicate is true (or the timeout passes). */
    bool pumpUntil (const std::function<bool()>& done, int timeoutMs)
    {
        const auto end = Time::getMillisecondCounter() + (uint32) timeoutMs;

        while (! done())
        {
            if (Time::getMillisecondCounter() > end)
                return false;

            MessageManager::getInstance()->runDispatchLoopUntil (10);
        }

        return true;
    }

    // Audition a saved live chain, including its scene, stereo routing and amp plug-ins.
    bool renderPresetDI (const File& presetFile, const File& diFile, const File& target)
    {
        const auto xml = parseXML (presetFile);
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (diFile));
        if (! xml || ! xml->hasTagName ("Preset") || ! reader || target.exists()
            || reader->sampleRate != kSampleRate || reader->lengthInSamples > kSampleRate * 120)
            return false;

        const TemporaryFile directory;
        const ScopeGuard cleanup { [&] { directory.getFile().deleteRecursively(); } };
        Rig rig (directory.getFile());
        rig.onStatus = [] (const String& message) { info (message); };
        auto& engine = rig.getEngine();
        engine.prepare (kSampleRate, kBlockSize);
        engine.setOutputGainDb (0.0f);
        const auto preset = ValueTree::fromXml (*xml);
        rig.applyPreset (preset);
        if (! pumpUntil ([&] {
            if (rig.isSwitchingPreset()) return false;
            for (int a = 0; a < AmpSection::numAmps; ++a)
                if (rig.getAmpController (a).isBusy()) return false;
            for (int b = 0; b < numBlocks; ++b)
                for (int s = 0; s < ChainBlock::maxPlugins; ++s)
                    if (rig.getBlockController (blockIdFromIndex (b), s).isBusy()) return false;
            return true;
        }, 60000)) return false;
        for (const auto& plug : preset.getChildWithName ("Amp"))
            if (plug.hasType ("Plugin") && ! engine.getAmp().hasAmpSource ((int) plug.getProperty ("index", 0)))
                return false;

        // Match a mono device input, with warm-up silence and time for the tail.
        const int lead = roundToInt (kSampleRate);
        const int count = (int) reader->lengthInSamples;
        const int length = lead + count + roundToInt (kSampleRate * 5);
        std::vector<float> input ((size_t) (length + kBlockSize - 1) / kBlockSize * kBlockSize, 0.0f);
        float* mono[] = { input.data() + lead };
        if (! reader->read (mono, 1, 0, count)) return false;
        const auto output = render (engine, input);
        if (! allFinite (output)) return false;
        const float* stereo[] = { output.left.data() + lead, output.right.data() + lead };
        std::unique_ptr<OutputStream> stream = target.createOutputStream();
        auto options = AudioFormatWriterOptions().withSampleRate (kSampleRate).withNumChannels (2).withBitsPerSample (24);
        auto writer = WavAudioFormat().createWriterFor (stream, options);
        return writer && writer->writeFromFloatArrays (stereo, 2, length - lead);
    }

    float paramValue (AudioEngine& e, BlockId id, const String& paramId)
    {
        auto& p = e.getBlock (id).getParameters();
        return p.get (p.indexOf (paramId));
    }

    void runRigTests (const Array<PluginDescription>& plugins)
    {
        std::cout << "\n== Commands and key bindings ==" << std::endl;

        {
            HeldKeyFilter filter;
            const KeyPress a ('a'), b ('b');
            auto down = true;
            const auto isDown = [&] (int) { return down; };

            const auto first = filter.isRepeat (a);
            const auto repeat = filter.isRepeat (a);
            filter.update (isDown);
            const auto stillHeld = filter.isRepeat (a);
            down = false;
            filter.update (isDown);
            const auto pressedAgain = filter.isRepeat (a);
            const auto otherKey = filter.isRepeat (b);

            check (! first && repeat && stillHeld && ! pressedAgain && ! otherKey,
                   "a held key runs its command once; releasing it or pressing another key runs it again");
        }

        {
            auto allRoundTrip = true;

            for (const auto& c : Command::allBindable())
                allRoundTrip &= Command::fromId (c.toId()) == c;

            check (allRoundTrip, "every command survives text id round trip (settings file format)");
        }
        {
            KeyBindings keys;
            using T = Command::Type;
            const auto is = [&] (int keyCode, Command expected)
            {
                const auto found = keys.find (KeyPress (keyCode));
                return found.has_value() && *found == expected;
            };
            const auto system = [] (const KeyPress& key, Command expected)
            {
                const auto* found = KeyBindings::findSystem (key);
                return found != nullptr && found->action == KeyBindings::SystemKey::Action::command && found->command == expected;
            };

            check (is ('q', { T::toggleBlock, (int) BlockId::compressor }) && is ('W', { T::toggleBlock, (int) BlockId::kst })
                     && is ('e', { T::toggleBlock, (int) BlockId::delay }) && is ('r', { T::toggleBlock, (int) BlockId::reverb })
                     && is ('b', { T::toggleAmpChannel, 0 }) && ! keys.find (KeyPress ('z')) && ! keys.find (KeyPress ('1')),
                   "default keys: Q/W/E/R pedals, B/N amps (letters case-insensitive); scenes and presets are not pedal keys");

            check (system (KeyPress ('1'), { T::selectScene, 0 }) && system (KeyPress ('8'), { T::selectScene, 7 })
                     && system (KeyPress (KeyPress::numberPad3), { T::selectScene, 2 }) && ! KeyBindings::findSystem (KeyPress ('9'))
                     && system (KeyPress ('M'), { T::toggleMute, 0 }) && system (KeyPress ('j'), { T::toggleMetronome, 0 })
                     && system (KeyPress (KeyPress::rightKey), { T::nextPreset, 0 }) && system (KeyPress (']'), { T::bankUp, 0 })
                     && KeyBindings::findSystem (KeyPress ('s', ModifierKeys::ctrlModifier, 0)) != nullptr
                     && KeyBindings::findSystem (KeyPress ('s')) == nullptr,
                   "system keys: 1-8 (number pad too) scenes, M mute, J click, arrows presets, ] bank, Ctrl+S save (S alone is free)");

            // On Windows the function and arrow keys carry a flag above 16 bits; folding them as wide characters made
            // F2 equal Q, F11 equal Z and the left arrow equal '%'.
            check (KeyBindings::findSystem (KeyPress ('z')) == nullptr && KeyBindings::findSystem (KeyPress ('%')) == nullptr
                     && ! keys.find (KeyPress (KeyPress::F2Key)) && KeyBindings::findSystem (KeyPress (KeyPress::F11Key)) != nullptr,
                   "function and arrow keys are never taken for letters");

            const auto duplicate = keys.assign ({ T::toggleBlock, (int) BlockId::modulation }, KeyPress ('q'));
            check (duplicate.isNotEmpty() && is ('q', { T::toggleBlock, (int) BlockId::compressor }),
                   "assigning a key that is already used is refused", duplicate);

            const auto reserved = keys.assign ({ T::toggleBlock, (int) BlockId::modulation }, KeyPress (KeyPress::escapeKey));
            const auto fixed = keys.assign ({ T::toggleBlock, (int) BlockId::modulation }, KeyPress ('m'));
            const auto ctrl = keys.assign ({ T::toggleBlock, (int) BlockId::modulation }, KeyPress ('o', ModifierKeys::ctrlModifier, 0));
            const auto systemCommand = keys.assign ({ T::toggleMute, 0 }, KeyPress ('o'));
            check (reserved.isNotEmpty() && fixed.isNotEmpty() && ctrl.isNotEmpty() && systemCommand.isNotEmpty()
                     && keys.getKey ({ T::toggleMute, 0 }) == KeyPress ('m'),
                   "Esc, M (fixed), Ctrl+O and re-keying mute are refused", fixed);

            check (keys.assign ({ T::toggleBlock, (int) BlockId::modulation }, KeyPress ('p')).isEmpty()
                     && is ('p', { T::toggleBlock, (int) BlockId::modulation }) && ! keys.find (KeyPress ('t')).has_value(),
                   "a free key can be bound and re-binding a command releases its old key");

            check (keys.move ({ T::toggleBlock, (int) BlockId::str }, KeyPress ('q')).isEmpty()
                     && is ('q', { T::toggleBlock, (int) BlockId::str }) && ! keys.getKey ({ T::toggleBlock, (int) BlockId::compressor }).isValid(),
                   "move: a used key moves to the new pedal and leaves the old one without a key");

            check (keys.movePreset ("Song A", KeyPress (KeyPress::F2Key)).isEmpty() && keys.findPreset (KeyPress (KeyPress::F2Key)) == "Song A"
                     && is ('q', { T::toggleBlock, (int) BlockId::str }) && is ('w', { T::toggleBlock, (int) BlockId::kst })
                     && keys.move ({ T::toggleBlock, (int) BlockId::klt }, KeyPress (KeyPress::F2Key)).isEmpty()
                     && keys.findPreset (KeyPress (KeyPress::F2Key)).isEmpty() && keys.movePreset ("Song A", KeyPress ('u')).isNotEmpty(),
                   "preset keys: F2 recalls a preset without touching Q or W, moves back to a pedal, and U (tuner) is refused");

            using View = KeyBindings::View;
            check (keys.findForView (KeyPress ('2'), View::bank) == Command { T::selectPreset, 1 }
                     && keys.findForView (KeyPress ('2'), View::performance) == Command { T::selectScene, 1 }
                     && keys.findForView (KeyPress (KeyPress::numberPad8), View::bank) == Command { T::selectPreset, 7 }
                     && ! keys.findForView (KeyPress ('9'), View::bank) && ! keys.findForView (KeyPress ('2'), View::editor),
                   "classic screens: number keys still pick bank presets and performance scenes");

            keys.movePreset ("Edge Song", KeyPress (KeyPress::F4Key));
            KeyBindings reloaded;
            reloaded.fromValueTree (keys.toValueTree());
            check (reloaded.toValueTree().isEquivalentTo (keys.toValueTree()) && reloaded.findPreset (KeyPress (KeyPress::F4Key)) == "Edge Song",
                   "key bindings, preset keys included, survive save/load");

            // A settings file from before the system keys were fixed: its scene, preset-slot and practice keys go,
            // the player's pedal keys stay, and pedals it never mentioned get their defaults.
            ValueTree old ("KeyBindings");
            for (const auto& [command, key] : std::initializer_list<std::pair<const char*, const char*>> {
                     { "selectScene:A", "z" }, { "toggleMute", "u" }, { "selectPreset:1", "1" }, { "toggleBlock:delay", "x" } })
            {
                ValueTree b ("Binding");
                b.setProperty ("command", command, nullptr);
                b.setProperty ("key", key, nullptr);
                old.appendChild (b, nullptr);
            }

            KeyBindings upgraded;
            upgraded.fromValueTree (old);
            check (! upgraded.find (KeyPress ('z')) && ! upgraded.find (KeyPress ('u')) && ! upgraded.find (KeyPress ('1'))
                     && upgraded.find (KeyPress ('x')) == Command { T::toggleBlock, (int) BlockId::delay }
                     && upgraded.find (KeyPress ('q')) == Command { T::toggleBlock, (int) BlockId::compressor }
                     && upgraded.getKey ({ T::toggleMute, 0 }) == KeyPress ('m'),
                   "older saved keys: fixed keys dropped, the player's pedal keys kept, missing pedals get defaults");

            KeyBindings cleared;
            cleared.clear ({ T::toggleBlock, (int) BlockId::compressor });
            KeyBindings reloadedCleared;
            reloadedCleared.fromValueTree (cleared.toValueTree());
            check (! reloadedCleared.getKey ({ T::toggleBlock, (int) BlockId::compressor }).isValid(),
                   "a key the player cleared stays cleared after restart");
        }

        std::cout << "\n== Scenes and presets ==" << std::endl;

        const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_presets");
        presetDir.deleteRecursively();   // our own temporary folder

        {
            Rig rig (presetDir);
            auto& e = rig.getEngine();
            const auto on = [&] (BlockId id) { return e.getBlock (id).isEnabled(); };

            const auto startingScenes = rig.capturePreset().getChildWithName ("Scenes");
            bool strInEveryScene = on (BlockId::str) && startingScenes.getNumChildren() > 0;
            for (const auto& scene : startingScenes)
                strInEveryScene &= (bool) scene.getProperty ("str");
            check (strInEveryScene, "STR starts on across a new rig's scenes");

            rig.selectScene (1);
            check (on (BlockId::compressor) && on (BlockId::kst) && on (BlockId::delay) && ! on (BlockId::reverb) && ! on (BlockId::modulation),
                   "scene B (Crunch) = comp, KST, delay on; mod, reverb off");

            rig.execute ({ Command::Type::selectScene, 2 });
            check (on (BlockId::modulation) && on (BlockId::delay) && on (BlockId::reverb) && ! on (BlockId::kst),
                   "scene C via command = comp, mod, delay, reverb on; KST off");

            rig.execute ({ Command::Type::toggleBlock, (int) BlockId::reverb });
            rig.selectScene (0);
            rig.selectScene (2);
            check (! on (BlockId::reverb), "a stomp toggled inside a scene is remembered by that scene");

            // Per-scene parameter override (data model ready for UI later).
            const auto baseTime = paramValue (e, BlockId::delay, "time");
            {
                auto sceneList = rig.capturePreset().getChildWithName ("Scenes");
                auto tree = sceneList.getChild (3).createCopy();
                ValueTree o ("Override");
                o.setProperty ("block", "delay", nullptr);
                o.setProperty ("param", "time", nullptr);
                o.setProperty ("value", 640.0f, nullptr);
                tree.appendChild (o, nullptr);
                auto preset = rig.capturePreset();
                auto scenes = preset.getChildWithName ("Scenes");
                scenes.removeChild (3, nullptr);
                scenes.addChild (tree, 3, nullptr);
                rig.applyPreset (preset);
                pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            }

            rig.selectScene (3);
            const auto inD = paramValue (e, BlockId::delay, "time");
            rig.selectScene (0);
            const auto inA = paramValue (e, BlockId::delay, "time");
            check (inD == 640.0f && inA == baseTime, "scene parameter override applies in its scene and is undone outside it",
                   "delay time D " + String (inD) + " ms, A " + String (inA) + " ms");

            //== Pedal footswitches and Amp A/B are remembered per scene
            {
                rig.selectScene (1);
                auto& kst = e.getBlock (BlockId::kst).getParameters();
                const auto boostIndex = kst.indexOf ("boostOn");
                kst.set (boostIndex, 1.0f);
                rig.parameterEdited (BlockId::kst, boostIndex);
                rig.toggleAmpChannel (1);   // Amp B off in scene B

                rig.selectScene (0);
                const auto boostInA = kst.get (boostIndex);
                const auto ampBInA = e.getAmp().isAmpOn (1);
                rig.selectScene (1);
                check (boostInA == 0.0f && ampBInA && kst.get (boostIndex) == 1.0f && ! e.getAmp().isAmpOn (1),
                       "KST boost footswitch and Amp B on/off are remembered per scene");

                // Reset (the block's menu) in scene B has to last when the scene is recalled.
                kst.resetToDefaults ([&] (int index) { rig.parameterEdited (BlockId::kst, index); });
                rig.selectScene (0);
                rig.selectScene (1);
                check (kst.get (boostIndex) == 0.0f, "Reset on a pedal stays after recalling the scene");

                kst.set (boostIndex, 1.0f);
                rig.parameterEdited (BlockId::kst, boostIndex);
                rig.selectScene (0);
            }

            //== Chain order: move the delay in front of the STR
            {
                const auto before = rig.getChainOrder();
                const auto from = (int) (std::find (before.begin(), before.end(), (int) BlockId::delay) - before.begin());
                rig.moveUnit (from, 2);
                const auto after = rig.getChainOrder();
                check (after[2] == (int) BlockId::delay && AudioEngine::isValidOrder (after),
                       "moving a block changes the chain order (delay now 3rd)");
            }

            //== Presets
            setParam (e.getBlock (BlockId::delay), "feedback", 61.0f);
            e.setPresetLevelDb (-3.0f);
            const auto firstIndex = rig.savePresetAs ("Clean Practice");
            setParam (e.getBlock (BlockId::delay), "feedback", 12.0f);
            rig.selectScene (1);
            const auto secondIndex = rig.savePresetAs ("Crunch Practice");

            check (firstIndex == 0 && secondIndex == 1 && presetDir.getChildFile ("Clean Practice.egpreset").existsAsFile(),
                   "Save As writes preset files into bank positions 1 and 2");

            rig.execute ({ Command::Type::selectPreset, 0 });
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            check (paramValue (e, BlockId::delay, "feedback") == 61.0f && e.getPresetLevelDb() == -3.0f
                     && rig.getPresetName() == "Clean Practice" && ! rig.isModified(),
                   "preset 1 (key 1) restores its parameters, level and name");
            check (rig.getChainOrder()[2] == (int) BlockId::delay, "preset restores its chain order");

            check (rig.getCurrentScene() == 0 && on (BlockId::reverb) && ! rig.getScene (2).blockOn[(size_t) BlockId::reverb],
                   "preset restores its scene (A, reverb on) and scene C still remembers the reverb toggled off");

            rig.execute ({ Command::Type::nextPreset, 0 });
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            check (rig.getCurrentPresetIndex() == 1 && rig.getCurrentScene() == 1 && paramValue (e, BlockId::delay, "feedback") == 12.0f,
                   "next preset loads preset 2 in its saved scene (B)");

            rig.execute ({ Command::Type::selectPreset, 3 });
            check (rig.getCurrentPresetIndex() == 1, "selecting an empty bank position keeps the current preset");

            //== Saving while a switch is running must not put the old sound into the new preset's file
            {
                const auto file = presetDir.getChildFile ("Clean Practice.egpreset");
                const auto before = file.loadFileAsString();
                rig.selectPreset (0);
                const auto refused = ! rig.saveCurrentPreset() && rig.savePresetAs ("During switch") < 0;
                pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
                check (refused && file.loadFileAsString() == before && rig.getPresets().size() == 2,
                       "Save and Save As are refused during a preset switch; the preset file is untouched");

                //== A delete confirmed after the preset changed (MIDI behind the dialog) deletes nothing
                const auto shown = rig.getPresets().getFileName (1);
                const auto refusedDelete = ! rig.deleteCurrentPreset (shown);
                check (refusedDelete && rig.getPresets().size() == 2 && presetDir.getChildFile (shown).existsAsFile(),
                       "deleting a preset that is no longer the current one is refused");

                rig.selectPreset (1);
                pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            }

            //== Session: unsaved edits survive a restart
            setParam (e.getBlock (BlockId::str), "drive", 77.0f);
            rig.markModified();
            const auto session = rig.captureSession();

            Rig restarted (presetDir);
            restarted.restoreSession (session);
            pumpUntil ([&] { return ! restarted.isSwitchingPreset(); }, 3000);
            check (paramValue (restarted.getEngine(), BlockId::str, "drive") == 77.0f && restarted.isModified()
                     && restarted.getCurrentPresetIndex() == 1 && restarted.getCurrentScene() == 1,
                   "session restore after restart keeps unsaved edits, preset position and scene");

            //== Fade: preset switching fades the output out and back in.
            check (restarted.getEngine().getTransitionLevel() >= 0.0f && ! restarted.isSwitchingPreset(),
                   "preset switch completes and releases the transition fade");
        }

        //== With a real plug-in in the amp slot: scenes and same-plug-in presets never reload it.
        for (const auto& d : plugins)
        {
            std::cout << "\n== Scenes/presets with " << d.name << " in the amp slot ==" << std::endl;
            presetDir.deleteRecursively();

            Rig rig (presetDir);
            auto& amp = rig.getAmpController();
            amp.load (d);
            const auto loaded = pumpUntil ([&] { return amp.isLoaded() && ! amp.isBusy(); }, 15000);
            check (loaded, "amp plug-in loaded through the rig");

            if (! loaded)
                continue;

            MessageManager::getInstance()->runDispatchLoopUntil (1500);   // let the plug-in finish initialising
            auto* instance = rig.getEngine().getAmp().getSlot (0).getPlugin();

            for (int s : { 1, 2, 3, 0 })
                rig.selectScene (s);

            check (rig.getEngine().getAmp().getSlot (0).getPlugin() == instance && ! amp.isBusy(),
                   "switching scenes A-D never reloads or re-states the amp plug-in");

            // Two presets with the same plug-in but different states.
            auto* param = instance->getParameters().isEmpty() ? nullptr : instance->getParameters().getFirst();

            if (param != nullptr)
                param->setValueNotifyingHost (0.2f);

            rig.savePresetAs ("Amp A");

            if (param != nullptr)
                param->setValueNotifyingHost (0.8f);

            rig.savePresetAs ("Amp B");

            rig.selectPreset (0);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 8000);
            const auto sameInstance = rig.getEngine().getAmp().getSlot (0).getPlugin() == instance;
            const auto valueA = param != nullptr ? param->getValue() : -1.0f;

            rig.selectPreset (1);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 8000);
            const auto valueB = param != nullptr ? param->getValue() : -1.0f;

            check (sameInstance && rig.getEngine().getAmp().getSlot (0).getPlugin() == instance,
                   "switching presets that use the same plug-in keeps the instance (no reload)");
            const auto followed = param != nullptr && std::abs (valueA - 0.2f) < 0.01f && std::abs (valueB - 0.8f) < 0.01f;
            const auto detail = param != nullptr ? "'" + param->getName (32) + "' A " + String (valueA, 2) + ", B " + String (valueB, 2) : String();

            if (opaquePlugins.contains (d.name))
                info ("UNVERIFIED: whether this running plug-in switches its model on a new state cannot be measured "
                      "(its parameters are unassigned macros, its state holds per-instance data): listening test needed. " + detail);
            else
                check (param == nullptr || followed, "...and applies each preset's plug-in state", detail);

            // Fallback path: reload the amp on preset change (fresh instance + verified restore).
            rig.setReloadAmpOnPresetChange (true);
            rig.selectPreset (0);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 15000);
            check (rig.getEngine().getAmp().getSlot (0).getPlugin() != nullptr && rig.getEngine().getAmp().getSlot (0).getPlugin() != instance && ! amp.isBusy(),
                   "fallback 'reload amp on preset change' re-creates the plug-in with the preset's state");
        }

        presetDir.deleteRecursively();
    }


    //==============================================================================
    double harmonicRatioDb (const std::vector<float>& v, double fundamental)
    {
        const auto from = at (0.5), to = at (1.0);
        const auto h1 = toneMagnitude (v, from, to, fundamental);
        const auto h2 = toneMagnitude (v, from, to, fundamental * 2.0);
        const auto h3 = toneMagnitude (v, from, to, fundamental * 3.0);
        return dB (std::sqrt (h2 * h2 + h3 * h3) / jmax (h1, 1.0e-12));
    }

    //==============================================================================
    //  Measured as the reference recordings were (the reference recordings, scripts/analyze.py).

    /** A played guitar DI standing in for a real one (as docs/reference/scripts/make_di.py): Karplus-Strong strings
        plucked as a triangle, a magnetic pickup (velocity, position comb, ~2.8 kHz roll-off). Strummed eighths over
        G D Em C peaking at -20 dBFS, then a single-note line about 6 dB under them. */
    std::vector<float> makePlayedGuitar()
    {
        Random random (7);
        std::vector<float> strums ((size_t) (8.5 * kSampleRate), 0.0f), line ((size_t) (6.5 * kSampleRate), 0.0f);

        const auto pluck = [&] (std::vector<float>& track, double start, double hz, double seconds, float strength, double pick)
        {
            const auto period = jmax (2, roundToInt (kSampleRate / hz));
            const auto t60 = 5.0 * std::pow (82.0 / hz, 0.35);
            const auto g = std::pow (10.0, -3.0 / (t60 * hz));
            std::vector<double> loop ((size_t) period);

            for (int i = 0; i < period; ++i)
            {
                const auto x = (double) i / period;
                loop[(size_t) i] = (x < pick ? x / pick : (1.0 - x) / (1.0 - pick)) - 0.5 + 0.04 * (random.nextDouble() * 2.0 - 1.0);
            }

            const auto length = (size_t) (seconds * kSampleRate);
            const auto fade = (size_t) (0.04 * kSampleRate);
            const auto comb = (size_t) jmax (1, (int) (0.12 * period));
            std::vector<double> velocity (length);
            double previous = 0.0;

            for (size_t n = 0; n < length; ++n)
            {
                const auto i = n % (size_t) period;
                const auto y = loop[i];
                loop[i] = g * 0.5 * (y + loop[(i + 1) % (size_t) period]);
                velocity[n] = y - previous;
                previous = y;
            }

            const auto first = (size_t) (start * kSampleRate);

            for (size_t n = 0; n < length && first + n < track.size(); ++n)
            {
                auto v = velocity[n] - (n >= comb ? 0.35 * velocity[n - comb] : 0.0);
                if (n + fade > length)
                    v *= (double) (length - n) / (double) fade;
                track[first + n] += (float) (v * strength);
            }
        };

        const auto hz = [] (int midi) { return 440.0 * std::pow (2.0, (midi - 69) / 12.0); };
        const std::vector<std::vector<int>> chords { { 43, 47, 50, 55, 59, 67 }, { 50, 57, 62, 66 },
                                                     { 40, 47, 52, 55, 59, 64 }, { 48, 52, 55, 60, 64 } };
        double t = 0.0;

        for (const auto& chord : chords)
            for (int k = 0; k < 8; ++k)
            {
                // Down strokes ring every string low to high; up strokes catch the top four, high to low.
                const auto down = k % 2 == 0;
                const std::vector<int> notes = down ? chord : std::vector<int> (chord.rbegin(), chord.rbegin() + 4);

                for (size_t j = 0; j < notes.size(); ++j)
                    pluck (strums, t + (double) j * (down ? 0.009 : 0.007), hz (notes[j]), 0.55, down ? 1.0f : 0.6f, 0.18);

                t += k % 4 != 3 ? 0.25 : 0.5;
            }

        t = 0.1;
        for (const auto note : { 52, 55, 57, 59, 62, 64, 62, 59, 57, 55, 52, 55, 57, 59, 57, 55 })
        {
            pluck (line, t, hz (note), 0.42, 0.9f, 0.12);
            t += 0.36;
        }

        // Pickup roll-off: two one-pole low-passes at 2.8 kHz.
        std::vector<float> out (strums);
        out.resize (strums.size() + (size_t) (0.6 * kSampleRate), 0.0f);
        const auto strumPeak = jmax (std::abs (FloatVectorOperations::findMinimum (strums.data(), (int) strums.size())),
                                     FloatVectorOperations::findMaximum (strums.data(), (int) strums.size()));
        const auto linePeak = jmax (std::abs (FloatVectorOperations::findMinimum (line.data(), (int) line.size())),
                                    FloatVectorOperations::findMaximum (line.data(), (int) line.size()));
        for (auto& v : out) v /= strumPeak;
        for (const auto v : line) out.push_back (v / linePeak * 0.5f);

        const auto a = std::exp (-MathConstants<double>::twoPi * 2800.0 / kSampleRate);
        double s1 = 0.0, s2 = 0.0;
        for (auto& v : out)
        {
            s1 = (1.0 - a) * v + a * s1;
            s2 = (1.0 - a) * s1 + a * s2;
            v = (float) s2;
        }

        const auto peak = jmax (std::abs (FloatVectorOperations::findMinimum (out.data(), (int) out.size())),
                                FloatVectorOperations::findMaximum (out.data(), (int) out.size()));
        FloatVectorOperations::multiply (out.data(), Decibels::decibelsToGain (-20.0f) / peak, (int) out.size());
        return out;
    }

    /** How loud the playing sounds: the mean level of the loudest 30% of 100 ms frames (quiet tails and gaps do not
        count), within 35 dB of the loudest frame. */
    double playedLevelDb (const std::vector<float>& v)
    {
        const auto hop = (size_t) (0.1 * kSampleRate);
        std::vector<double> frames;

        for (size_t i = 0; i + hop <= v.size(); i += hop)
        {
            double sum = 0.0;
            for (size_t j = i; j < i + hop; ++j) sum += (double) v[j] * v[j];
            frames.push_back (dB (std::sqrt (sum / (double) hop) + 1.0e-12));
        }

        const auto top = *std::max_element (frames.begin(), frames.end());
        frames.erase (std::remove_if (frames.begin(), frames.end(), [top] (double f) { return f < top - 35.0; }), frames.end());
        std::sort (frames.begin(), frames.end());
        double sum = 0.0;
        const auto from = frames.size() * 7 / 10;
        for (auto i = from; i < frames.size(); ++i) sum += frames[i];
        return sum / (double) (frames.size() - from);
    }

    /** Distortion index: median spectral flatness 1-6 kHz over 85 ms frames of the playing (0 = pure tones; the
        reference's clean rig reads about 0.01, its drives 0.035 / 0.075 / 0.118). */
    double distortionIndex (const std::vector<float>& v)
    {
        constexpr int order = 12;
        constexpr int size = 1 << order;
        dsp::FFT fft (order);
        dsp::WindowingFunction<float> window ((size_t) size, dsp::WindowingFunction<float>::hann, false);
        std::vector<float> buffer ((size_t) size * 2);
        std::vector<double> flatness;
        const auto loudest = dB ((double) jmax (std::abs (FloatVectorOperations::findMinimum (v.data(), (int) v.size())),
                                                FloatVectorOperations::findMaximum (v.data(), (int) v.size())));

        for (size_t start = 0; start + (size_t) size <= v.size(); start += (size_t) size / 2)
        {
            std::copy (v.begin() + (long) start, v.begin() + (long) start + size, buffer.begin());
            double sum = 0.0;
            for (int i = 0; i < size; ++i) sum += (double) buffer[(size_t) i] * buffer[(size_t) i];
            if (dB (std::sqrt (sum / size)) < loudest - 45.0)
                continue;

            std::fill (buffer.begin() + size, buffer.end(), 0.0f);
            window.multiplyWithWindowingTable (buffer.data(), (size_t) size);
            fft.performFrequencyOnlyForwardTransform (buffer.data());

            double logSum = 0.0, linSum = 0.0;
            int count = 0;
            for (int bin = (int) (1000.0 * size / kSampleRate); bin < (int) (6000.0 * size / kSampleRate); ++bin)
            {
                const auto power = (double) buffer[(size_t) bin] * buffer[(size_t) bin] + 1.0e-18;
                logSum += std::log (power);
                linSum += power;
                ++count;
            }
            flatness.push_back (std::exp (logSum / count) / (linSum / count));
        }

        std::sort (flatness.begin(), flatness.end());
        return flatness.empty() ? 0.0 : flatness[flatness.size() / 2];
    }

    Render renderBlock (BlockId id, const std::vector<float>& input,
                        const std::vector<std::pair<String, float>>& settings,
                        const std::function<void (size_t, ChainBlock&)>& beforeBlock = {})
    {
        auto e = makeEngineWith (id, true, false);
        auto& block = e->getBlock (id);

        for (const auto& [paramId, value] : settings)
            setParam (block, paramId, value);

        e->prepare (kSampleRate, kBlockSize);
        return render (*e, input, 2, 0, kBlockSize, beforeBlock ? [&] (size_t pos) { beforeBlock (pos, block); }
                                                                : std::function<void (size_t)>());
    }

    //==============================================================================
    //  --pedal-report <file.csv>: measures every drive pedal, its knobs and two-pedal stacks.
    //  Nothing is asserted; this is the data for voicing the models.
    /** A strummed chord peaking at `peak`: strings rich in harmonics up to ~6 kHz, the high
        ones dying first, as a guitar DI signal does. */
    std::vector<float> makeChordInput (double seconds, float peak)
    {
        std::vector<float> x ((size_t) (seconds * kSampleRate));
        const auto period = (size_t) (1.0 * kSampleRate);

        for (size_t i = 0; i < x.size(); ++i)
        {
            const auto t = (double) (i % period) / kSampleRate;
            double sum = 0.0;

            for (const auto f : { 82.41, 123.47, 164.81, 207.65, 246.94 })
                for (int h = 1; h <= 30; ++h)
                    sum += std::exp (-t * 3.0 * (1.0 + 0.35 * (h - 1)))
                             * std::sin (MathConstants<double>::twoPi * f * h * (double) i / kSampleRate) / (double) h;

            x[i] = (float) sum;
        }

        const auto range = FloatVectorOperations::findMinAndMax (x.data(), (int) x.size());
        const auto scale = peak / jmax (std::abs (range.getStart()), std::abs (range.getEnd()));
        FloatVectorOperations::multiply (x.data(), scale, (int) x.size());
        return x;
    }

    /** Power-weighted mean frequency: the "brightness" of the texture. */
    double spectralCentroid (const std::vector<float>& v)
    {
        constexpr int order = 14;
        constexpr int size = 1 << order;
        dsp::FFT fft (order);
        dsp::WindowingFunction<float> window ((size_t) size, dsp::WindowingFunction<float>::hann);
        std::vector<float> buffer ((size_t) size * 2);
        double weighted = 0.0, total = 0.0;

        for (size_t start = at (0.1); start + (size_t) size < v.size(); start += (size_t) size)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            std::copy (v.begin() + (long) start, v.begin() + (long) start + size, buffer.begin());
            window.multiplyWithWindowingTable (buffer.data(), (size_t) size);
            fft.performFrequencyOnlyForwardTransform (buffer.data());

            for (int bin = 1; bin < size / 2; ++bin)
            {
                const auto power = (double) buffer[(size_t) bin] * (double) buffer[(size_t) bin];
                weighted += power * (double) bin * kSampleRate / (double) size;
                total += power;
            }
        }

        return total > 0.0 ? weighted / total : 0.0;
    }

    /** Share of the signal's energy above `frequency`, in dB (presence, fizz). */
    double energyAboveDb (const std::vector<float>& v, double frequency)
    {
        constexpr int order = 14;
        constexpr int size = 1 << order;
        dsp::FFT fft (order);
        dsp::WindowingFunction<float> window ((size_t) size, dsp::WindowingFunction<float>::hann);
        std::vector<float> buffer ((size_t) size * 2);
        double above = 0.0, total = 0.0;

        for (size_t start = at (0.1); start + (size_t) size < v.size(); start += (size_t) size)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            std::copy (v.begin() + (long) start, v.begin() + (long) start + size, buffer.begin());
            window.multiplyWithWindowingTable (buffer.data(), (size_t) size);
            fft.performFrequencyOnlyForwardTransform (buffer.data());

            for (int bin = 1; bin < size / 2; ++bin)
            {
                const auto power = (double) buffer[(size_t) bin] * (double) buffer[(size_t) bin];
                total += power;

                if ((double) bin * kSampleRate / (double) size >= frequency)
                    above += power;
            }
        }

        return dB (std::sqrt (above / jmax (total, 1.0e-30)));
    }

    /** Energy that is not a harmonic of a steady tone (aliasing from the clipping), in dB. */
    double aliasingDb (const std::vector<float>& v, double fundamental)
    {
        constexpr int order = 15;
        constexpr int size = 1 << order;
        dsp::FFT fft (order);
        dsp::WindowingFunction<float> window ((size_t) size, dsp::WindowingFunction<float>::hann);
        std::vector<float> buffer ((size_t) size * 2);
        std::copy (v.end() - size, v.end(), buffer.begin());
        window.multiplyWithWindowingTable (buffer.data(), (size_t) size);
        fft.performFrequencyOnlyForwardTransform (buffer.data());

        double wanted = 0.0, unwanted = 0.0;
        const auto binWidth = kSampleRate / (double) size;

        for (int bin = 3; bin < size / 2; ++bin)
        {
            const auto frequency = (double) bin * binWidth;
            const auto harmonic = std::round (frequency / fundamental);
            const auto power = (double) buffer[(size_t) bin] * (double) buffer[(size_t) bin];
            (std::abs (frequency - harmonic * fundamental) < 5.0 * binWidth ? wanted : unwanted) += power;
        }

        return dB (std::sqrt (unwanted / jmax (wanted, 1.0e-30)));
    }

    double peakOf (const std::vector<float>& v)
    {
        const auto range = FloatVectorOperations::findMinAndMax (v.data(), (int) v.size());
        return jmax (std::abs ((double) range.getStart()), std::abs ((double) range.getEnd()));
    }

    using Settings = std::vector<std::pair<String, float>>;
    struct PedalSetup { BlockId id; Settings settings; };

    Render renderPedals (const std::vector<PedalSetup>& pedals, const std::vector<float>& input)
    {
        AudioEngine e;
        e.setOutputGainDb (0.0f);

        for (const auto& pedal : pedals)
        {
            auto& block = e.getBlock (pedal.id);
            block.setEnabled (true);

            for (const auto& [id, value] : pedal.settings)
                setParam (block, id, value);
        }

        e.prepare (kSampleRate, kBlockSize);
        return render (e, input);
    }

    void reportRow (std::ofstream& csv, const String& section, const String& name, const std::vector<PedalSetup>& pedals)
    {
        std::vector<double> loudness;
        String cells;

        for (const auto peakDb : { -30.0f, -20.0f, -12.0f })
        {
            const auto peak = Decibels::decibelsToGain (peakDb);
            const auto chord = makeChordInput (2.0, peak);
            const auto out = renderPedals (pedals, chord);
            const auto gain = dB (rms (out.left) / rms (chord));
            const auto crestChange = dB (peakOf (out.left) / rms (out.left)) - dB (peakOf (chord) / rms (chord));
            const auto thd = harmonicRatioDb (renderPedals (pedals, makeSine (220.0, 1.0, peak)).left, 220.0);
            loudness.push_back (dB (rms (out.left)));

            cells << String (gain, 1) << "," << String (dB (peakOf (out.left)), 1) << "," << String (crestChange, 1) << ","
                  << String (thd, 1) << "," << String (spectralCentroid (out.left) / spectralCentroid (chord), 2) << ","
                  << String (energyAboveDb (out.left, 1500.0) - energyAboveDb (chord, 1500.0), 1) << ","
                  << String (energyAboveDb (out.left, 5000.0) - energyAboveDb (chord, 5000.0), 1) << ",";
        }

        const auto high = renderPedals (pedals, makeSine (2637.0, 1.0, Decibels::decibelsToGain (-20.0f)));
        csv << section << "," << name << "," << cells << String (loudness[2] - loudness[0], 1) << ","
            << String (aliasingDb (high.left, 2637.0), 1) << "\n";
    }

    void runPedalReport (const File& file)
    {
        const struct Drive { BlockId id; String name, gainKnob; Settings base; } drives[] {
            { BlockId::str,      "STR",        "drive",    {} },
            { BlockId::kst,  "KST",    "gain",     {} },
            { BlockId::dbd,   "DBD",     "gain",     {} },
            { BlockId::cpd,       "CPD",         "compand",  {} },
            { BlockId::klt,       "KLT",         "gain",     {} },
            { BlockId::jry,     "JRY",       "gain",     {} },
            { BlockId::kot, "KOT",   "redDrive", {} },
        };

        std::ofstream csv (file.getFullPathName().toStdString());
        csv << "section,name";

        for (const auto* level : { "-30", "-20", "-12" })
            csv << ",gain" << level << ",peak" << level << ",crest" << level << ",thd" << level << ",bright" << level
                << ",presence" << level << ",fizz" << level;

        csv << ",outRange,alias\n";

        //== Each pedal at its defaults, plus the internal circuits
        for (const auto& d : drives)
            reportRow (csv, "default", d.name, { { d.id, d.base } });

        //== With a preset beside the report (<report>.preset), each pedal at that preset's values too
        if (const auto preset = parseXML (file.withFileExtension ("preset")))
            for (const auto& d : drives)
                for (const auto* block : preset->getChildWithTagNameIterator ("Block"))
                    if (block->getStringAttribute ("id") == getBlockInfo (d.id).key)
                        if (const auto* params = block->getChildByName ("Params"))
                        {
                            Settings settings;
                            for (int i = 0; i < params->getNumAttributes(); ++i)
                                settings.push_back ({ params->getAttributeName (i), (float) params->getAttributeValue (i).getDoubleValue() });
                            reportRow (csv, "preset", d.name, { { d.id, settings } });
                        }

        //== ...and every scene of that preset: its compressor and drives in chain order, scene changes applied
        if (const auto preset = parseXML (file.withFileExtension ("preset")))
            if (const auto* scenes = preset->getChildByName ("Scenes"))
                for (const auto* scene : scenes->getChildWithTagNameIterator ("Scene"))
                {
                    std::vector<PedalSetup> chain;
                    for (const auto id : { BlockId::compressor, BlockId::str, BlockId::kst, BlockId::dbd, BlockId::cpd,
                                           BlockId::klt, BlockId::jry, BlockId::kot })
                    {
                        const auto key = getBlockInfo (id).key;
                        if (! scene->getBoolAttribute (key))
                            continue;
                        Settings settings;
                        for (const auto* block : preset->getChildWithTagNameIterator ("Block"))
                            if (block->getStringAttribute ("id") == key)
                                if (const auto* params = block->getChildByName ("Params"))
                                    for (int i = 0; i < params->getNumAttributes(); ++i)
                                        settings.push_back ({ params->getAttributeName (i), (float) params->getAttributeValue (i).getDoubleValue() });
                        for (const auto* o : scene->getChildWithTagNameIterator ("Override"))
                            if (o->getStringAttribute ("block") == key)
                                settings.push_back ({ o->getStringAttribute ("param"), (float) o->getDoubleAttribute ("value") });
                        chain.push_back ({ id, settings });
                    }
                    reportRow (csv, "scene", scene->getStringAttribute ("name"), chain);
                }

        reportRow (csv, "default", "Compressor", { { BlockId::compressor, {} } });
        reportRow (csv, "default", "KLT fuzz", { { BlockId::klt, { { "mode", 1.0f } } } });
        reportRow (csv, "circuits", "KST boost only", { { BlockId::kst, { { "driveOn", 0.0f }, { "boostOn", 1.0f } } } });
        reportRow (csv, "circuits", "KST drive+boost", { { BlockId::kst, { { "boostOn", 1.0f } } } });
        reportRow (csv, "circuits", "DBD boost only", { { BlockId::dbd, { { "driveOn", 0.0f }, { "boostOn", 1.0f } } } });
        reportRow (csv, "circuits", "DBD drive+boost", { { BlockId::dbd, { { "boostOn", 1.0f } } } });
        reportRow (csv, "circuits", "KOT yellow only", { { BlockId::kot, { { "redOn", 0.0f }, { "yellowOn", 1.0f } } } });
        reportRow (csv, "circuits", "KOT red+yellow", { { BlockId::kot, { { "yellowOn", 1.0f } } } });

        //== Every knob: the gain knob in steps, the others at both ends
        for (const auto& d : drives)
        {
            for (const auto percent : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
                reportRow (csv, "gainknob", d.name + " " + d.gainKnob + " " + String (percent, 0),
                           { { d.id, { { d.gainKnob, percent } } } });

            if (d.id == BlockId::klt)
                for (const auto percent : { 0.0f, 50.0f, 100.0f })
                    reportRow (csv, "gainknob", "KLT fuzz gain " + String (percent, 0), { { d.id, { { "mode", 1.0f }, { "gain", percent } } } });

            for (const auto& spec : createParameterSpecs (d.id))
            {
                if (spec.isSwitch || spec.isChoice() || spec.id == d.gainKnob)
                    continue;

                // Knobs of a circuit that is off by default are measured with it on
                Settings context;

                if ((d.id == BlockId::kst || d.id == BlockId::dbd) && (spec.id == "boost" || spec.id == "input"))
                    context = { { "boostOn", 1.0f } };
                else if (d.id == BlockId::kot && spec.id.startsWith ("yellow"))
                    context = { { "yellowOn", 1.0f } };
                else if (d.id == BlockId::klt && spec.id == "bias")
                    context = { { "mode", 1.0f } };

                for (const auto value : { spec.minValue, spec.maxValue })
                {
                    auto settings = context;
                    settings.push_back ({ spec.id, value });
                    reportRow (csv, "knob", d.name + " " + spec.id + (value == spec.minValue ? " min" : " max"), { { d.id, settings } });
                }
            }
        }

        //== Every pair of pedals, at their defaults and with both gain knobs up
        const auto count = (int) std::size (drives);

        for (int a = 0; a < count; ++a)
            for (int b = a + 1; b < count; ++b)
            {
                const auto& x = drives[a];
                const auto& y = drives[b];
                const auto name = x.name + " + " + y.name;
                reportRow (csv, "stack", name, { { x.id, x.base }, { y.id, y.base } });
                reportRow (csv, "stackhot", name, { { x.id, { { x.gainKnob, 80.0f } } }, { y.id, { { y.gainKnob, 80.0f } } } });
            }

        //== Level change by kind of playing (a single number hides that drives compress)
        std::cout << "pedal           strum-20  pluck-20  pluck-30  note-30  note-20  note-12" << std::endl;

        const auto line = [&] (const String& name, const std::vector<PedalSetup>& pedals)
        {
            String row = name.paddedRight (' ', 16);

            for (const auto& input : { makeChordInput (2.0, Decibels::decibelsToGain (-20.0f)),
                                       makeGuitarLikeInput (2.0, Decibels::decibelsToGain (-20.0f) / 1.2f),
                                       makeGuitarLikeInput (2.0, Decibels::decibelsToGain (-30.0f) / 1.2f),
                                       makeSine (220.0, 1.0, Decibels::decibelsToGain (-30.0f)),
                                       makeSine (220.0, 1.0, Decibels::decibelsToGain (-20.0f)),
                                       makeSine (220.0, 1.0, Decibels::decibelsToGain (-12.0f)) })
                row << String (dB (rms (renderPedals (pedals, input).left) / rms (input)), 1).paddedLeft (' ', 9);

            std::cout << row << std::endl;
        };

        for (const auto& d : drives)
            line (d.name, { { d.id, d.base } });

        line ("KLT fuzz", { { BlockId::klt, { { "mode", 1.0f } } } });
        line ("Compressor", { { BlockId::compressor, {} } });

        std::cout << "pedal report written to " << file.getFullPathName() << std::endl;
    }

    //==============================================================================
    //  --amp-report <file.csv> <preset>: the drive pedals in front of the amp saved in a preset
    //  (Amp A). The preset is only read. Levels are relative to the same signal with the amp alone.
    void runAmpReport (PluginLibrary& library, const File& file, const File& presetFile, const File& diFolder)
    {
        // Preset "none": no amp at all, what an amp with endless clean headroom would be fed
        const auto useAmp = presetFile.getFileName() != "none";
        const auto xml = useAmp ? parseXML (presetFile) : nullptr;
        const auto* ampNode = xml != nullptr ? xml->getChildByName ("Amp") : nullptr;
        const auto* pluginNode = ampNode != nullptr ? ampNode->getChildByName ("Plugin") : nullptr;

        std::unique_ptr<AudioPluginInstance> plugin;

        if (useAmp)
        {
            if (pluginNode == nullptr)
            {
                check (false, "preset has a hosted amp", presetFile.getFullPathName());
                return;
            }

            const auto found = library.addPluginFile (presetPluginFile (*pluginNode));

            if (found.isEmpty())
            {
                check (false, "the preset's amp VST3 found");
                return;
            }

            String error;
            plugin = library.createInstance (found.getReference (0), kSampleRate, kBlockSize, error);

            if (plugin == nullptr)
            {
                check (false, "amp plug-in created", error);
                return;
            }

            PluginLibrary::setState (*plugin, PluginLibrary::fromBase64 (pluginNode->getStringAttribute ("state")));
            MessageManager::getInstance()->runDispatchLoopUntil (8000);   // amp plug-ins may load their model on the message thread
        }

        const auto renderAmp = [&] (const std::vector<PedalSetup>& pedals, const std::vector<float>& input)
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);

            for (const auto& pedal : pedals)
            {
                auto& block = e.getBlock (pedal.id);
                block.setEnabled (true);

                for (const auto& [id, value] : pedal.settings)
                    setParam (block, id, value);
            }

            e.prepare (kSampleRate, kBlockSize);

            if (useAmp)
                e.getAmp().getSlot (0).setPlugin (std::move (plugin));

            // Run the amp in on this setup first: its input level meter/gate settle, tails of the last one die
            std::vector<float> lead ((size_t) (0.3 * kSampleRate), 0.0f);
            lead.insert (lead.end(), input.begin(), input.end());
            auto r = render (e, lead);

            if (useAmp)
                plugin = e.getAmp().getSlot (0).releasePlugin();

            r.left.erase (r.left.begin(), r.left.begin() + (long) (0.3 * kSampleRate));
            r.right.erase (r.right.begin(), r.right.begin() + (long) (0.3 * kSampleRate));
            return r;
        };

        struct Signal { String name; std::vector<float> samples; };
        std::vector<Signal> signals;

        if (diFolder.isDirectory())
        {
            // Recorded guitar: first 8 s at 48 kHz, peak -20 dBFS, and the same 8 dB harder
            AudioFormatManager formats;
            formats.registerBasicFormats();

            for (const auto& wav : diFolder.findChildFiles (File::findFiles, false, "*.wav", File::FollowSymlinks::no))
            {
                std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (wav));

                if (reader == nullptr)
                {
                    check (false, "DI file readable", wav.getFileName());
                    return;
                }

                std::vector<float> source ((size_t) reader->lengthInSamples);
                float* channels[] = { source.data() };
                reader->read (channels, 1, 0, (int) reader->lengthInSamples);

                const auto ratio = reader->sampleRate / kSampleRate;
                const auto length = jmin ((size_t) (8.0 * kSampleRate), (size_t) ((double) source.size() / ratio) - 64);
                std::vector<float> samples (length);
                WindowedSincInterpolator resampler;
                resampler.process (ratio, source.data(), samples.data(), (int) length);

                const auto scale = Decibels::decibelsToGain (-20.0f) / (float) peakOf (samples);

                for (auto& v : samples)
                    v *= scale;

                signals.push_back ({ wav.getFileNameWithoutExtension() + "-20", samples });

                for (auto& v : samples)
                    v *= Decibels::decibelsToGain (8.0f);

                signals.push_back ({ wav.getFileNameWithoutExtension() + "-12", samples });
            }
        }
        else
        {
            signals.push_back ({ "strum-20", makeChordInput (2.0, Decibels::decibelsToGain (-20.0f)) });
            signals.push_back ({ "strum-30", makeChordInput (2.0, Decibels::decibelsToGain (-30.0f)) });
            signals.push_back ({ "pluck-20", makeGuitarLikeInput (2.0, Decibels::decibelsToGain (-20.0f) / 1.2f) });
            signals.push_back ({ "pluck-30", makeGuitarLikeInput (2.0, Decibels::decibelsToGain (-30.0f) / 1.2f) });
            signals.push_back ({ "note-30",  makeSine (220.0, 2.0, Decibels::decibelsToGain (-30.0f)) });
        }

        struct Reference { double level, fizz, presence, centroid, crest; };
        std::vector<Reference> ampAlone;

        const auto measure = [] (const std::vector<float>& v)
        {
            return Reference { dB (rms (v)), energyAboveDb (v, 5000.0), energyAboveDb (v, 1500.0), spectralCentroid (v), dB (peakOf (v) / rms (v)) };
        };

        std::ofstream csv (file.getFullPathName().toStdString());
        csv << "section,name";

        for (const auto& signal : signals)
            for (const auto* column : { "level", "peak", "bright", "presence", "fizz", "crest" })
                csv << "," << column << signal.name;

        csv << "\n";

        std::cout << "amp alone:";

        for (const auto& signal : signals)
        {
            const auto out = renderAmp ({}, signal.samples);
            ampAlone.push_back (measure (out.left));
            csv << "amp," << signal.name << "," << String (ampAlone.back().level, 1) << "," << String (dB (peakOf (out.left)), 1) << ",,,,\n";
            std::cout << " " << signal.name << " " << String (ampAlone.back().level, 1) << " dBFS (peak " << String (dB (peakOf (out.left)), 1) << ")";

            check (rms (out.left) > 1.0e-4, "the saved amp makes sound with " + signal.name);
        }

        std::cout << std::endl;

        const auto row = [&] (const String& section, const String& name, const std::vector<PedalSetup>& pedals)
        {
            String cells, console = name.paddedRight (' ', 28);

            for (size_t i = 0; i < signals.size(); ++i)
            {
                const auto out = renderAmp (pedals, signals[i].samples);
                const auto m = measure (out.left);
                const auto& a = ampAlone[i];
                cells << "," << String (m.level - a.level, 1) << "," << String (dB (peakOf (out.left)), 1) << ","
                      << String (m.centroid / a.centroid, 2) << "," << String (m.presence - a.presence, 1) << ","
                      << String (m.fizz - a.fizz, 1) << "," << String (m.crest - a.crest, 1);
                console << String (m.level - a.level, 1).paddedLeft (' ', 11);
            }

            csv << section << "," << name << cells << "\n";
            csv.flush();
            std::cout << console << std::endl;
        };

        const struct Drive { BlockId id; String name, gainKnob; Settings base; } drives[] {
            { BlockId::str,      "STR",        "drive",    {} },
            { BlockId::kst,  "KST",    "gain",     {} },
            { BlockId::dbd,   "DBD",     "gain",     {} },
            { BlockId::cpd,       "CPD",         "compand",  {} },
            { BlockId::klt,       "KLT",         "gain",     {} },
            { BlockId::jry,     "JRY",       "gain",     {} },
            { BlockId::kot, "KOT",   "redDrive", {} },
        };

        std::cout << String ("level change").paddedRight (' ', 28);

        for (const auto& signal : signals)
            std::cout << signal.name.paddedLeft (' ', 11);

        std::cout << std::endl;

        for (const auto& d : drives)
            row ("default", d.name, { { d.id, d.base } });

        row ("default", "KLT fuzz", { { BlockId::klt, { { "mode", 1.0f } } } });
        row ("default", "Compressor", { { BlockId::compressor, {} } });

        for (const auto& d : drives)
            for (const auto percent : { 0.0f, 100.0f })
                row ("gainknob", d.name + " " + d.gainKnob + " " + String (percent, 0), { { d.id, { { d.gainKnob, percent } } } });

        const auto count = (int) std::size (drives);

        for (int a = 0; a < count; ++a)
            for (int b = a + 1; b < count; ++b)
            {
                const auto& x = drives[a];
                const auto& y = drives[b];
                const auto name = x.name + " + " + y.name;
                row ("stack", name, { { x.id, x.base }, { y.id, y.base } });
                row ("stackhot", name, { { x.id, { { x.gainKnob, 80.0f } } }, { y.id, { { y.gainKnob, 80.0f } } } });
            }

        // The plug-in must leave before the library goes away, as in the real shutdown order
        plugin.reset();
        std::cout << "amp report written to " << file.getFullPathName() << std::endl;
    }

    //==============================================================================
    //  --render-chains <folder> <preset|none> <di.wav> [sweep]: plays a guitar DI through the setups the reference recordings
    //  are compared on (the reference recordings): compressor and STR as the clean base, then each drive at
    //  its defaults on top, in front of both amps saved in the preset (or no amp). One stereo WAV per setup; the
    //  measuring is done on the files. The preset is only read.
    void runRenderChains (PluginLibrary& library, const File& folder, const File& presetFile, const File& diFile, bool sweep,
                          const String& only)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (diFile));

        if (reader == nullptr || reader->sampleRate != kSampleRate)
        {
            check (false, "DI file readable at 48 kHz", diFile.getFullPathName());
            return;
        }

        std::vector<float> di ((size_t) reader->lengthInSamples);
        float* channels[] = { di.data() };
        reader->read (channels, 1, 0, (int) reader->lengthInSamples);

        // Both amps of the preset, with its amp levels, pans and cabinet switches
        const auto useAmp = presetFile.getFileName() != "none";
        const auto xml = useAmp ? parseXML (presetFile) : nullptr;
        const auto* ampNode = xml != nullptr ? xml->getChildByName ("Amp") : nullptr;
        std::array<std::unique_ptr<AudioPluginInstance>, AmpSection::numAmps> plugins;

        if (useAmp)
        {
            const auto* firstPlugin = ampNode != nullptr ? ampNode->getChildByName ("Plugin") : nullptr;
            const auto found = firstPlugin != nullptr ? library.addPluginFile (presetPluginFile (*firstPlugin))
                                                      : Array<PluginDescription>();

            if (ampNode == nullptr || found.isEmpty())
            {
                check (false, "preset amp and its VST3 found", presetFile.getFullPathName());
                return;
            }

            int slot = 0;

            for (const auto* node : ampNode->getChildWithTagNameIterator ("Plugin"))
            {
                if (slot >= AmpSection::numAmps)
                    break;

                String error;
                auto& plugin = plugins[(size_t) slot++];
                plugin = library.createInstance (found.getReference (0), kSampleRate, kBlockSize, error);

                if (plugin == nullptr)
                {
                    check (false, "amp plug-in created", error);
                    return;
                }

                PluginLibrary::setState (*plugin, PluginLibrary::fromBase64 (node->getStringAttribute ("state")));
            }

            MessageManager::getInstance()->runDispatchLoopUntil (10000);   // amp plug-ins may load their models on the message thread
        }

        const Settings none;
        std::vector<std::pair<String, std::vector<PedalSetup>>> setups {
            { "bypass",         {} },
            { "comp",           { { BlockId::compressor, none } } },
            { "comp-parallel",  { { BlockId::compressor, { { "mode", 1.0f } } } } },
            { "comp-parallel-blend50", { { BlockId::compressor, { { "mode", 1.0f }, { "blend", 50.0f } } } } },
            { "comp-hard",      { { BlockId::compressor, { { "amount", 80.0f } } } } },
            { "comp-parallel-hard", { { BlockId::compressor, { { "mode", 1.0f }, { "amount", 80.0f } } } } },
            { "base",           { { BlockId::compressor, none }, { BlockId::str, none } } },
            { "kst",      { { BlockId::compressor, none }, { BlockId::str, none }, { BlockId::kst, none } } },
            { "dbd",       { { BlockId::compressor, none }, { BlockId::str, none }, { BlockId::dbd, none } } },
            { "dbd-boost", { { BlockId::compressor, none }, { BlockId::str, none },
                                  { BlockId::dbd, { { "boostOn", 1.0f } } } } },
            { "klt",           { { BlockId::compressor, none }, { BlockId::str, none }, { BlockId::klt, none } } },
            { "dbd-boost-into-drive", { { BlockId::compressor, none }, { BlockId::str, none },
                                             { BlockId::dbd, { { "boostOn", 1.0f }, { "order", 1.0f } } } } },
        };

        // With "sweep": each drive's gain knob in steps as well, to see where it meets the reference
        if (sweep)
            for (const auto& [id, name] : { std::pair { BlockId::kst, String ("kst") },
                                            std::pair { BlockId::dbd, String ("dbd") },
                                            std::pair { BlockId::klt, String ("klt") } })
                for (const auto percent : { 20.0f, 35.0f, 50.0f, 65.0f, 80.0f, 100.0f })
                    setups.push_back ({ "sweep-" + name + "-" + String (percent, 0),
                                        { { BlockId::compressor, none }, { BlockId::str, none },
                                          { id, { { "gain", percent } } } } });

        // With "sweep": the DBD's boost run into the drive (a gain boost), in steps of boost
        if (sweep)
            for (const auto boost : { 2.0f, 3.0f, 4.0f, 6.0f, 8.0f })
                setups.push_back ({ "boostsweep-" + String (boost, 0),
                                    { { BlockId::compressor, none }, { BlockId::str, none },
                                      { BlockId::dbd, { { "boostOn", 1.0f }, { "order", 1.0f }, { "boost", boost } } } } });

        // With "only=a,b": just the setups whose names start with one of those
        if (only.isNotEmpty())
        {
            const auto wanted = StringArray::fromTokens (only, ",", "");
            setups.erase (std::remove_if (setups.begin(), setups.end(), [&] (const auto& setup)
                          {
                              for (const auto& prefix : wanted)
                                  if (setup.first.startsWith (prefix))
                                      return false;
                              return true;
                          }), setups.end());
        }

        folder.createDirectory();
        WavAudioFormat wav;

        for (const auto& [name, pedals] : setups)
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);

            for (const auto& pedal : pedals)
            {
                auto& block = e.getBlock (pedal.id);
                block.setEnabled (true);

                for (const auto& [id, value] : pedal.settings)
                    setParam (block, id, value);
            }

            e.prepare (kSampleRate, kBlockSize);

            if (useAmp)
            {
                e.getAmp().fromValueTree (ValueTree::fromXml (*ampNode));

                for (int i = 0; i < AmpSection::numAmps; ++i)
                    if (plugins[(size_t) i] != nullptr)
                        e.getAmp().getSlot (i).setPlugin (std::move (plugins[(size_t) i]));
            }

            // Half a second of silence first so meters, gates and the amps settle, and a second after for the tails
            std::vector<float> input ((size_t) (0.5 * kSampleRate), 0.0f);
            input.insert (input.end(), di.begin(), di.end());
            input.resize (input.size() + (size_t) kSampleRate, 0.0f);
            auto r = render (e, input);

            if (useAmp)
                for (int i = 0; i < AmpSection::numAmps; ++i)
                    plugins[(size_t) i] = e.getAmp().getSlot (i).releasePlugin();

            const auto skip = (long) (0.5 * kSampleRate);
            AudioBuffer<float> out (2, (int) r.left.size() - (int) skip);
            out.copyFrom (0, 0, r.left.data() + skip, out.getNumSamples());
            out.copyFrom (1, 0, r.right.data() + skip, out.getNumSamples());

            const auto target = folder.getChildFile (name + ".wav");
            target.deleteFile();
            std::unique_ptr<OutputStream> stream = target.createOutputStream();
            auto writer = stream != nullptr ? wav.createWriterFor (stream, AudioFormatWriter::Options{}
                                                                               .withSampleRate (kSampleRate)
                                                                               .withNumChannels (2)
                                                                               .withBitsPerSample (24))
                                            : nullptr;

            if (writer == nullptr)
            {
                check (false, "WAV writable", target.getFullPathName());
                return;
            }

            writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
            writer.reset();
            std::cout << "rendered " << target.getFullPathName() << std::endl;
        }

        // The plug-ins must leave before the library goes away, as in the real shutdown order
        for (auto& plugin : plugins)
            plugin.reset();
    }

    void runPedalBufferTests()
    {
        for (const auto id : { BlockId::compressor, BlockId::str, BlockId::kst, BlockId::dbd,
                               BlockId::cpd, BlockId::klt, BlockId::jry, BlockId::kot })
        {
            float error = 0.0f;
            for (const int monoBlocks : { 2, 32 })   // return during the ramp, then after it has finished
            {
                BlockParameters params (createPedalParameterSpecs (id));
                auto pedal = createPedalEffect (id, params);
                pedal->prepare (kSampleRate, kBlockSize);
                AudioBuffer<float> stereo (2, kBlockSize), mono (1, kBlockSize);
                stereo.clear();
                pedal->process (stereo, kBlockSize);
                for (const auto* key : { "level", "volume", "output", "redVolume", "yellowVolume", "boost",
                                         "drive", "compand", "boostOn", "yellowOn", "order" })
                    if (const auto i = params.indexOf (key); i >= 0) params.set (i, params.spec (i).maxValue);
                if (const auto blend = params.indexOf ("blend"); blend >= 0) params.set (blend, 0.0f);
                for (int i = 0; i < monoBlocks; ++i)
                {
                    mono.clear();   // keep signal histories at zero to isolate the control ramps
                    pedal->process (mono, kBlockSize);
                }
                for (int block = 0; block < 4; ++block)
                {
                    for (int i = 0; i < kBlockSize; ++i)
                    {
                        const float x = 0.1f * (float) std::sin (0.09 * (block * kBlockSize + i));
                        stereo.setSample (0, i, x);
                        stereo.setSample (1, i, x);
                    }
                    pedal->process (stereo, kBlockSize);
                    for (int i = 0; i < kBlockSize; ++i)
                        error = jmax (error, std::abs (stereo.getSample (0, i) - stereo.getSample (1, i)));
                }
            }
            check (error < 1.0e-6f, getBlockInfo (id).name + ": right-channel control ramps follow mono automation on stereo return",
                   "max difference " + String (error, 8));
        }

        for (const auto id : { BlockId::kst, BlockId::dbd, BlockId::cpd,
                               BlockId::klt, BlockId::jry, BlockId::kot })
        {
            BlockParameters params (createPedalParameterSpecs (id));
            auto reused = createPedalEffect (id, params), fresh = createPedalEffect (id, params);
            AudioBuffer<float> impulse (2, 256);
            impulse.clear();
            impulse.setSample (0, 0, 0.12f);
            AudioBuffer<float> oldRate (impulse), newRate (impulse);
            reused->prepare (44100.0, 256);
            reused->process (oldRate, 256);
            reused->prepare (96000.0, 256);
            fresh->prepare (96000.0, 256);
            reused->process (newRate, 256);
            fresh->process (impulse, 256);
            newRate.addFrom (0, 0, impulse, 0, 0, 256, -1.0f);
            check (impulse.getMagnitude (0, 0, 256) > 0.001f && newRate.getMagnitude (0, 0, 256) < 1.0e-6f,
                   getBlockInfo (id).name + ": reprepare refreshes filter coefficients with unchanged knobs");
        }

        // Same automation at the same input samples. A 12 ms order fade ends inside the
        // 2048-frame block, and the last switch reverses a fade that is still in progress.
        for (const auto id : { BlockId::kst, BlockId::dbd, BlockId::kot })
        {
            const auto renderOrder = [id] (int blockSize)
            {
                BlockParameters params (createPedalParameterSpecs (id));
                const bool king = id == BlockId::kot;
                const int order = params.indexOf (king ? "chain" : "order");
                params.set (params.indexOf (king ? "yellowOn" : "boostOn"), 1.0f);
                params.set (order, 0.0f);
                auto pedal = createPedalEffect (id, params);
                pedal->prepare (kSampleRate, blockSize);
                AudioBuffer<float> audio (2, 8192);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < audio.getNumSamples(); ++i)
                        audio.setSample (ch, i, 0.15f * (float) std::sin ((0.045 + 0.018 * ch) * i));
                int pos = 0;
                for (const int end : { 2048, 4096, 4352, 8192 })
                {
                    if (pos != 0) params.set (order, pos == 4096 ? 0.0f : 1.0f);
                    while (pos < end)
                    {
                        const int n = jmin (blockSize, end - pos);
                        AudioBuffer<float> sub (audio.getArrayOfWritePointers(), 2, pos, n);
                        pedal->process (sub, n);
                        pos += n;
                    }
                }
                return audio;
            };
            auto large = renderOrder (2048);
            const auto small = renderOrder (32);
            for (int ch = 0; ch < 2; ++ch)
                large.addFrom (ch, 0, small, ch, 0, small.getNumSamples(), -1.0f);
            const auto error = large.getMagnitude (0, large.getNumSamples());
            check (error < 1.0e-5f, getBlockInfo (id).name + ": order fade and reversal are independent of block size",
                   "max difference " + String (error, 8));
        }

        // Exercise the pedal API directly: the standalone AudioEngine normally expands mono to stereo.
        for (const auto id : { BlockId::compressor, BlockId::str, BlockId::kst, BlockId::dbd,
                               BlockId::cpd, BlockId::klt, BlockId::jry, BlockId::kot })
        {
            BlockParameters params (createPedalParameterSpecs (id));
            const auto set = [&] (const char* key, float value)
            {
                if (const auto index = params.indexOf (key); index >= 0) params.set (index, value);
            };
            auto mono = createPedalEffect (id, params), stereo = createPedalEffect (id, params);
            mono->prepare (kSampleRate, kBlockSize);
            stereo->prepare (kSampleRate, kBlockSize);
            AudioBuffer<float> one (1, kBlockSize), two (2, kBlockSize), empty (0, kBlockSize);
            mono->process (empty, kBlockSize);
            mono->process (one, 0);
            set ("boostOn", 1.0f);
            set ("yellowOn", 1.0f);
            float error = 0.0f;
            for (int block = 0; block < 48; ++block)
            {
                if (block == 8) { set ("order", 1.0f); set ("chain", 0.0f); }
                for (int i = 0; i < kBlockSize; ++i)
                {
                    const auto x = 0.12f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * (block * kBlockSize + i) / kSampleRate);
                    one.setSample (0, i, x);
                    two.setSample (0, i, x);
                    two.setSample (1, i, -0.3f * x);
                }
                mono->process (one, kBlockSize);
                stereo->process (two, kBlockSize);
                for (int i = 0; i < kBlockSize; ++i)
                    error = jmax (error, std::abs (one.getSample (0, i) - two.getSample (0, i)));
            }
            check (error < 1.0e-5f && one.getMagnitude (0, kBlockSize) > 0.001f,
                   getBlockInfo (id).name + ": mono processing matches stereo left through a live order change");
        }

        // Compare the first audible block to an identical pedal already settled on silence.
        for (const auto id : { BlockId::compressor, BlockId::cpd, BlockId::klt, BlockId::jry })
        {
            BlockParameters params (createPedalParameterSpecs (id));
            auto cold = createPedalEffect (id, params), recalled = createPedalEffect (id, params),
                 settled = createPedalEffect (id, params);
            for (auto* effect : { cold.get(), recalled.get(), settled.get() }) effect->prepare (kSampleRate, kBlockSize);
            AudioBuffer<float> buffer (2, kBlockSize);
            buffer.clear();
            recalled->process (buffer, kBlockSize);
            params.set (params.indexOf (id == BlockId::jry ? "volume" : "level"), 12.0f);
            if (id == BlockId::compressor) params.set (params.indexOf ("blend"), 0.0f);
            recalled->presetRestored();
            for (int block = 0; block < 40; ++block) settled->process (buffer, kBlockSize);
            for (int i = 0; i < kBlockSize; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    buffer.setSample (ch, i, 0.1f * (float) std::sin (0.12 * i));
            AudioBuffer<float> first (buffer), afterRecall (buffer);
            for (auto pair : { std::make_pair (cold.get(), &first), std::make_pair (recalled.get(), &afterRecall),
                               std::make_pair (settled.get(), &buffer) })
                pair.first->process (*pair.second, kBlockSize);
            first.addFrom (0, 0, buffer, 0, 0, kBlockSize, -1.0f);
            afterRecall.addFrom (0, 0, buffer, 0, 0, kBlockSize, -1.0f);
            check (buffer.getMagnitude (0, kBlockSize) > 0.001f && first.getMagnitude (0, 0, kBlockSize) < 1.0e-5f
                   && afterRecall.getMagnitude (0, 0, kBlockSize) < 1.0e-5f,
                   getBlockInfo (id).name + ": first block uses restored levels and mix on start and preset recall");
        }
    }

    void runPedalboardTests()
    {
        std::cout << "\n== Pedal models (built-in substitutes) ==" << std::endl;
        const auto guitarLevelSine = makeSine (220.0, 1.0, 0.1f);   // about -20 dBFS peak
        runPedalBufferTests();

        {
            auto asymmetric = guitarLevelSine;
            for (size_t i = 0; i < asymmetric.size(); ++i)
                asymmetric[i] += 0.07f * (float) std::cos (MathConstants<double>::twoPi * 440.0 * (double) i / kSampleRate);
            for (const auto id : { BlockId::dbd, BlockId::jry })
            {
                const auto out = renderBlock (id, asymmetric, { { "gain", 75.0f } });
                const auto dc = 0.5 * toneMagnitude (out.left, at (0.5), at (1.0), 0.0);
                check (dB (dc) < -95.0 && rmsRange (out.left, at (0.5), at (1.0)) > 0.005,
                       getBlockInfo (id).name + ": asymmetric input does not leave a steady output offset",
                       String (dB (dc), 1) + " dBFS");
            }
        }

        {
            auto hum = makeSine (60.0, 1.5, 0.016f);
            const auto note = makeSine (82.0, 0.5, 0.08f);
            FloatVectorOperations::add (hum.data(), note.data(), (int) note.size());
            const auto out = renderBlock (BlockId::klt, hum, { { "mode", 1.0f }, { "bias", 60.0f } });
            check (rmsRange (out.left, at (0.2), at (0.45)) > 0.005 && dB (rmsRange (out.left, at (1.0), at (1.45))) < -75.0,
                   "KLT fuzz: low E opens the gate and 60 Hz hum alone lets it close");
        }

        {
            // One bad sample must not silence an effect for good.
            auto input = makeSine (220.0, 1.0, 0.1f);
            input[4800] = std::numeric_limits<float>::quiet_NaN();
            input[9600] = std::numeric_limits<float>::infinity();
            auto recovered = true;
            String detail;

            for (const auto id : { BlockId::str, BlockId::compressor, BlockId::klt, BlockId::delay, BlockId::reverb })
            {
                AudioEngine e;
                e.setOutputGainDb (0.0f);
                e.getBlock (id).setEnabled (true);
                e.prepare (kSampleRate, kBlockSize);
                const auto out = render (e, input);
                const std::vector<float> end (out.left.end() - (long) (0.3 * kSampleRate), out.left.end());
                const auto ok = rms (end) > 1.0e-3;
                recovered &= ok;
                detail << getBlockInfo (id).name << " " << String (dB (rms (end)), 1) << " dB  ";
            }

            check (recovered, "effects play on after NaN and Inf samples in their input", detail);
        }

        struct Hot { BlockId id; std::vector<std::pair<String, float>> settings; String label; };
        const std::vector<Hot> hot {
            { BlockId::str,     { { "drive", 90.0f }, { "limit", 0.0f } },             "STR drive" },
            { BlockId::kst, { { "gain", 90.0f } },                                 "KST drive" },
            { BlockId::dbd,  { { "gain", 90.0f } },                                 "DBD drive" },
            { BlockId::cpd,      { { "compand", 100.0f } },                             "CPD" },
            { BlockId::klt,      { { "gain", 80.0f } },                                 "KLT overdrive" },
            { BlockId::klt,      { { "mode", 1.0f }, { "gain", 80.0f } },               "KLT fuzz" },
        };

        // Average a whole number of periods after the asymmetric clipping stage has settled.
        const auto heldA = makeSine (220.0, 1.0, 0.13f);
        const Hot coupledStages[] {
            { BlockId::str, { { "drive", 75.0f } }, "STR" },
            { BlockId::kst, { { "gain", 75.0f } }, "KST" },
            { BlockId::cpd, { { "compand", 75.0f }, { "boost", 80.0f } }, "CPD" },
            { BlockId::klt, { { "gain", 75.0f } }, "KLT OD" },
            { BlockId::klt, { { "gain", 75.0f }, { "mode", 1.0f } }, "KLT fuzz" },
            { BlockId::kot, { { "redDrive", 75.0f }, { "redMode", 2.0f } }, "KOT distortion" }
        };
        for (const auto& stage : coupledStages)
        {
            const auto out = renderBlock (stage.id, heldA, stage.settings);
            const auto dc = 0.5 * toneMagnitude (out.left, at (0.5), at (1.0), 0.0);
            const auto note = toneMagnitude (out.left, at (0.5), at (1.0), 220.0);
            check (dB (dc) < -95.0 && dB (note) > -50.0,
                   stage.label + ": sustained clipping passes the note and rejects DC",
                   "DC " + String (dB (dc), 1) + " dBFS, note " + String (dB (note), 1) + " dBFS");
        }

        // A bass note pushing the diodes creates sidebands around a higher note. A bass EQ
        // placed entirely after clipping barely changes the ratio of these upper frequencies.
        {
            auto twoNotes = makeSine (82.0, 1.0, 0.13f);
            const auto upper = makeSine (660.0, 1.0, 0.022f);
            FloatVectorOperations::add (twoNotes.data(), upper.data(), (int) twoNotes.size());
            const auto sidebandDb = [&] (float bass)
            {
                const auto out = renderBlock (BlockId::jry, twoNotes, { { "gain", 62.0f }, { "bass", bass } });
                const auto sideband = toneMagnitude (out.left, at (0.5), at (1.0), 824.0);
                const auto note = toneMagnitude (out.left, at (0.5), at (1.0), 660.0);
                return dB (sideband / note);
            };
            const auto cut = sidebandDb (0.0f), full = sidebandDb (100.0f);
            check (full > cut + 2.0, "JRY: Bass changes how strongly a low note drives chord intermodulation",
                   String (cut, 1) + " to " + String (full, 1) + " dBc");
        }

        // OCT: with only one voice up, a 220 Hz note comes out an octave down (110 Hz) or an octave up (440 Hz), at
        // about the note's own level when that voice is at unity (71 %)
        {
            // A pitch shifter restarts its read position every few tens of ms, so the level of a frequency is read in
            // short frames (1024 samples) and averaged.
            const auto framed = [&] (const std::vector<float>& v, double hz)
            {
                double sum = 0.0;
                int frames = 0;
                for (auto from = at (0.4); from + 1024 <= at (1.0); from += 1024, ++frames)
                    sum += toneMagnitude (v, from, from + 1024, hz);
                return sum / jmax (1, frames);
            };
            const auto note = makeSine (220.0, 1.0, 0.1f);
            const auto voice = [&] (float sub, float up, double hz)
            {
                const auto out = renderBlock (BlockId::oct, note, { { "sub", sub }, { "up", up }, { "dry", 0.0f } });
                return framed (out.left, hz);
            };
            const auto input = framed (note, 220.0);
            const auto down = voice (71.0f, 0.0f, 110.0), downLeft = voice (71.0f, 0.0f, 220.0);
            const auto up = voice (0.0f, 71.0f, 440.0), upLeft = voice (0.0f, 71.0f, 220.0);
            check (down > 4.0 * downLeft && up > 4.0 * upLeft && dB (down / input) > -6.0 && dB (up / input) > -6.0,
                   "OCT: the sub voice is an octave down and the up voice an octave up, near the note's level",
                   "down " + String (dB (down / input), 1) + " dB (220 Hz left " + String (dB (downLeft / input), 1) + "), up "
                       + String (dB (up / input), 1) + " dB (220 Hz left " + String (dB (upLeft / input), 1) + ")");
        }

        const std::pair<BlockId, String> liveLevels[] {
            { BlockId::kst, "output" }, { BlockId::dbd, "volume" }, { BlockId::kot, "redVolume" }
        };
        for (const auto& control : liveLevels)
        {
            const auto [id, knob] = control;
            const size_t changeAt = kBlockSize * 180;
            const Settings settings { { knob, -12.0f } };
            const auto fixed = renderBlock (id, heldA, settings);
            auto moved = renderBlock (id, heldA, settings, [&] (size_t pos, ChainBlock& block)
            {
                if (pos == changeAt) setParam (block, control.second, 0.0f);
            });
            FloatVectorOperations::subtract (moved.left.data(), fixed.left.data(), (int) heldA.size());
            const auto firstMs = rmsRange (moved.left, changeAt, changeAt + at (0.001));
            const auto settled = rmsRange (moved.left, changeAt + at (0.02), changeAt + at (0.06));
            check (settled > 0.003 && firstMs < settled * 0.12, getBlockInfo (id).name + ": live output changes ramp in");
        }

        //== At *default* settings and a real guitar DI level a drive pedal must audibly drive.
        //   (Guitar into an interface DI input typically peaks around -20 dBFS when played normally.)
        for (const auto id : { BlockId::kst, BlockId::dbd, BlockId::cpd, BlockId::klt })
        {
            for (const auto peakDb : { -20.0f, -30.0f })
            {
                const auto r = renderBlock (id, makeSine (220.0, 1.0, Decibels::decibelsToGain (peakDb)), {});
                const auto thd = harmonicRatioDb (r.left, 220.0);
                const auto levelChange = dB (rms (r.left) / rms (makeSine (220.0, 1.0, Decibels::decibelsToGain (peakDb))));
                // Softly held notes must not jump (the level over real playing is checked under
                // Voicing). A note held at -20 dBFS is hotter than any played sustain: it only has to drive.
                check (thd > -26.0 && (peakDb < -25.0f ? std::abs (levelChange) <= 4.5 : levelChange < 0.0),
                       getBlockInfo (id).name + ": default settings drive a " + String (peakDb, 0) + " dBFS note",
                       "harmonics " + String (thd, 1) + " dB, level " + (levelChange >= 0 ? "+" : "") + String (levelChange, 1) + " dB");
            }
        }

        for (const auto& h : hot)
        {
            const auto r = renderBlock (h.id, guitarLevelSine, h.settings);
            const auto thd = harmonicRatioDb (r.left, 220.0);
            check (allFinite (r) && thd > -35.0, h.label + ": distorts a guitar-level note at high gain",
                   "2nd+3rd harmonics " + String (thd, 1) + " dB re fundamental");
        }

        {
            // The bottom of the knob: the overdrive's taper reaches the reference's KLT at its 60% default.
            const auto low = harmonicRatioDb (renderBlock (BlockId::klt, guitarLevelSine, { { "gain", 0.0f } }).left, 220.0);
            const auto fuzz = harmonicRatioDb (renderBlock (BlockId::klt, guitarLevelSine, { { "mode", 1.0f }, { "gain", 90.0f } }).left, 220.0);
            check (fuzz > low + 15.0, "KLT: covers low-gain drive through fuzz",
                   "low gain " + String (low, 1) + " dB vs fuzz " + String (fuzz, 1) + " dB harmonics");
        }

        //== KLT gated fuzz: Bias makes the decaying tail cut off.
        {
            const auto pluck = makeGuitarLikeInput (1.0, 0.25f);   // decays over 0.5 s
            const auto open  = renderBlock (BlockId::klt, pluck, { { "mode", 1.0f }, { "gain", 70.0f }, { "bias", 0.0f } });
            const auto gated = renderBlock (BlockId::klt, pluck, { { "mode", 1.0f }, { "gain", 70.0f }, { "bias", 90.0f } });
            const auto tailOpen = dB (rmsRange (open.left, at (0.40), at (0.49)));
            const auto tailGated = dB (rmsRange (gated.left, at (0.40), at (0.49)));
            check (tailGated < tailOpen - 20.0, "KLT: Bias gates the fuzz as the note decays",
                   "tail " + String (tailOpen, 1) + " dBFS -> " + String (tailGated, 1) + " dBFS");
        }

        //== STR stays on: a light touch stays clean, a hard pick breaks up, then the note cleans up.
        {
            auto input = makeSine (220.0, 2.0, 1.0f);
            const float peakDb[] { -30.0f, -20.0f, -12.0f, -30.0f };
            for (size_t n = 0; n < input.size(); ++n)
                input[n] *= Decibels::decibelsToGain (peakDb[n / at (0.5)]);
            const auto out = renderBlock (BlockId::str, input, {});
            const auto harmonics = [&] (double start, double end)
            {
                const auto h = [&] (double frequency) { return toneMagnitude (out.left, at (start), at (end), frequency); };
                return dB (std::hypot (h (440.0), h (660.0)) / h (220.0));
            };
            const auto soft = harmonics (0.25, 0.45), medium = harmonics (0.75, 0.95);
            const auto hard = harmonics (1.05, 1.25), tail = harmonics (1.75, 1.95);
            check (soft < -40.0 && medium > soft + 5.0 && hard > medium + 5.0 && hard > -27.0 && hard < -16.0,
                   "STR: pick strength moves the default preamp from clean to edge of breakup",
                   String (soft, 1) + " / " + String (medium, 1) + " / " + String (hard, 1) + " dBc");
            const auto softRms = rmsRange (out.left, at (0.25), at (0.45));
            const auto softGain = dB (softRms / rmsRange (input, at (0.25), at (0.45)));
            const auto touchRange = dB (rmsRange (out.left, at (1.05), at (1.25)) / softRms);
            check (std::abs (tail - soft) < 0.75 && std::abs (softGain) < 2.5 && touchRange > 13.0,
                   "STR: a hard note retains pick dynamics and settles back to the clean sound",
                   String (touchRange, 1) + " dB output range, tail " + String (tail, 1) + " dBc");
        }

        //== High Limit still evens out dynamics; Boost drives the next stage independently.
        {
            auto input = makeSine (220.0, 2.0, 1.0f);
            for (size_t n = 0; n < input.size(); ++n)
                input[n] *= ((n / at (0.5)) % 2 == 0) ? 0.5f : 0.05f;

            const auto r = renderBlock (BlockId::str, input, { { "limit", 90.0f }, { "drive", 0.0f } });
            const auto inRange  = dB (rmsRange (input, at (1.1), at (1.5)))  - dB (rmsRange (input, at (1.6), at (2.0)));
            const auto outRange = dB (rmsRange (r.left, at (1.1), at (1.5))) - dB (rmsRange (r.left, at (1.6), at (2.0)));
            check (inRange - outRange > 6.0, "STR: limiter stage reduces dynamics",
                   String (inRange, 1) + " dB -> " + String (outRange, 1) + " dB");

            const auto quiet = makeSine (220.0, 1.0, 0.01f);
            const auto boosted = renderBlock (BlockId::str, quiet, { { "limit", 0.0f }, { "drive", 0.0f }, { "boost", 20.0f } });
            const auto flat    = renderBlock (BlockId::str, quiet, { { "limit", 0.0f }, { "drive", 0.0f }, { "boost", 0.0f } });
            const auto gain = dB (rms (boosted.left) / rms (flat.left));
            check (std::abs (gain - 20.0) < 1.0, "STR: Boost is a clean level boost (20 dB setting)", String (gain, 2) + " dB");
        }

        // CPD Boost and the preset's Level trim scale the finished waveform. Leave master headroom.
        {
            const auto input = makeGuitarLikeInput (1.0, 0.12f);
            const auto checkGain = [&] (float boostA, float levelA, float boostB, float levelB, float expectedDb, String name)
            {
                const auto a = renderBlock (BlockId::cpd, input, { { "boost", boostA }, { "level", levelA } });
                auto b = renderBlock (BlockId::cpd, input, { { "boost", boostB }, { "level", levelB } });
                const auto gainDb = dB (rms (b.left) / rms (a.left));
                FloatVectorOperations::multiply (b.left.data(), Decibels::decibelsToGain (-expectedDb), (int) b.left.size());
                check (std::abs (gainDb - expectedDb) < 0.01 && maxDiff (a.left, b.left) < 1.0e-6f,
                       "CPD: " + name + " preserves the waveform", String (gainDb, 3) + " dB");
            };
            checkGain (30.0f, -18.0f, 30.0f, -6.0f, 12.0f, "Level trim");
            checkGain (0.0f, -24.0f, 50.0f, -24.0f, 15.0f, "half Boost");
            checkGain (0.0f, -24.0f, 100.0f, -24.0f, 30.0f, "full Boost");
        }

        // A decaying string should cross the old noise threshold without an extra drop in gain.
        {
            auto decay = makeSine (220.0, 1.5, 0.1f);
            for (size_t i = 0; i < decay.size(); ++i)
                decay[i] *= (float) std::exp (-5.0 * (double) i / kSampleRate);
            const auto out = renderBlock (BlockId::cpd, decay, {});
            const auto gainAt = [&] (double time) { return dB (rmsRange (out.left, at (time), at (time + 0.1))
                                                            / rmsRange (decay, at (time), at (time + 0.1))); };
            const auto tailChange = gainAt (1.15) - gainAt (0.65);
            check (std::abs (tailChange) < 1.0, "CPD: a fading note keeps its low-level decay slope",
                   String (tailChange, 2) + " dB gain change in the tail");
        }

        // At full Compand an isolated attack charges the encoder. Restoring amplitude from the
        // encoded signal keeps the body close to the attack once both detectors have settled.
        {
            auto burst = makeSine (1000.0, 0.8, 0.1f);
            std::fill_n (burst.begin(), at (0.25), 0.0f);
            const auto out = renderBlock (BlockId::cpd, burst, { { "compand", 100.0f } });
            const auto bodyToAttack = dB (rmsRange (out.left, at (0.55), at (0.65))
                                        / rmsRange (out.left, at (0.25025), at (0.25125)));
            check (std::abs (bodyToAttack) < 2.5, "CPD: paired expansion restores the body of a sustained note",
                   String (bodyToAttack, 2) + " dB relative to attack");
        }

        {
            const auto note = makeSine (220.0, 1.0, 0.1f);
            const auto harmonicsAt = [&] (float drive)
            {
                return harmonicRatioDb (renderBlock (BlockId::cpd, note, { { "compand", drive } }).left, 220.0);
            };
            const auto clean = harmonicsAt (0.0f), drive = harmonicsAt (100.0f);
            check (clean < -32.0 && drive > clean + 15.0, "CPD: Compand sweeps from clean console colour to overdrive",
                   String (clean, 1) + " to " + String (drive, 1) + " dBc");
        }

        //== Every control of every pedal model does something (all circuits on, a played note).
        //   Mode-dependent controls are tested in the mode they belong to.
        for (const auto id : { BlockId::compressor, BlockId::str, BlockId::kst, BlockId::dbd, BlockId::cpd,
                               BlockId::klt, BlockId::jry, BlockId::kot })
        {
            const auto name = getBlockInfo (id).name;
            const auto note = makeGuitarLikeInput (1.0, 0.25f);
            const auto specs = createParameterSpecs (id);

            std::vector<std::pair<String, float>> base;
            for (const auto& spec : specs)
                if (spec.isSwitch)
                    base.push_back ({ spec.id, 1.0f });   // both circuits of two-circuit pedals on

            StringArray tested, inert;

            for (const auto& spec : specs)
            {
                if (spec.isSwitch)
                    continue;

                auto context = base;
                if (id == BlockId::klt && spec.id == "bias")
                    context.push_back ({ "mode", 1.0f });   // bias belongs to the fuzz mode

                const auto reference = renderBlock (id, note, context);
                auto moved = context;
                const auto target = std::abs (spec.maxValue - spec.defaultValue) >= std::abs (spec.minValue - spec.defaultValue) ? spec.maxValue : spec.minValue;
                moved.push_back ({ spec.id, target });
                const auto r = renderBlock (id, note, moved);
                const auto diff = maxDiff (reference.left, r.left);

                tested.add (spec.name);
                if (! (diff > 1.0e-3f))
                    inert.add (spec.name + " (diff " + String (diff, 6) + ")");
            }

            check (inert.isEmpty(), name + ": every control changes the sound (" + tested.joinIntoString (", ") + ")",
                   inert.isEmpty() ? String() : "no effect: " + inert.joinIntoString (", "));
        }

        //== Voicing: levels a player can live with (a strummed chord at normal strength, -20 dBFS).
        {
            const struct { BlockId id; String name, gainKnob; Settings extra; } drives[] {
                { BlockId::str,      "STR",           "drive",    {} },
                { BlockId::kst,  "KST",       "gain",     {} },
                { BlockId::dbd,   "DBD", "gain",     {} },
                { BlockId::cpd,       "CPD",  "compand",  {} },
                { BlockId::klt,       "KLT",            "gain",     {} },
                { BlockId::klt,       "KLT fuzz",       "gain",     { { "mode", 1.0f } } },
                { BlockId::jry,     "JRY",         "gain",     {} },
                { BlockId::kot, "KOT",    "redDrive", {} },
            };

            // Levels are compared as the reference recordings were: the loudest part of the playing, not the
            // average over ringing tails, which a drive's sustain would inflate.
            const auto chord = makeChordInput (2.0, Decibels::decibelsToGain (-20.0f));
            const auto playedGuitar = makePlayedGuitar();
            const auto split = (long) (8.5 * kSampleRate);
            const std::vector<float> playedStrums (playedGuitar.begin(), playedGuitar.begin() + split),
                                     playedLine (playedGuitar.begin() + split + (long) (0.6 * kSampleRate), playedGuitar.end());
            const auto levelOf = [&] (const std::vector<PedalSetup>& pedals) { return playedLevelDb (renderPedals (pedals, chord).left) - playedLevelDb (chord); };

            for (const auto& d : drives)
            {
                auto at = [&] (float percent)
                {
                    auto settings = d.extra;
                    settings.push_back ({ d.gainKnob, percent });
                    return Settings (settings);
                };

                // Switched on at default settings, nothing in front: strums and a single-note line at normal strength.
                // Plucked strings, not sines: a drive cuts the bass before it clips, so a bare low sine reads several
                // dB quieter than any played note would. Softer playing is left out on purpose: a drive lifts it (that
                // is its compression; at high gain a soft note comes out nearly as loud as a hard one).
                const auto changeFor = [&] (const std::vector<float>& input)
                {
                    return playedLevelDb (renderPedals ({ { d.id, d.extra } }, input).left) - playedLevelDb (input);
                };
                const auto chordChange = changeFor (chord), strumChange = changeFor (playedStrums), lineChange = changeFor (playedLine);

                // Strums are what the level is matched on (as in the reference rigs). The single-note line comes in about
                // 6 dB under the strums and a drive evens the two out, so it may rise by that much and a little more.
                const auto limit = d.name.contains ("fuzz") ? 6.5 : 5.0;   // a fuzz flattens dynamics far more
                const auto strums = Range<double>::between (chordChange, strumChange);
                check (strums.getStart() >= -limit && strums.getEnd() <= limit && lineChange >= -limit && lineChange <= 8.0,
                       d.name + ": switching it on keeps the level for strums, single and held notes",
                       "strums " + String (strums.getStart(), 1) + " .. " + String (strums.getEnd(), 1) + " dB, single notes "
                           + String (lineChange, 1) + " dB");

                const auto low = levelOf ({ { d.id, at (0.0f) } }), high = levelOf ({ { d.id, at (100.0f) } });

                check (high - low <= 10.0, d.name + ": the gain knob changes the level by at most 10 dB over its travel",
                       String (low, 1) + " .. " + String (high, 1) + " dB");

                // More gain must never mean less distortion (no clean signal leaking through the gain stage).
                const auto sine = makeSine (220.0, 1.0, Decibels::decibelsToGain (-30.0f));
                const auto thdOf = [&] (float percent) { return harmonicRatioDb (renderPedals ({ { d.id, at (percent) } }, sine).left, 220.0); };
                check (thdOf (100.0f) >= thdOf (50.0f) - 0.5, d.name + ": more gain never means less distortion");

                const auto high2637 = renderPedals ({ { d.id, at (100.0f) } }, makeSine (2637.0, 1.0, Decibels::decibelsToGain (-20.0f)));
                const auto alias = aliasingDb (high2637.left, 2637.0);
                check (alias < -30.0, d.name + ": high notes at full gain stay clean of aliasing", String (alias, 1) + " dB");
            }

            double worstStack = -100.0, worstHotStack = -100.0;
            String worstName, worstHotName;

            for (size_t a = 0; a < std::size (drives); ++a)
                for (size_t b = a + 1; b < std::size (drives); ++b)
                {
                    const auto& x = drives[a];
                    const auto& y = drives[b];

                    if (x.id == y.id)
                        continue;

                    const auto plain = levelOf ({ { x.id, x.extra }, { y.id, y.extra } });
                    auto xHot = x.extra, yHot = y.extra;
                    xHot.push_back ({ x.gainKnob, 80.0f });
                    yHot.push_back ({ y.gainKnob, 80.0f });
                    const auto hot = levelOf ({ { x.id, xHot }, { y.id, yHot } });

                    if (plain > worstStack) { worstStack = plain; worstName = x.name + " + " + y.name; }
                    if (hot > worstHotStack) { worstHotStack = hot; worstHotName = x.name + " + " + y.name; }
                }

            check (worstStack <= 6.5, "two drives stacked at default settings stay within +6.5 dB",
                   worstName + ": " + String (worstStack, 1) + " dB");
            check (worstHotStack <= 9.0, "two drives stacked with both gains at 80% stay within +9 dB",
                   worstHotName + ": " + String (worstHotStack, 1) + " dB");

            //== The reference rig (the reference recordings): compressor and STR in front, as on the reference
            //   recordings. Switched on at their defaults, the drives keep the playing level within 1 dB and distort in
            //   the reference's proportion KST : DBD : KLT = 1 : 2.1 : 3.4.
            {
                const auto guitar = makePlayedGuitar();
                const std::vector<PedalSetup> base { { BlockId::compressor, {} }, { BlockId::str, {} } };
                const auto cleanLevel = playedLevelDb (renderPedals (base, guitar).left);
                std::vector<double> index;

                for (const auto& [id, name] : { std::pair { BlockId::kst, String ("KST") },
                                                std::pair { BlockId::dbd, String ("DBD") },
                                                std::pair { BlockId::klt, String ("KLT") } })
                {
                    auto pedals = base;
                    pedals.push_back ({ id, {} });
                    const auto out = renderPedals (pedals, guitar).left;
                    const auto change = playedLevelDb (out) - cleanLevel;
                    check (std::abs (change) <= 1.0, name + ": in the reference rig, switching it on keeps the playing level within 1 dB",
                           String (change, 1) + " dB");
                    index.push_back (distortionIndex (out));
                }

                // The compressor's Parallel mode is the reference recordings' parallel compressor: at its defaults it about halves the
                // loud/soft range of the playing and comes out about 1.5 dB louder. Played as loud as the user's humbucker
                // reaches the input at the pedal calibration (a playing level of -31.5 dBFS, from a recorded DI).
                {
                    auto hot = guitar;
                    FloatVectorOperations::multiply (hot.data(), (float) Decibels::decibelsToGain (-31.5 - playedLevelDb (guitar)),
                                                     (int) hot.size());
                    const auto rangeOf = [] (const std::vector<float>& v)
                    {
                        const auto hop = (size_t) (0.1 * kSampleRate);
                        std::vector<double> f;
                        for (size_t i = 0; i + hop <= v.size(); i += hop)
                        {
                            double sum = 0.0;
                            for (size_t j = i; j < i + hop; ++j) sum += (double) v[j] * v[j];
                            f.push_back (dB (std::sqrt (sum / (double) hop) + 1.0e-12));
                        }
                        const auto top = *std::max_element (f.begin(), f.end());
                        f.erase (std::remove_if (f.begin(), f.end(), [top] (double x) { return x < top - 35.0; }), f.end());
                        std::sort (f.begin(), f.end());
                        return f[f.size() * 95 / 100] - f[f.size() * 20 / 100];
                    };
                    const auto out = renderPedals ({ { BlockId::compressor, { { "mode", 1.0f } } } }, hot).left;
                    const auto change = playedLevelDb (out) - playedLevelDb (hot);
                    const auto squeeze = rangeOf (out) / rangeOf (hot);
                    check (change >= 0.0 && change <= 3.0 && squeeze >= 0.35 && squeeze <= 0.65,
                           "compressor parallel: halves the loud/soft range and adds about 1.5 dB, as on the reference boards",
                           String (change, 1) + " dB, range x" + String (squeeze, 2));
                }

                // The DBD's boost channel at its defaults: a gain boost, as on the reference recordings
                // (the same level, about 1.15-1.3x the distortion).
                {
                    auto alone = base, boosted = base;
                    alone.push_back ({ BlockId::dbd, {} });
                    boosted.push_back ({ BlockId::dbd, { { "boostOn", 1.0f } } });
                    const auto a = renderPedals (alone, guitar).left, b = renderPedals (boosted, guitar).left;
                    const auto change = playedLevelDb (b) - playedLevelDb (a), more = distortionIndex (b) / distortionIndex (a);
                    check (std::abs (change) <= 1.0 && more >= 1.1 && more <= 1.6,
                           "DBD: its boost adds gain, not level, as on the reference board",
                           String (change, 1) + " dB, " + String (more, 2) + "x the distortion");
                }

                const auto dbd = index[1] / index[0], klt = index[2] / index[0];
                check (dbd >= 1.7 && dbd <= 2.8 && klt >= 2.7 && klt <= 4.2,
                       "drives distort in the reference proportion KST : DBD : KLT = 1 : 2.1 : 3.4",
                       "1 : " + String (dbd, 2) + " : " + String (klt, 2) + " (index " + String (index[0], 3) + ", "
                           + String (index[1], 3) + ", " + String (index[2], 3) + ")");
            }

            // The biggest load a board can be: every pedal on with both circuits running.
            AudioEngine all;
            all.setOutputGainDb (0.0f);

            for (const auto id : { BlockId::compressor, BlockId::str, BlockId::kst, BlockId::dbd, BlockId::cpd,
                                   BlockId::klt, BlockId::jry, BlockId::kot })
            {
                all.getBlock (id).setEnabled (true);

                for (const auto& spec : createParameterSpecs (id))
                    if (spec.isSwitch)
                        setParam (all.getBlock (id), spec.id, 1.0f);
            }

            all.prepare (kSampleRate, kBlockSize);
            const auto timed = render (all, chord);
            const auto budgetMs = 1000.0 * kBlockSize / kSampleRate;
            check (timed.meanBlockMs < budgetMs * 0.5, "all eight drive models on stay well inside the block time",
                   String (timed.meanBlockMs, 3) + " ms of " + String (budgetMs, 2) + " ms, worst block " + String (timed.maxBlockMs, 3) + " ms");
        }

        //== Fuzz bias at maximum sputters and gates; it must not silence notes played normally.
        {
            const auto chord = makeChordInput (2.0, Decibels::decibelsToGain (-20.0f));
            const auto r = renderPedals ({ { BlockId::klt, { { "mode", 1.0f }, { "bias", 100.0f } } } }, chord);
            check (dB (rms (r.left) / rms (chord)) > -12.0, "KLT fuzz: bias at maximum still lets normally played notes through",
                   String (dB (rms (r.left) / rms (chord)), 1) + " dB");
        }

        //== Two-circuit pedals: footswitches and order switch.
        for (const auto id : { BlockId::kst, BlockId::dbd })
        {
            const auto name = getBlockInfo (id).name;
            const auto quiet = makeSine (220.0, 1.0, 0.02f);
            const auto boostOnly = renderBlock (id, quiet, { { "driveOn", 0.0f }, { "boostOn", 1.0f }, { "boost", 12.0f }, { "input", 100.0f } });
            const auto gain = dB (rms (boostOnly.left) / rms (quiet));
            check (std::abs (gain - 12.0) < 3.0, name + ": boost circuit alone = boost level (12 dB setting)", String (gain, 2) + " dB");

            const auto input = makeSine (220.0, 1.5, 0.1f);
            const auto both0 = renderBlock (id, input, { { "boostOn", 1.0f }, { "order", 0.0f } });
            const auto both1 = renderBlock (id, input, { { "boostOn", 1.0f }, { "order", 1.0f } });
            check (maxDiff (both0.left, both1.left) > 1.0e-3f, name + ": order switch changes the sound (drive>boost vs boost>drive)");

            const auto toggled = renderBlock (id, input, { { "boostOn", 0.0f } }, [] (size_t pos, ChainBlock& b)
            {
                auto& p = b.getParameters();
                if (pos == at (0.5)) p.set (p.indexOf ("boostOn"), 1.0f);
                if (pos == at (1.0)) p.set (p.indexOf ("order"), 1.0f);
            });
            const auto steady = jmax (maxStep (toggled.left, at (0.3), at (0.5)), maxStep (toggled.left, at (0.8), at (1.0)),
                                      maxStep (toggled.left, at (1.2), at (1.5)));
            const auto transition = jmax (maxStep (toggled.left, at (0.5), at (0.55)), maxStep (toggled.left, at (1.0), at (1.08)));
            check (transition <= steady * 1.25f + 1.0e-4f, name + ": boost footswitch and order switch are click-free",
                   "max step " + String (transition, 4) + " vs steady " + String (steady, 4));
        }

        //== Free chain order
        std::cout << "\n== Chain order ==" << std::endl;
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.getBlock (BlockId::klt).setEnabled (true);
            e.getBlock (BlockId::reverb).setEnabled (true);
            setParam (e.getBlock (BlockId::klt), "mode", 1.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto input = makeGuitarLikeInput (1.0, 0.25f);
            const auto fuzzFirst = render (e, input);

            auto order = e.getChainOrder();
            const auto kltPos = std::find (order.begin(), order.end(), (int) BlockId::klt) - order.begin();
            const auto revPos = std::find (order.begin(), order.end(), (int) BlockId::reverb) - order.begin();
            std::swap (order[(size_t) kltPos], order[(size_t) revPos]);
            e.setChainOrder (order);
            render (e, makeSine (220.0, 0.1, 0.0f));   // let the order fade swap
            const auto reverbFirst = render (e, input);
            check (maxDiff (fuzzFirst.left, reverbFirst.left) > 1.0e-2f, "reverb before fuzz sounds different from fuzz before reverb");

            auto bad = order;
            bad[0] = bad[1];
            e.setChainOrder (bad);
            check (e.getChainOrder() == order, "an invalid chain order (duplicate unit) is rejected");

            // Re-ordering while playing: fades out, swaps, fades in - no click.
            AudioEngine live;
            live.setOutputGainDb (0.0f);
            live.getBlock (BlockId::delay).setEnabled (true);
            live.getBlock (BlockId::str).setEnabled (true);
            live.prepare (kSampleRate, kBlockSize);
            const auto sine = makeSine (220.0, 1.0, 0.3f);
            auto moved = live.getChainOrder();
            std::reverse (moved.begin(), moved.end());
            const auto r = render (live, sine, 2, 0, kBlockSize, [&] (size_t pos) { if (pos == at (0.5)) live.setChainOrder (moved); });
            const auto steady = jmax (maxStep (r.left, at (0.3), at (0.5)), maxStep (r.left, at (0.7), at (1.0)));
            const auto transition = maxStep (r.left, at (0.5), at (0.56));
            check (transition <= steady * 1.25f + 1.0e-4f, "changing the chain order while playing is click-free",
                   "max step " + String (transition, 4) + " vs steady " + String (steady, 4));
        }
    }


    //==============================================================================
    void runPracticeToolTests()
    {
        std::cout << "\n== Practice tools ==" << std::endl;

        //== Tap tempo
        {
            TapTempo tap;
            float bpm = 0.0f;
            for (int i = 0; i < 4; ++i)
                bpm = tap.tap (1000.0 + 500.0 * i);

            const auto afterPause = tap.tap (1000.0 + 500.0 * 3 + 5000.0);
            check (std::abs (bpm - 120.0f) < 0.01f && afterPause == 0.0f, "tap tempo: taps 500 ms apart = 120 BPM; a long pause starts over",
                   String (bpm, 2) + " BPM");
        }

        //== Metronome: clicks on the beat, accent on beat 1
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.getTransport().setBpm (120.0f);
            e.getMetronome().setEnabled (true);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, std::vector<float> (at (2.2), 0.0f));

            std::vector<size_t> onsets;
            for (size_t n = 1; n < r.left.size(); ++n)
                if (std::abs (r.left[n]) > 0.01f && (onsets.empty() || n - onsets.back() > at (0.1)))
                    onsets.push_back (n);

            auto evenlySpaced = onsets.size() >= 4;
            for (size_t i = 2; i < onsets.size(); ++i)   // the first click sits in the start-up fade-in
                evenlySpaced &= std::abs ((double) (onsets[i] - onsets[i - 1]) - kSampleRate * 0.5) < kSampleRate * 0.0005;   // 0.5 ms

            // Compare beat 1 of bar 2 (2.0 s) with beat 2 (the very first click falls in the start-up fade-in).
            float accentPeak = 0.0f, plainPeak = 0.0f;
            for (size_t n = onsets[4]; n < onsets[4] + at (0.03); ++n) accentPeak = jmax (accentPeak, std::abs (r.left[n]));
            for (size_t n = onsets[1]; n < onsets[1] + at (0.03); ++n) plainPeak = jmax (plainPeak, std::abs (r.left[n]));

            check (evenlySpaced && accentPeak > plainPeak * 1.3f, "metronome: 120 BPM clicks every 500 ms, beat 1 accented",
                   String ((int) onsets.size()) + " clicks in 2.2 s, onsets " + [&] { String t; for (auto o : onsets) t << (int) o << " "; return t; }()
                     + "accent " + String (accentPeak, 3) + " vs " + String (plainPeak, 3));

            e.getMetronome().setEnabled (false);
            check (maxAbs (render (e, std::vector<float> (at (1.0), 0.0f)).left) == 0.0f, "metronome off: silent");
        }

        //== Tempo-synced delay
        for (const auto& [syncIndex, expectedMs] : { std::pair<float, double> { 1.0f, 500.0 }, { 2.0f, 375.0 }, { 3.0f, 250.0 } })
        {
            auto e = makeEngineWith (BlockId::delay, true, true);
            auto& b = e->getBlock (BlockId::delay);
            setParam (b, "gyeolSync", syncIndex);
            setParam (b, "gyeolRepeats", 0.0f);
            setParam (b, "gyeolMix", 100.0f);
            e->getTransport().setBpm (120.0f);
            e->prepare (kSampleRate, kBlockSize);

            std::vector<float> impulse (at (0.8), 0.0f);
            impulse[1000] = 0.5f;
            const auto r = render (*e, impulse);

            size_t peak = 1200;
            for (size_t n = 1200; n < r.left.size(); ++n)
                if (std::abs (r.left[n]) > std::abs (r.left[peak]))
                    peak = n;

            const auto ms = 1000.0 * (double) (peak - 1000) / kSampleRate;
            check (std::abs (ms - expectedMs) < 0.5, "delay sync at 120 BPM: " + String (expectedMs, 0) + " ms note value", String (ms, 2) + " ms");
        }

        // Factory delay sounds: the actual echoes follow the tapped tempo in every preset.
        constexpr double presetBeats[] { 0.75, 0.75, 1.0, 0.5 };
        static_assert (std::size (delayPresets) == std::size (presetBeats));
        for (size_t i = 0; i < std::size (delayPresets); ++i)
        {
            for (const float bpm : { 72.0f, 144.0f })
            {
                auto e = makeEngineWith (BlockId::delay, true, true);
                auto& block = e->getBlock (BlockId::delay);
                delayPresets[i].applyTo (block.getParameters(), [] (int) {});
                e->getTransport().setBpm (bpm);
                e->prepare (kSampleRate, kBlockSize);
                std::vector<float> impulse (at (1.25), 0.0f);
                const auto start = at (0.15);
                impulse[start] = 0.4f;
                const auto rendered = render (*e, impulse);
                const auto echo = std::max_element (rendered.left.begin() + start + at (0.05), rendered.left.end());
                const double ms = 1000.0 * (std::distance (rendered.left.begin(), echo) - start) / kSampleRate;
                check (*echo > 0.005f && std::abs (ms - 60000.0 * presetBeats[i] / bpm) < 2.0,
                       "delay preset " + String ((int) i + 1) + " at " + String (bpm, 0) + " BPM", String (ms, 2) + " ms");
            }
        }

        // A muted eighth-note pair leaves a sixteenth-note gap for the dotted echo.
        // Check both outputs and a low E near 82 Hz to catch bass buildup in the repeats.
        for (int i = 0; i < 2; ++i)
        {
            auto e = makeEngineWith (BlockId::delay, true, true);
            delayPresets[i].applyTo (e->getBlock (BlockId::delay).getParameters(), [] (int) {});
            e->getTransport().setBpm (120);

            for (const double frequency : { 82.4, 440.0 })
            {
                e->prepare (kSampleRate, kBlockSize);
                std::vector<float> picks (at (1.5), 0.0f);
                auto pick = makeSine (frequency, 0.06, 0.25f);
                for (size_t n = 0; n < pick.size(); ++n)
                    pick[n] *= (float) std::exp (-4.0 * n / pick.size());
                for (const double onset : { 0.25, 0.50 })
                    std::copy (pick.begin(), pick.end(), picks.begin() + at (onset));
                const auto output = render (*e, picks);
                const auto input = rmsRange (picks, at (0.25), at (0.315));
                for (const auto* side : { &output.left, &output.right })
                {
                    const auto level = [&] (double onset) { return rmsRange (*side, at (onset), at (onset + 0.065)); };
                    const auto first = level (0.625);
                    const auto dry = level (0.25);
                    const auto next = level (1.0);
                    const auto clear = frequency < 100.0 ? first < dry * 0.25 : first > dry * 0.45 && first < dry * 0.66;
                    check (std::abs (dry - input) < 1.0e-5 && clear && next < first * 0.3,
                           "dotted eighth preset " + String (i + 1) + (side == &output.left ? " L" : " R")
                             + " at " + String (frequency, 1) + " Hz",
                           String (dB (first / dry), 1) + " dB first repeat vs pick");
                }
            }
        }

        {
            ChainBlock delay (BlockId::delay);
            const auto oldPreset = delay.toValueTree();
            oldPreset.getChildWithName ("Params").removeProperty ("lowcut", nullptr);
            setParam (delay, "lowcut", 270.0f);
            const auto filteredPreset = delay.toValueTree();
            delay.fromValueTree (oldPreset);
            const auto index = delay.getParameters().indexOf ("lowcut");
            const auto oldCut = delay.getParameters().get (index);
            delay.fromValueTree (filteredPreset);
            check (oldCut == 0.0f && delay.getParameters().get (index) == 270.0f,
                   "delay low cut round-trips, and is off for older presets");
        }

        //== Looper: record, play back, overdub, stop, clear
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            auto& looper = e.getLooper();

            const auto phrase = makeSine (330.0, 1.0, 0.2f);
            looper.pressRecordPlay();
            render (e, phrase);                       // record 1 s
            looper.pressRecordPlay();                 // -> playing
            const auto played = render (e, std::vector<float> (at (2.0), 0.0f));

            const auto loopLength = looper.getLengthSeconds();
            const auto inMiddle = std::vector<float> (played.left.begin() + (long) at (0.2), played.left.begin() + (long) at (0.8));
            const auto expected = std::vector<float> (phrase.begin() + (long) at (0.2), phrase.begin() + (long) at (0.8));
            check (std::abs (loopLength - 1.0) < 0.01 && looper.getState() == Looper::State::playing
                     && maxDiff (inMiddle, expected) < 1.0e-4f,
                   "looper: plays back exactly what was recorded", String (loopLength, 3) + " s loop");

            const auto secondPass = rmsRange (played.left, at (1.2), at (1.8));
            check (std::abs (dB (secondPass) - dB (rms (phrase))) < 0.5, "looper: the loop repeats");

            looper.pressRecordPlay();                 // -> overdub
            render (e, makeSine (440.0, 1.0, 0.2f));
            looper.pressRecordPlay();                 // -> playing
            const auto layered = render (e, std::vector<float> (at (1.0), 0.0f));
            const auto has440 = toneMagnitude (layered.left, at (0.1), at (0.9), 440.0);
            const auto has330 = toneMagnitude (layered.left, at (0.1), at (0.9), 330.0);
            check (has440 > 0.05 && has330 > 0.05, "looper: overdub layers a second part on the loop");

            // Loop wrap point must not click (edges are faded).
            check (maxStep (layered.left, 1, layered.left.size()) < 0.06f, "looper: no click at the loop point");

            looper.pressStop();
            const auto stopped = render (e, std::vector<float> (at (0.5), 0.0f));
            check (maxAbs (std::vector<float> (stopped.left.begin() + (long) at (0.05), stopped.left.end())) == 0.0f
                     && looper.getState() == Looper::State::stopped, "looper: stop silences the loop");

            looper.pressClear();
            render (e, std::vector<float> (at (0.1), 0.0f));
            check (looper.getState() == Looper::State::empty && looper.getLengthSeconds() == 0.0, "looper: clear empties it");

            // Real-time safety while looping and overdubbing with the click running.
            e.getMetronome().setEnabled (true);
            looper.pressRecordPlay();
            render (e, phrase);
            looper.pressRecordPlay();
            looper.pressRecordPlay();
            allocationCount.store (0);
            render (e, phrase, 2, 0, kBlockSize, {}, true);
            check (allocationCount.load() == 0, "looper + metronome: no heap allocation in the audio callback");
        }

        //== Tuner: pitch detection
        {
            PitchDetector detector (kSampleRate);
            std::vector<float> window ((size_t) PitchDetector::windowSize);
            auto worstCents = 0.0f;
            String detail;

            const std::pair<float, const char*> strings[] = { { 82.41f, "E2" }, { 110.0f, "A2" }, { 146.83f, "D3" },
                                                              { 196.0f, "G3" }, { 246.94f, "B3" }, { 329.63f, "E4" },
                                                              { 73.42f, "D2" } };   // drop D
            auto allNames = true;

            for (const auto& [hz, name] : strings)
            {
                // Guitar-like: strong harmonics, fundamental weaker than the 2nd harmonic.
                for (size_t i = 0; i < window.size(); ++i)
                {
                    const auto t = (double) i / kSampleRate;
                    window[i] = (float) (0.05 * std::sin (MathConstants<double>::twoPi * hz * t)
                                       + 0.08 * std::sin (MathConstants<double>::twoPi * 2 * hz * t + 0.3)
                                       + 0.04 * std::sin (MathConstants<double>::twoPi * 3 * hz * t + 1.1));
                }

                const auto f = detector.detect (window.data(), (int) window.size());
                const auto note = PitchDetector::noteFor (f);
                worstCents = jmax (worstCents, std::abs (note.cents));
                allNames &= note.name == name;
                detail << name << "=" << note.name << String (note.cents, 1) << "c ";
            }

            check (allNames && worstCents < 2.0f, "tuner: finds every guitar string (incl. drop D) within 2 cents", detail);

            std::fill (window.begin(), window.end(), 0.0f);
            check (detector.detect (window.data(), (int) window.size()) == 0.0f, "tuner: silence = no reading");

            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.setTunerMute (true);
            e.prepare (kSampleRate, kBlockSize);
            const auto tone = makeSine (110.0, 0.5, 0.1f);
            const auto r = render (e, tone);
            std::vector<float> recent ((size_t) PitchDetector::windowSize);
            e.copyRecentInput (recent.data(), (int) recent.size());
            const auto heard = PitchDetector::noteFor (detector.detect (recent.data(), (int) recent.size()));
            check (maxAbs (r.left) == 0.0f && heard.name == "A2", "tuner mode: output muted while the input is still analysed",
                   "heard " + heard.name);
        }
    }

    MemoryBlock readAppSavedState()
    {
        const auto file = File::getSpecialLocation (File::userApplicationDataDirectory)
                            .getChildFile ("EGEngine").getChildFile ("EGEngine.settings");
        PropertiesFile::Options o;
        o.storageFormat = PropertiesFile::storeAsXML;
        PropertiesFile props (file, o);
        info ("app settings: " + file.getFullPathName() + (file.existsAsFile() ? "" : " (missing)"));
        return PluginLibrary::fromBase64 (props.getValue ("lastPluginState"));
    }

    double warmupSeconds = 0.0;

    void runPluginTests (PluginLibrary& library, const PluginDescription& d, bool useAppState)
    {
        std::cout << "\n== Plug-in: " << d.name << " (" << d.manufacturerName << ", " << d.pluginFormatName
                  << " " << d.version << ") ==" << std::endl;
        info ("file: " + d.fileOrIdentifier);

        String error;
        auto first = library.createInstance (d, kSampleRate, kBlockSize, error);
        check (first != nullptr, "plug-in instance created", error);

        if (first == nullptr)
            return;

        HostedPluginSlot::configureLayout (*first);

        // How long until the plug-in's state stops looking like the freshly-created one?
        {
            const auto initialSize = PluginLibrary::getState (*first).getSize();
            const auto start = Time::getMillisecondCounterHiRes();
            auto size = initialSize;

            while (size == initialSize && Time::getMillisecondCounterHiRes() - start < 15000.0)
            {
                MessageManager::getInstance()->runDispatchLoopUntil (50);
                size = PluginLibrary::getState (*first).getSize();
            }

            info ("state size " + String ((int) initialSize) + " -> " + String ((int) size) + " bytes after "
                  + String ((Time::getMillisecondCounterHiRes() - start) / 1000.0, 2) + " s of message-loop time");
        }

        info ("bus layout: " + String (first->getTotalNumInputChannels()) + " in / "
              + String (first->getTotalNumOutputChannels()) + " out, latency "
              + String (first->getLatencySamples()) + " samples, parameters "
              + String (first->getParameters().size()) + ", has editor: " + (first->hasEditor() ? "yes" : "no"));

        const auto input = makeGuitarLikeInput (3.0, 0.25f);

        // Some plug-ins finish loading models/authorisation asynchronously on the
        // message thread, so give them time before feeding audio or reading state.
        auto warmup = []
        {
            if (warmupSeconds > 0.0)
                MessageManager::getInstance()->runDispatchLoopUntil ((int) (warmupSeconds * 1000.0));
        };

        auto renderWith = [&] (std::unique_ptr<AudioPluginInstance>& p)
        {
            AudioEngine e;
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);
            e.getAmp().getSlot (0).setPlugin (std::move (p));
            warmup();
            auto r = render (e, input);
            p = e.getAmp().getSlot (0).releasePlugin();
            return r;
        };

        const auto defaultRender = renderWith (first);
        const auto budgetMs = 1000.0 * kBlockSize / kSampleRate;

        check (allFinite (defaultRender), "output contains no NaN/Inf");
        check (rms (defaultRender.left) > 1.0e-4, "plug-in produces audible output from the guitar-like input",
               "RMS L " + String (Decibels::gainToDecibels (rms (defaultRender.left)), 1) + " dBFS, R "
                 + String (Decibels::gainToDecibels (rms (defaultRender.right)), 1) + " dBFS");
        check (maxDiff (defaultRender.left, input) > 1.0e-3f, "plug-in actually changes the signal (not a silent bypass)");
        check (defaultRender.meanBlockMs < budgetMs * 0.5,
               "average processing time fits the 128-sample budget with headroom",
               "mean " + String (defaultRender.meanBlockMs, 3) + " ms, max " + String (defaultRender.maxBlockMs, 3)
                 + " ms, budget " + String (budgetMs, 3) + " ms");

        //== State round trip. Tweak a parameter first so the state is not just the default.
        StringArray paramNames;
        AudioProcessorParameter* param = nullptr;

        for (auto* p : first->getParameters())
        {
            paramNames.add (p->getName (32));

            // Prefer a parameter that clearly changes the sound; generic macro knobs may be unassigned.
            if (param == nullptr && (p->getName (32).containsIgnoreCase ("gain") || p->getName (32).containsIgnoreCase ("drive")
                                      || p->getName (32).containsIgnoreCase ("volume") || p->getName (32).containsIgnoreCase ("level")))
                param = p;
        }

        info ("parameters: " + paramNames.joinIntoString (", "));

        if (param == nullptr && ! first->getParameters().isEmpty())
            param = first->getParameters().getFirst();

        if (param != nullptr)
        {
            const auto v = param->getValue();
            param->setValueNotifyingHost (v < 0.5f ? 0.75f : 0.25f);
            info ("tweaked parameter '" + param->getName (64) + "' " + String (v, 3) + " -> " + String (param->getValue(), 3));
        }

        const auto state = PluginLibrary::getState (*first);
        check (state.getSize() > 0, "getStateInformation returns data", String ((int) state.getSize()) + " bytes");

        const auto tweakedRender = renderWith (first);
        const auto tweakAudible = maxDiff (tweakedRender.left, defaultRender.left) > 1.0e-3f;
        info (tweakAudible ? "tweaked state sounds different from the default: restore checks below are meaningful"
                           : "WARNING: the tweak is inaudible, so the restore checks below cannot tell states apart; "
                             "use --app-state after choosing a Tone Model in the app");

        // Two orderings: state applied straight after creation (what the app does on startup),
        // and state applied only after the plug-in has finished initialising.
        for (const auto applyEarly : { true, false })
        {
            const String label = applyEarly ? "state set immediately after creation" : "state set after warm-up";

            auto restored = library.createInstance (d, kSampleRate, kBlockSize, error);
            check (restored != nullptr, label + ": instance created", error);

            if (restored == nullptr)
                return;

            HostedPluginSlot::configureLayout (*restored);

            if (applyEarly)
                PluginLibrary::setState (*restored, state);

            warmup();

            if (! applyEarly)
                PluginLibrary::setState (*restored, state);

            warmup();

            const auto restoredState = PluginLibrary::getState (*restored);
            int differing = 0, firstDiff = -1;

            for (size_t i = 0; i < jmin (restoredState.getSize(), state.getSize()); ++i)
                if (restoredState[i] != state[i])
                {
                    if (firstDiff < 0) firstDiff = (int) i;
                    ++differing;
                }

            // Some plug-ins embed per-instance data, so byte identity is reported, not required.
            // Equal size proves the full state was taken; the render comparison below is the real check.
            const auto sizeDetail = String ((int) restoredState.getSize()) + " vs " + String ((int) state.getSize()) + " bytes";

            if (applyEarly)
                info (label + ": state " + (restoredState.getSize() == state.getSize() ? "kept" : "DISCARDED by the plug-in")
                      + " (" + sizeDetail + ") - the app therefore uses PluginStateRestorer");
            else
                check (restoredState.getSize() == state.getSize(), label + ": restored state has the full size", sizeDetail);
            info (label + ": " + (restoredState == state ? String ("byte-identical")
                                                         : String (differing) + " bytes differ, first at offset " + String (firstDiff)));

            if (firstDiff >= 0)
            {
                auto dump = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_state");
                dump.getSiblingFile ("EGHostCheck_state_original.bin").replaceWithData (state.getData(), state.getSize());
                dump.getSiblingFile (String ("EGHostCheck_state_restored_") + (applyEarly ? "early" : "late") + ".bin")
                    .replaceWithData (restoredState.getData(), restoredState.getSize());
            }

            const auto restoredRender = renderWith (restored);
            const auto diff = maxDiff (tweakedRender.left, restoredRender.left);
            check (diff < 1.0e-3f, label + ": restored instance sounds the same as the original",
                   "max diff " + String (diff, 6));
        }

        //== The app's startup path: create, then PluginStateRestorer applies the state when ready.
        {
            auto viaRestorer = library.createInstance (d, kSampleRate, kBlockSize, error);

            if (viaRestorer == nullptr)
                return;

            HostedPluginSlot::configureLayout (*viaRestorer);

            bool finished = false, ok = false;
            String message;
            PluginStateRestorer restorer;
            restorer.start (*viaRestorer, state, true, [&] (bool success, const String& m) { finished = true; ok = success; message = m; });

            for (int i = 0; i < 200 && ! finished; ++i)
                MessageManager::getInstance()->runDispatchLoopUntil (50);

            check (finished && ok, "app restore path (PluginStateRestorer) restores the state", finished ? message : String ("timed out"));

            const auto restorerRender = renderWith (viaRestorer);
            const auto diff = maxDiff (tweakedRender.left, restorerRender.left);
            check (diff < 1.0e-3f, "app restore path: sounds the same as the original", "max diff " + String (diff, 6));
        }

        //== Live state switching on one running instance (what a preset change does).
        if (! first->getParameters().isEmpty())
        {
            auto* knob = first->getParameters().getFirst();
            knob->setValueNotifyingHost (0.2f);
            warmup();
            const auto stateA = PluginLibrary::getState (*first);
            knob->setValueNotifyingHost (0.8f);
            warmup();
            const auto stateB = PluginLibrary::getState (*first);

            int differing = 0;
            for (size_t i = 0; i < jmin (stateA.getSize(), stateB.getSize()); ++i)
                differing += stateA[i] != stateB[i] ? 1 : 0;

            PluginLibrary::setState (*first, stateA);
            warmup();
            const auto readBack = PluginLibrary::getState (*first);
            int diffToA = 0, diffToB = 0;
            for (size_t i = 0; i < jmin (readBack.getSize(), stateA.getSize()); ++i)
            {
                diffToA += readBack[i] != stateA[i] ? 1 : 0;
                diffToB += readBack[i] != stateB[i] ? 1 : 0;
            }

            info ("live state switch probe: '" + knob->getName (32) + "' 0.2 vs 0.8 states differ in "
                  + String (differing) + " bytes; after setState(A) host-side value reads " + String (knob->getValue(), 2)
                  + ", state read back differs from A in " + String (diffToA) + " bytes and from B in " + String (diffToB));
        }

        //== Dual amp: the same plug-in as Amp A (hard left) and Amp B (hard right).
        {
            auto a = library.createInstance (d, kSampleRate, kBlockSize, error);
            auto b = library.createInstance (d, kSampleRate, kBlockSize, error);

            if (a != nullptr && b != nullptr)
            {
                AudioEngine e;
                e.setOutputGainDb (0.0f);
                auto& amp = e.getAmp();
                amp.getParameters().set (AmpSection::aPan, -100.0f);
                amp.getParameters().set (AmpSection::bPan, 100.0f);
                e.prepare (kSampleRate, kBlockSize);
                amp.getSlot (0).setPlugin (std::move (a));
                amp.getSlot (1).setPlugin (std::move (b));
                warmup();

                const auto both = render (e, input);
                amp.getParameters().set (AmpSection::bOn, 0.0f);
                const auto onlyA = render (e, input);
                amp.getParameters().set (AmpSection::aOn, 0.0f);
                const auto none = render (e, input);

                check (rms (both.left) > 1.0e-4 && rms (both.right) > 1.0e-4 && rms (onlyA.right) < 1.0e-6 && rms (onlyA.left) > 1.0e-4,
                       "dual amp: A hard left + B hard right; switching B off leaves only A");
                check (maxDiff (none.left, input) < 1.0e-4f, "dual amp: both amps off = signal passes through");

                amp.getSlot (0).releasePlugin().reset();
                amp.getSlot (1).releasePlugin().reset();
            }
        }

        //== Two VST3s in series inside one block.
        {
            auto firstInChain = library.createInstance (d, kSampleRate, kBlockSize, error);
            auto secondInChain = library.createInstance (d, kSampleRate, kBlockSize, error);
            auto single = library.createInstance (d, kSampleRate, kBlockSize, error);

            if (firstInChain != nullptr && secondInChain != nullptr && single != nullptr)
            {
                auto renderSlots = [&] (std::vector<std::unique_ptr<AudioPluginInstance>*> plugins)
                {
                    AudioEngine e;
                    e.setOutputGainDb (0.0f);
                    auto& block = e.getBlock (BlockId::str);
                    block.setSource (ChainBlock::Source::external);
                    block.setEnabled (true);
                    e.prepare (kSampleRate, kBlockSize);

                    for (size_t i = 0; i < plugins.size(); ++i)
                        block.getPluginSlot ((int) i).setPlugin (std::move (*plugins[i]));

                    warmup();
                    auto r = render (e, input);

                    for (size_t i = 0; i < plugins.size(); ++i)
                        *plugins[i] = block.getPluginSlot ((int) i).releasePlugin();

                    return r;
                };

                const auto one = renderSlots ({ &single });
                const auto two = renderSlots ({ &firstInChain, &secondInChain });
                check (allFinite (two) && maxDiff (one.left, two.left) > 1.0e-3f,
                       "a block can run two VST3s in series (output differs from one instance)");
            }
        }

        //== The same plug-in hosted inside a stomp block (VST3 source) instead of the amp slot.
        {
            auto inBlock = library.createInstance (d, kSampleRate, kBlockSize, error);

            if (inBlock != nullptr)
            {
                AudioEngine e;
                e.setOutputGainDb (0.0f);
                auto& block = e.getBlock (BlockId::reverb);
                block.setSource (ChainBlock::Source::external);
                block.setTrails (false);
                block.setEnabled (true);
                e.prepare (kSampleRate, kBlockSize);
                block.getPluginSlot().setPlugin (std::move (inBlock));
                warmup();

                const auto r = render (e, input);
                check (allFinite (r) && rms (r.left) > 1.0e-4 && maxDiff (r.left, input) > 1.0e-3f,
                       "plug-in also works as the VST3 source of a stomp block (reverb slot)",
                       "RMS " + String (Decibels::gainToDecibels (rms (r.left)), 1) + " dBFS");

                block.getPluginSlot().releasePlugin().reset();
            }
        }

        if (! useAppState)
            return;

        const auto appState = readAppSavedState();

        if (appState.getSize() == 0)
        {
            check (false, "app saved a plug-in state (run EG Engine, choose an amp model, quit, then retry)");
            return;
        }

        auto fromApp = library.createInstance (d, kSampleRate, kBlockSize, error);
        auto fresh   = library.createInstance (d, kSampleRate, kBlockSize, error);

        if (fromApp == nullptr || fresh == nullptr)
            return;

        HostedPluginSlot::configureLayout (*fromApp);
        HostedPluginSlot::configureLayout (*fresh);
        PluginLibrary::setState (*fromApp, appState);

        const auto appRender = renderWith (fromApp);
        const auto freshRender = renderWith (fresh);
        const auto appDiff = maxDiff (appRender.left, freshRender.left);
        info ("app state " + String ((int) appState.getSize()) + " bytes; RMS with app state "
              + String (Decibels::gainToDecibels (rms (appRender.left)), 1) + " dBFS vs default "
              + String (Decibels::gainToDecibels (rms (freshRender.left)), 1) + " dBFS");
        check (appDiff > 1.0e-3f, "state saved by the app changes the sound vs a fresh instance "
                                  "(evidence the chosen amp model was restored)",
               "max diff " + String (appDiff, 6));
    }

    //==============================================================================
    /** Writes a mono 32-bit float WAV (our own temp file) for the IR tests. */
    static File writeTestWav (const String& name, const std::vector<float>& samples, double rate)
    {
        auto file = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_ir").getChildFile (name);
        file.getParentDirectory().createDirectory();
        file.deleteFile();

        WavAudioFormat wav;
        std::unique_ptr<OutputStream> stream (file.createOutputStream().release());

        if (auto writer = std::unique_ptr<AudioFormatWriter> (wav.createWriterFor (stream.get(), rate, 1, 32, {}, 0)))
        {
            stream.release();   // owned by the writer now
            const float* channels[] = { samples.data() };
            writer->writeFromFloatArrays (channels, 1, (int) samples.size());
        }

        return file;
    }

    void runAmpCaptureTests()
    {
        std::cout << "\n== Embedded NAM amp models and cabinet IRs ==" << std::endl;

        const File examples (EG_NAM_EXAMPLES);
        const auto modelFile = examples.getChildFile ("wavenet_a1_standard.nam");
        const auto lstmFile = examples.getChildFile ("lstm.nam");
        const auto input = makeGuitarLikeInput (2.0, 0.25f);

        if (! modelFile.existsAsFile())
        {
            check (false, "NAM example model present", modelFile.getFullPathName());
            return;
        }

        //== Loading and errors
        {
            NamSlot slot;
            slot.prepare (kSampleRate, kBlockSize);
            const auto missing = slot.load (examples.getChildFile ("does-not-exist.nam"));
            const auto junkFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_junk.nam");
            junkFile.replaceWithText ("{ this is not a model");
            const auto junk = slot.load (junkFile);
            junkFile.deleteFile();
            check (missing.isNotEmpty() && junk.isNotEmpty() && ! slot.isLoaded(),
                   "NAM: a missing file and a corrupt file are refused with a message (no crash)", junk);

            const auto error = slot.load (modelFile);
            check (error.isEmpty() && slot.isLoaded() && ! slot.hasSampleRateMismatch(),
                   "NAM: WaveNet A1 standard model loads at 48 kHz", error.isEmpty() ? slot.describe() : error);

            const auto lstmError = slot.load (lstmFile);
            check (lstmError.isEmpty() && slot.isLoaded() && slot.getName() == "lstm",
                   "NAM: LSTM model loads and replaces the previous one", lstmError);
        }

        //== NAM in Amp A of the engine
        {
            // A late reflection can be strong in the side channel after the pick
            // stops. Exercise the amp inputs directly with a side-only signal.
            AmpSection amp;
            amp.prepare (kSampleRate, kBlockSize);
            auto& params = amp.getParameters();
            params.set (AmpSection::aPan, -100);
            params.set (AmpSection::bPan, 100);
            for (int lane = 0; lane < 2; ++lane)
                check (amp.getNam (lane).load (lstmFile).isEmpty(), "stereo amp test loads its model");

            const auto sideEnergy = [&] (bool play) {
                AudioBuffer<float> buffer (2, kBlockSize);
                double energy = 0;
                for (int block = 0; block < 120; ++block)
                {
                    for (int i = 0; i < kBlockSize; ++i)
                    {
                        const float x = play ? 0.12f * (float) std::sin (MathConstants<double>::twoPi * 220
                                                                         * (block * kBlockSize + i) / kSampleRate) : 0.0f;
                        buffer.setSample (0, i, x);
                        buffer.setSample (1, i, -x);
                    }
                    amp.process (buffer, kBlockSize);
                    if (block >= 80)
                        for (int i = 0; i < kBlockSize; ++i)
                        {
                            const auto side = buffer.getSample (0, i) - buffer.getSample (1, i);
                            energy += side * side;
                        }
                }
                return energy;
            };
            const auto silence = sideEnergy (false);
            check (sideEnergy (true) > silence + 0.1, "hard-panned amp pair carries side-only reverb");
            params.set (AmpSection::bOn, 0);
            const auto oneAmp = sideEnergy (true);
            check (std::abs (oneAmp - sideEnergy (false)) < 0.001, "a single amp still receives the mono sum");
        }

        auto namEngine = [&] (AudioEngine& e)
        {
            e.setOutputGainDb (0.0f);
            auto& amp = e.getAmp();
            amp.getParameters().set (AmpSection::bOn, 0.0f);
            amp.getParameters().set (AmpSection::aPan, 0.0f);
            e.prepare (kSampleRate, kBlockSize);
            return amp.getNam (0).load (modelFile);
        };

        {
            AudioEngine e;
            const auto error = namEngine (e);
            allocationCount.store (0);
            const auto r = render (e, input, 2, 0, kBlockSize, {}, true);
            const auto budgetMs = 1000.0 * kBlockSize / kSampleRate;

            check (error.isEmpty() && allFinite (r) && rms (r.left) > 1.0e-4 && maxDiff (r.left, input) > 1.0e-3f
                     && std::abs (rms (r.left) - rms (r.right)) < 1.0e-6,
                   "NAM amp in the engine: audible, finite, different from dry, centred",
                   "rms " + String (Decibels::gainToDecibels (rms (r.left)), 1) + " dBFS");
            check (allocationCount.load() == 0, "NAM amp: no heap allocation in the audio callback",
                   String (allocationCount.load()) + " allocations");
            check (r.maxBlockMs < budgetMs, "NAM amp (WaveNet standard) runs faster than real time at 48 kHz / 128",
                   "mean " + String (r.meanBlockMs, 3) + " ms, max " + String (r.maxBlockMs, 3) + " ms of "
                     + String (budgetMs, 2) + " ms per block");
        }

        //== Cabinet IR: two taps (1.0 at 0, 0.5 at 1 ms) must come out as two taps
        const auto irFile = [&]
        {
            std::vector<float> ir ((size_t) 4800, 0.0f);
            ir[0] = 1.0f;
            ir[48] = 0.5f;
            return writeTestWav ("two-tap.wav", ir, kSampleRate);
        }();

        auto waitForIR = [&] (CabinetIR& cab)
        {
            std::vector<float> silence ((size_t) kBlockSize, 0.0f);

            // Until the swap, Convolution runs its default 1-sample dirac.
            for (int i = 0; i < 400 && cab.getCurrentIRSize() <= 1; ++i)
            {
                cab.process (silence.data(), kBlockSize);   // the swap happens inside process()
                Thread::sleep (5);
            }

            for (int i = 0; i < 100; ++i)   // let Convolution's crossfade to the new IR finish
                cab.process (silence.data(), kBlockSize);
        };

        {
            CabinetIR cab;
            cab.prepare (kSampleRate, kBlockSize);
            const auto bad = cab.load (examples.getChildFile ("lstm.nam"));
            const auto error = cab.load (irFile);
            waitForIR (cab);

            std::vector<float> x ((size_t) kBlockSize * 4, 0.0f);
            x[10] = 1.0f;

            for (size_t pos = 0; pos < x.size(); pos += (size_t) kBlockSize)
                cab.process (x.data() + pos, kBlockSize);

            const auto first = x[10], second = x[58];
            float elsewhere = 0.0f;
            for (size_t i = 0; i < x.size(); ++i)
                if (i != 10 && i != 58)
                    elsewhere = jmax (elsewhere, std::abs (x[i]));

            const auto unitEnergy = std::abs (first - 1.0f / std::sqrt (1.25f)) < 0.01f;
            check (bad.isNotEmpty() && error.isEmpty() && cab.getCurrentIRSize() > 1 && unitEnergy
                     && std::abs (second / first - 0.5f) < 0.01f && elsewhere < 1.0e-3f * std::abs (first),
                   "cabinet IR: convolution reproduces the IR (taps at 0 and 1 ms, ratio 0.5, zero latency, unit energy)",
                   "taps " + String (first, 4) + " / " + String (second, 4) + ", ratio " + String (second / first, 4));
        }

        {
            // The audio thread keeps running while the message thread loads IRs.
            CabinetIR cab;
            cab.prepare (kSampleRate, kBlockSize);
            std::vector<float> ir (480, 0.0f);
            ir[0] = 1.0f;
            const auto file = writeTestWav ("race.wav", ir, kSampleRate);
            std::atomic<bool> stop { false }, finite { true };

            std::thread audio ([&]
            {
                std::vector<float> block ((size_t) kBlockSize);

                while (! stop.load())
                {
                    std::fill (block.begin(), block.end(), 0.1f);
                    cab.process (block.data(), kBlockSize);

                    for (const auto v : block)
                        if (! std::isfinite (v))
                            finite.store (false);
                }
            });

            String error;

            for (int i = 0; i < 300 && error.isEmpty(); ++i)
                error = cab.load (file);

            stop.store (true);
            audio.join();
            check (error.isEmpty() && finite.load(), "300 IR loads while the audio thread runs: no crash, output stays finite", error);
        }

        //== Cab footswitch in the amp lane: off = the amp without IR; on changes the sound;
        //   switching while playing does not click.
        {
            AudioEngine plain, cabbed;
            namEngine (plain);
            namEngine (cabbed);

            const auto lowpassIR = [&]
            {
                std::vector<float> ir ((size_t) 480);
                for (size_t i = 0; i < ir.size(); ++i)
                    ir[i] = std::exp (-(float) i / 40.0f);   // dark "cabinet"
                return writeTestWav ("dark.wav", ir, kSampleRate);
            }();

            auto& amp = cabbed.getAmp();
            amp.getCabinet (0).load (lowpassIR);
            waitForIR (amp.getCabinet (0));
            amp.getParameters().set (AmpSection::aCab, 0.0f);

            const auto ref = render (plain, input);
            const auto off = render (cabbed, input);
            check (maxDiff (ref.left, off.left) < 1.0e-5f, "Cab off: lane sounds exactly like the amp without an IR",
                   "max diff " + String (maxDiff (ref.left, off.left), 7));

            amp.getParameters().set (AmpSection::aCab, 1.0f);
            const auto on = render (cabbed, input);
            check (maxDiff (ref.left, on.left) > 1.0e-3f && allFinite (on), "Cab on: the IR changes the sound");

            // Toggle mid-phrase and look for a jump bigger than the signal itself makes.
            const auto toggled = render (cabbed, input, 2, 0, kBlockSize, [&] (size_t pos)
            {
                if (pos == at (0.75)) amp.getParameters().set (AmpSection::aCab, 0.0f);
                if (pos == at (1.25)) amp.getParameters().set (AmpSection::aCab, 1.0f);
            });
            const auto normalStep = jmax (maxStep (on.left, at (0.5), at (1.5)), maxStep (off.left, at (0.5), at (1.5)));
            const auto worstStep = maxStep (toggled.left, at (0.5), at (1.5));
            check (worstStep <= normalStep * 1.5f + 1.0e-4f, "Cab on/off while playing does not click",
                   "max step " + String (worstStep, 4) + " vs " + String (normalStep, 4));
        }

        //== Presets: paths are stored; a moved file is reported and leaves the lane empty
        {
            AudioEngine e;
            namEngine (e);
            e.getAmp().getCabinet (0).load (irFile);
            const auto tree = e.getAmp().toValueTree();

            AudioEngine other;
            other.prepare (kSampleRate, kBlockSize);
            StringArray problems;
            other.getAmp().fromValueTree (tree, &problems);
            check (problems.isEmpty() && other.getAmp().getNam (0).getFile() == modelFile
                     && other.getAmp().getCabinet (0).getFile() == irFile && ! other.getAmp().getNam (1).isLoaded(),
                   "Amp tree stores the NAM model and IR paths and loads them back");

            auto moved = tree.createCopy();
            moved.setProperty ("aNam", examples.getChildFile ("moved-away.nam").getFullPathName(), nullptr);
            moved.removeProperty ("aIr", nullptr);
            other.getAmp().fromValueTree (moved, &problems);
            check (problems.size() == 1 && ! other.getAmp().getNam (0).isLoaded() && ! other.getAmp().getCabinet (0).isLoaded(),
                   "a missing NAM file is reported and the lane stays empty; no IR in the preset clears it",
                   problems.joinIntoString ("; "));
        }

        //== Rig: loading a NAM model is part of the preset; a preset without one clears it
        {
            const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_nam_presets");
            presetDir.deleteRecursively();   // our own temporary folder
            Rig rig (presetDir);
            rig.getEngine().prepare (kSampleRate, kBlockSize);
            const auto empty = rig.capturePreset();

            rig.loadAmpModel (0, modelFile);
            rig.loadCabinet (1, irFile);
            const auto withNam = rig.capturePreset();
            const auto ampTree = withNam.getChildWithName ("Amp");

            rig.applyPreset (empty);
            MessageManager::getInstance()->runDispatchLoopUntil (400);
            const auto clearedOk = ! rig.getEngine().getAmp().getNam (0).isLoaded() && ! rig.getEngine().getAmp().getCabinet (1).isLoaded();

            rig.applyPreset (withNam);
            MessageManager::getInstance()->runDispatchLoopUntil (400);

            check (ampTree.getProperty ("aNam").toString() == modelFile.getFullPathName()
                     && ampTree.getProperty ("bIr").toString() == irFile.getFullPathName()
                     && clearedOk && rig.getEngine().getAmp().getNam (0).isLoaded() && rig.getEngine().getAmp().getCabinet (1).isLoaded(),
                   "preset switch loads / clears NAM models and IRs per lane");
            presetDir.deleteRecursively();
        }
    }

    //==============================================================================
    void runMidiTests()
    {
        std::cout << "\n== MIDI foot controller ==" << std::endl;
        using T = Command::Type;
        const auto cc = [] (int number, int value, int channel = 1) { return MidiMessage::controllerEvent (channel, number, value); };
        const auto names = [] (const MidiMap::Result& r)
        {
            StringArray s;
            for (const auto& c : r.commands) s.add (c.toId());
            return s.joinIntoString (",");
        };

        {
            MidiMap map;
            const Command delay { T::toggleBlock, (int) BlockId::delay };
            map.learnCommand (delay);
            const auto learnPress = map.handle (cc (80, 127));
            const auto release = map.handle (cc (80, 0));
            check (learnPress.learned == "CC 80" && learnPress.commands.empty() && release.commands.empty()
                     && map.getTrigger (delay).describe() == "CC 80",
                   "learn: pressing a footswitch (CC 80 127) binds it; the release does not fire it", learnPress.learned);

            const auto press = map.handle (cc (80, 127));
            const auto up = map.handle (cc (80, 0));
            const auto otherChannel = map.handle (cc (80, 127, 5));
            check (names (press) == delay.toId() && up.commands.empty() && names (otherChannel) == delay.toId(),
                   "momentary switch: fires on press only, on any channel", names (press));

            map.latchingSwitches = true;
            const auto a = map.handle (cc (80, 0));
            const auto b = map.handle (cc (80, 127));
            check (a.commands.size() == 1 && b.commands.size() == 1, "latching switch: every CC message fires");
            map.latchingSwitches = false;

            // Program change: preset by number unless bound
            const auto pc = map.handle (MidiMessage::programChange (1, 2));
            check (pc.commands.size() == 1 && pc.commands[0] == Command { T::midiProgram, 2 },
                   "PC 2 selects bank position 3 (PC 0 = preset 1)");
            map.handle (cc (0, 1, 3));
            map.handle (cc (32, 2, 3));
            const auto bankedPc = map.handle (MidiMessage::programChange (3, 5));
            check (bankedPc.commands.size() == 1 && bankedPc.commands[0] == Command { T::midiProgram, 5, 130 },
                   "CC 0 and CC 32 combine into a 14-bit bank number for Program Change on that channel");

            map.learnCommand ({ T::selectScene, 1 });
            map.handle (MidiMessage::programChange (1, 2));
            const auto boundPc = map.handle (MidiMessage::programChange (1, 2));
            check (boundPc.commands.size() == 1 && boundPc.commands[0] == Command { T::selectScene, 1 },
                   "a learned PC runs its command instead of selecting a preset");

            map.programChangeSelectsPreset = false;
            check (map.handle (MidiMessage::programChange (1, 7)).commands.empty(), "PC preset select can be turned off");
            map.programChangeSelectsPreset = true;

            const auto note = map.assign ({ T::tapTempo, 0 }, { MidiTrigger::Kind::note, 0, 60 });
            check (note.isEmpty() && names (map.handle (MidiMessage::noteOn (1, 60, (uint8) 100))) == "tapTempo"
                     && map.handle (MidiMessage::noteOff (1, 60)).commands.empty(),
                   "note-on fires (tap tempo on a pad), note-off does not");

            const auto duplicate = map.assign ({ T::toggleMute, 0 }, { MidiTrigger::Kind::cc, 0, 80 });
            check (duplicate.isNotEmpty() && ! map.getTrigger ({ T::toggleMute, 0 }).isValid(),
                   "a CC already bound is refused for another command", duplicate);

            // Expression pedal on a knob
            const MidiParameterTarget mix { "delay", "mix" };
            map.learnParameter (mix);
            const auto refusedPc = map.handle (MidiMessage::programChange (1, 4));
            const auto stillLearning = map.isLearning();
            const auto learnCc = map.handle (cc (11, 64));
            check (refusedPc.learnError.isNotEmpty() && refusedPc.commands.empty() && stillLearning && learnCc.learned == "CC 11",
                   "knob learn ignores a PC (it needs a CC) and keeps waiting for the pedal", refusedPc.learnError);

            const auto pedal = map.handle (cc (11, 127));
            check (pedal.parameters.size() == 1 && pedal.parameters[0].target == mix && pedal.parameters[0].normalised == 1.0f
                     && pedal.commands.empty(), "expression pedal CC 11 drives the delay mix (0..127 -> 0..1)");

            MidiMap restored;
            restored.fromValueTree (map.toValueTree());
            check (restored.getTrigger (delay) == map.getTrigger (delay)
                     && restored.getTrigger ({ T::selectScene, 1 }).kind == MidiTrigger::Kind::programChange
                     && restored.getParameterTrigger (mix).number == 11 && restored.programChangeSelectsPreset,
                   "MIDI bindings survive save/load");
        }

        //== Rig: CC value onto a parameter range, with the knob's skew; switches snap
        {
            const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_midi_presets");
            presetDir.deleteRecursively();   // our own temporary folder
            Rig rig (presetDir);
            auto& delay = rig.getEngine().getBlock (BlockId::delay).getParameters();
            const auto mixIndex = delay.indexOf ("mix");
            const auto& mixSpec = delay.spec (mixIndex);

            rig.setParameterNormalised ("delay", "mix", 0.0f);
            const auto low = delay.get (mixIndex);
            rig.setParameterNormalised ("delay", "mix", 1.0f);
            const auto high = delay.get (mixIndex);
            const auto unknown = rig.setParameterNormalised ("delay", "nope", 0.5f);

            const auto& amp = rig.getEngine().getAmp().getParameters();
            rig.setParameterNormalised ("amp", "bOn", 0.2f);
            const auto bOff = amp.get (AmpSection::bOn) == 0.0f;

            check (low == mixSpec.minValue && high == mixSpec.maxValue && ! unknown && bOff && rig.isModified(),
                   "Rig maps a CC onto a knob's full range; switches snap; unknown ids are ignored");
            presetDir.deleteRecursively();
        }
    }

    //==============================================================================
    void runCaptureTests()
    {
        std::cout << "\n== Re-amp capture (NAM training data) ==" << std::endl;

        // A test signal laid out like NAM's v3_0_0.wav: the first 9 s repeat at the end, and
        // two blips at 10.5 s and 11.5 s with silence around them (480000 .. 600000).
        constexpr int64 v = 432000;
        const int64 n = 2 * v + 200000;
        std::vector<float> x ((size_t) n, 0.0f);
        Random random (7);

        for (int64 i = 0; i < n - v; ++i)
            if (i < 480000 || i >= 600000)
                x[(size_t) i] = (random.nextFloat() * 2.0f - 1.0f) * 0.3f;

        for (int64 i = 0; i < v; ++i)
            x[(size_t) (n - v + i)] = x[(size_t) i];

        x[504000] = x[552000] = 0.5f;

        // A "pedal": soft clipping and a round trip of `delay` samples
        auto pedal = [] (float s) { return 0.5f * std::tanh (2.0f * s); };
        {
            const auto probe = ReampCapture::makeDriveInput();
            constexpr int delay = 273;
            std::vector<float> wet (probe.size());
            std::transform (probe.begin(), probe.end() - delay, wet.begin() + delay, pedal);
            const auto result = ReampCapture::analyse (probe, wet, 48000);
            check (probe.size() == 30 * 48000 && result.passed() && result.latencySamples == delay
                   && result.replicateEsr && *result.replicateEsr < 1.0e-8,
                   "guided Gain/Tone stimulus measures pedal latency and repeatability");
        }
        auto through = [&] (int delay, float scale)
        {
            std::vector<float> y ((size_t) n, 0.0f);

            for (int64 i = delay; i < n; ++i)
                y[(size_t) i] = jlimit (-1.0f, 1.0f, scale * pedal (x[(size_t) (i - delay)]));

            return y;
        };

        {
            const auto a = ReampCapture::analyse (x, through (200, 1.0f), 48000.0);
            check (a.looksLikeNamV3, "a signal laid out like NAM's v3 input is recognised");
            check (a.passed() && a.latencySamples == 200 && a.replicateEsr && *a.replicateEsr < ReampCapture::maxReplicateEsr,
                   "a clean take passes, with the delay the trainer's blip calibration finds",
                   "delay " + String (a.latencySamples.value_or (-99999)) + ", ESR "
                       + String (a.replicateEsr.value_or (-1.0), 5) + " " + a.problems.joinIntoString ("; "));
        }
        {
            const auto a = ReampCapture::analyse (x, through (200, 4.0f), 48000.0);
            check (! a.passed() && a.clippedSamples > 0 && a.problems[0].startsWith ("CLIPPED"),
                   "a clipped return is refused (the trainer stops at full scale)", a.problems.joinIntoString ("; "));
        }
        {
            auto y = through (200, 1.0f);
            std::fill (y.begin() + (n - v / 2), y.begin() + (n - v / 2 + 20000), 0.0f);
            const auto a = ReampCapture::analyse (x, y, 48000.0);
            check (! a.passed() && a.replicateEsr && *a.replicateEsr > ReampCapture::maxReplicateEsr,
                   "a dropout is caught by the start/end repeat check", "ESR " + String (a.replicateEsr.value_or (-1.0), 4));
        }
        {
            const auto a = ReampCapture::analyse (x, std::vector<float> ((size_t) n, 0.0f), 48000.0);
            check (! a.passed() && a.problems.joinIntoString (" ").contains ("NO SIGNAL"), "a silent return is refused");
        }
        {
            const auto a = ReampCapture::analyse (x, through (200, 1.0f), 44100.0);
            check (! a.looksLikeNamV3 && a.passed() && ! a.latencySamples,
                   "another test signal is recorded, with the trainer's checks skipped");
        }

        // The engine path: the capture owns the outputs; the pedal is a loopback from the
        // test output (channel 0) into the return (channel 1), 300 samples later.
        {
            AudioEngine engine;
            engine.prepare (48000.0, kBlockSize);
            auto& capture = engine.getReampCapture();
            capture.setInput (x, 48000.0);

            ReampCapture::Settings settings;
            settings.outputChannel = 0;
            settings.returnChannel = 1;
            check (capture.start (settings, 44100.0).isNotEmpty(), "a capture refuses a device at another rate");
            check (capture.start (settings, 48000.0).isEmpty() && capture.isRunning(), "a capture starts");

            constexpr int delay = 300;
            std::vector<float> played, otherOut, history ((size_t) n + 100000, 0.0f);
            std::vector<float> guitar ((size_t) kBlockSize, 0.1f), ret ((size_t) kBlockSize), outL ((size_t) kBlockSize),
                               outR ((size_t) kBlockSize);
            int64 t = 0;
            int blocks = 0;

            while (capture.isRunning() && ++blocks < 20000)
            {
                for (int i = 0; i < kBlockSize; ++i)
                    ret[(size_t) i] = t + i >= delay ? pedal (history[(size_t) (t + i - delay)]) : 0.0f;

                const float* inputs[] { guitar.data(), ret.data() };
                float* outputs[] { outL.data(), outR.data() };
                engine.processBlock (inputs, 2, outputs, 2, kBlockSize);

                for (int i = 0; i < kBlockSize; ++i)
                    history[(size_t) (t + i)] = outL[(size_t) i];

                played.insert (played.end(), outL.begin(), outL.end());
                otherOut.insert (otherOut.end(), outR.begin(), outR.end());
                t += kBlockSize;
            }

            const std::vector<float> playedPart (played.begin(), played.begin() + (std::ptrdiff_t) jmin ((int64) played.size(), n));
            check (capture.isFinished() && playedPart == x,
                   "the test output plays the input file sample for sample, from the take's first sample");
            check (maxAbs (otherOut) == 0.0f, "every other output stays silent during the take (the rig is not heard)");

            const auto& recording = capture.getRecording();
            const auto a = ReampCapture::analyse (x, recording, 48000.0);
            check ((int64) recording.size() == n && a.passed() && a.latencySamples == delay,
                   "the take has the input's length and the trainer would find the round trip",
                   "delay " + String (a.latencySamples.value_or (-99999)) + " " + a.problems.joinIntoString ("; "));

            auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheckCapture");
            folder.deleteRecursively();
            const auto wav = folder.getChildFile ("output.wav");
            const auto error = ReampCapture::writeWav (wav, recording, 48000.0);
            ReampCapture readBack;
            const auto readError = readBack.loadInput (wav);
            float diff = 0.0f;

            if (readError.isEmpty())
                for (size_t i = 0; i < recording.size(); ++i)
                    diff = jmax (diff, std::abs (readBack.getInput()[i] - recording[i]));

            check (error.isEmpty() && readError.isEmpty() && readBack.getInputLength() == n && diff < 1.0e-6f,
                   "output.wav is mono 24-bit at the input's length", error + readError + " diff " + String (diff, 8));
            check (ReampCapture::writeWav (wav, recording, 48000.0).isNotEmpty(), "an existing output.wav is not overwritten");
            folder.deleteRecursively();

            capture.reset();
            engine.processBlock (std::array<const float*, 2> { guitar.data(), ret.data() }.data(), 2,
                                 std::array<float*, 2> { outL.data(), outR.data() }.data(), 2, kBlockSize);
            check (! capture.isRunning() && ! capture.isFinished(), "after the take the rig plays again");

            capture.start (settings, 48000.0);
            const float* inputs[] { guitar.data(), ret.data() };
            float* outputs[] { outL.data(), outR.data() };
            engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
            capture.cancel();
            check (! capture.isRunning() && ! capture.process (inputs, 2, outputs, 2, kBlockSize),
                   "a cancelled take hands the outputs back at once");

            for (const auto probe : { false, true })
            {
                engine.setMuted (false);
                const auto started = probe ? capture.startProbe (std::vector<float> (1024, 0.25f), settings, kSampleRate)
                                           : capture.start (settings, kSampleRate);
                engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
                engine.panic();
                std::fill (outL.begin(), outL.end(), 1.0f);
                std::fill (outR.begin(), outR.end(), 1.0f);
                engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
                check (started.isEmpty() && capture.wasStoppedByPanic() && engine.isMuted()
                       && maxAbs (outL) == 0 && maxAbs (outR) == 0,
                       probe ? "panic stops the probe and silences both outputs" : "panic stops the take and silences both outputs");
            }
        }

        // Level calibration: measurement runs through the same engine path, 300 samples of round
        // trip and a cable that halves the level (-6.02 dB)
        {
            const auto sine = ReampCapture::makeSine (48000.0, 2.0, -12.0f);
            check (std::abs (ReampCapture::sineLevelDb (sine, 48000.0) + 12.0f) < 0.05f
                       && std::abs (ReampCapture::peakDb (sine) + 12.0f) < 0.05f,
                   "the calibration tone is a -12 dBFS sine and is measured as one");

            for (const auto rate : { 44100.0, 48000.0, 96000.0 })
            {
                auto hum = ReampCapture::makeSine (rate, 2.0, -36.0f, 60.0);
                check (ReampCapture::sineLevelDb (hum, rate) < -70.0f, "send rejects isolated 60 Hz hum", String (rate));
                const auto weakTone = ReampCapture::makeSine (rate, 2.0, -45.0f);
                FloatVectorOperations::add (hum.data(), weakTone.data(), (int) hum.size());
                check (ReampCapture::sineLevelDb (hum, rate) < -70.0f, "send rejects a tone buried in hum");
                const auto tone = ReampCapture::makeSine (rate, 2.0, -18.0f);
                FloatVectorOperations::add (hum.data(), tone.data(), (int) hum.size());
                const auto expected = Decibels::gainToDecibels (Decibels::decibelsToGain (-18.0f) + Decibels::decibelsToGain (-45.0f));
                check (std::abs (ReampCapture::sineLevelDb (hum, rate) - expected) < 0.1f,
                       "send measures the tone level in the presence of hum");
            }

            PropertySet properties;
            properties.setValue ("captureGuitarPeakDb", -10.0);
            properties.setValue ("captureSendGainDb", -3.0);
            CaptureCalibration calibration (properties);
            calibration.selectRoute ("ASIO: output 1 / DI");
            check (! calibration.sliderLevel (-1.0f), "legacy measurements without a route require remeasurement");
            calibration.setGuitarPeak (-10.0f);
            calibration.setSendGain (-3.0f);
            check (calibration.sliderLevel (-1.0f) == -6.0f && ! calibration.sliderLevel (-20.0f),
                   "only an attainable test level is marked as measured");
            calibration.setManual (true);
            CaptureCalibration reopened (properties);
            reopened.selectRoute ("ASIO: output 1 / DI");
            check (reopened.targetLevel (-1.0f) == -6.0f && ! reopened.sliderLevel (-1.0f),
                   "reopening preserves the route measurements and a manual level override");
            reopened.setGuitarPeak (-45.0f);
            check (! reopened.sliderLevel (-1.0f), "a target below the slider range is not marked as measured");
            reopened.selectRoute ("ASIO: output 2 / DI");
            check (! reopened.guitarPeak && ! reopened.sendGain && ! reopened.sliderLevel (-1.0f),
                   "changing capture route invalidates the measurements");

            AudioEngine engine;
            engine.prepare (48000.0, kBlockSize);
            auto& capture = engine.getReampCapture();
            capture.setInput (x, 48000.0);

            ReampCapture::Settings settings;
            settings.outputChannel = 0;
            settings.returnChannel = 1;
            settings.levelDb = -20.0f;   // ignored by measurement runs

            auto runLoopback = [&] (std::function<float (int64, const std::vector<float>&)> returnSignal,
                                    std::vector<float>& otherOut)
            {
                std::vector<float> history ((size_t) n + 200000, 0.0f), guitar ((size_t) kBlockSize, 0.0f),
                                   ret ((size_t) kBlockSize), outL ((size_t) kBlockSize), outR ((size_t) kBlockSize);
                int64 t = 0;

                for (int blocks = 0; capture.isRunning() && blocks < 20000; ++blocks)
                {
                    for (int i = 0; i < kBlockSize; ++i)
                        ret[(size_t) i] = returnSignal (t + i, history);

                    const float* inputs[] { guitar.data(), ret.data() };
                    float* outputs[] { outL.data(), outR.data() };
                    engine.processBlock (inputs, 2, outputs, 2, kBlockSize);

                    for (int i = 0; i < kBlockSize; ++i)
                        history[(size_t) (t + i)] = outL[(size_t) i];

                    otherOut.insert (otherOut.end(), outR.begin(), outR.end());
                    t += kBlockSize;
                }
            };

            check (capture.startProbe (sine, settings, 48000.0).isEmpty() && capture.isProbe(), "a send measurement starts");
            std::vector<float> otherOut;
            runLoopback ([] (int64 t, const std::vector<float>& h) { return t >= 300 ? 0.5f * h[(size_t) (t - 300)] : 0.0f; },
                         otherOut);
            const auto sendGain = ReampCapture::sineLevelDb (capture.getRecording(), 48000.0) - ReampCapture::probeSineDb;
            check (capture.isFinished() && std::abs (sendGain + 6.02f) < 0.1f && maxAbs (otherOut) == 0.0f,
                   "Measure send finds what the cable does to the level (-6.02 dB), other outputs silent",
                   String (sendGain, 3) + " dB");
            check (capture.getInput() == x, "a measurement keeps the loaded input file");
            capture.reset();

            // Listening: nothing is played, the guitar (a -12 dBFS tone here) is recorded
            std::vector<float> silentOut;
            check (capture.startProbe (std::vector<float> (48000, 0.0f), settings, 48000.0).isEmpty(), "a guitar measurement starts");
            runLoopback ([] (int64 t, const std::vector<float>&) { return 0.25f * (float) std::sin (0.13 * (double) t); },
                         silentOut);
            check (std::abs (ReampCapture::peakDb (capture.getRecording()) + 12.04f) < 0.1f,
                   "Measure guitar records the return's peak", String (ReampCapture::peakDb (capture.getRecording()), 2));
            capture.reset();

            // The test level: guitar peaks at -10 dBFS on the return input, the file at -1 dBFS,
            // the cable loses 3 dB: play the file 6 dB down and its peak reaches the pedal at -10.
            const auto level = ReampCapture::testLevelFor (-10.0f, -1.0f, -3.0f);
            check (std::abs (level + 6.0f) < 1.0e-4f && std::abs (-1.0f + level - 3.0f + 10.0f) < 1.0e-4f,
                   "the test level makes the file reach the pedal as hot as the guitar");

            // A take after measurements plays the input file again, at the take's level
            settings.levelDb = 0.0f;
            check (capture.start (settings, 48000.0).isEmpty() && ! capture.isProbe(), "a take starts after measurements");
            std::vector<float> unusedOut;
            runLoopback ([] (int64, const std::vector<float>&) { return 0.0f; }, unusedOut);
            check (capture.isFinished() && (int64) capture.getRecording().size() == n,
                   "the take after measurements has the input file's length");
            capture.reset();
        }
    }

    void runNamPedalTests()
    {
        std::cout << "\n== NAM capture in a pedal block ==" << std::endl;

        {
            const auto demo = File (__FILE__).getParentDirectory().getParentDirectory()
                                  .getChildFile ("models/Conditional Drive Demo.nam");
            ChainBlock drive (BlockId::dbd);
            auto& capture = drive.getNam();
            const auto error = capture.load (demo);
            check (error.isEmpty() && capture.hasDriveControls(), "the conditioned drive has two control inputs", error);
            if (error.isEmpty())
            {
                drive.setSource (ChainBlock::Source::nam);
                drive.setEnabled (true);
                const auto run = [&] (float gain, float tone) {
                    capture.setDriveGain (gain);
                    capture.setDriveTone (tone);
                    drive.prepare (kSampleRate, kBlockSize);
                    AudioBuffer<float> b (2, kBlockSize);
                    for (int k = 0; k < 12; ++k)
                    {
                        for (int i = 0; i < kBlockSize; ++i)
                        {
                            const float x = 0.12f * (float) std::sin (0.25 * (i + k * kBlockSize));
                            b.setSample (0, i, x);
                            b.setSample (1, i, x);
                        }
                        drive.process (b, kBlockSize);
                    }
                    return b.getRMSLevel (0, 0, kBlockSize);
                };
                const auto low = run (2, 2);
                check (run (8, 2) > low * 1.1f && run (2, 8) > low * 1.1f,
                       "Gain and Tone independently change the rendered capture");
                capture.setDriveGain (4);
                capture.setDriveTone (2.5f);
                ChainBlock restored (BlockId::dbd);
                restored.fromValueTree (drive.toValueTree());
                check (restored.getNam().hasDriveControls() && restored.getNam().getDriveGain() == 4
                       && restored.getNam().getDriveTone() == 2.5f, "a preset recalls the conditioned drive and its knobs");
            }
        }
        {
            // The capture window's pedal list comes from capture-pedals.json in the data folder: entries turning one or
            // two knobs are kept, others dropped, and each lists every control with where it stays
            const auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_pedals");
            folder.createDirectory();
            folder.getChildFile ("capture-pedals.json").replaceWithText (R"([
                { "id": "two", "name": "Pedal A", "part": " drive", "controls": [ { "name": "Gain" }, { "name": "High" },
                                                                                  { "name": "Volume", "fixed": "12" } ] },
                { "id": "one", "name": "Pedal B", "controls": [ { "name": "Level" } ] },
                { "id": "narrow", "name": "Pedal D", "controls": [ { "name": "Gain", "min": 20 }, { "name": "Tone" } ] },
                { "id": "three", "name": "Pedal C", "controls": [ { "name": "A" }, { "name": "B" }, { "name": "C" } ] } ])");
            const auto& pedals = capturePedals (folder);
            const auto* two = findCapturePedal (folder, "two");
            const auto* narrow = findCapturePedal (folder, "narrow");
            check (narrow != nullptr && narrow->plan()[0] == "g2_t0" && narrow->plan()[3] == "g6_t10"
                     && narrow->plan()[9] == "g4_t2.5" && narrow->plan()[10] == "g8_t7.5" && two->plan()[3] == "g5_t10",
                   "a knob that is silent at its left end is recorded from the position that sounds (range min 20 %)",
                   narrow != nullptr ? narrow->plan().joinIntoString (" ") : String());
            // A take with no signal at the start of a knob's range: that knob starts 20 points higher, the plan follows
            {
                auto pedal = *two;
                const auto starts = pedal.raisedStarts (pedal.plan()[0]);          // g0_t0: Gain and High at the start
                const auto middle = pedal.raisedStarts (pedal.plan()[1]);          // g0_t5: only Gain at the start
                check (starts.size() == 2 && starts[0].first == "Gain" && starts[0].second == 20.0 && starts[1].first == "High"
                         && middle.size() == 1 && middle[0].first == "Gain" && pedal.raisedStarts (pedal.plan()[4]).empty(),
                       "a take without signal offers to raise the knobs that stand at the start of their range");
                pedal.setMinPercent ("Gain", 20.0);
                const auto raised = pedal.plan();
                auto reopened = *two;
                reopened.applyRanges (JSON::parse (R"([ { "name": "Gain", "min": 20, "max": 100 }, { "name": "High", "min": 0, "max": 100 } ])"));
                check (raised[0] == "g2_t0" && raised[3] == "g6_t10" && raised == reopened.plan()
                         && pedal.raisedStarts ("g8_t0").empty() == false && pedal.raisedStarts (raised[0])[0].second == 40.0,
                       "a raised start gives a new plan, which a reopened session rebuilds from its saved ranges",
                       raised.joinIntoString (" "));
            }
            check (pedals.size() == 3 && two != nullptr && two->title() == "Pedal A drive"
                     && two->turned() == StringArray { "Gain", "High" } && two->plan().size() == 11
                     && pedals[1].turned() == StringArray { "Level" } && pedals[1].plan().size() == 8 && pedals[1].plan()[1] == "g2_t5"
                     && findCapturePedal (folder, "three") == nullptr,
                   "the capture window reads the player's pedals and their knobs from capture-pedals.json");
            folder.deleteRecursively();
        }
        {
            // A knob capture names its knobs as on the pedal; a one-knob pedal has a single name
            const auto demo = File (__FILE__).getParentDirectory().getParentDirectory()
                                  .getChildFile ("models/Conditional Drive Demo.nam");
            auto json = JSON::parse (demo);
            ChainBlock drive (BlockId::dbd);
            check (drive.getNam().load (demo).isEmpty() && drive.getNam().getControlNames() == StringArray { "Gain", "Tone" },
                   "a knob capture without names shows Gain and Tone");
            const auto named = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_named.nam");
            for (const auto& names : { StringArray { "Gain", "High" }, StringArray { "Volume" } })
            {
                json.getProperty ("metadata", var()).getDynamicObject()->setProperty ("neoul_control_names", var (names));
                named.replaceWithText (JSON::toString (json, true));
                const auto error = drive.getNam().load (named);
                check (error.isEmpty() && drive.getNam().getControlNames() == names,
                       "a knob capture shows the pedal's own knob names (" + names.joinIntoString (", ") + ")", error);
            }
            named.deleteFile();
        }

        // NeuralAmpModelerCore's own example models (the repo is found from this source file)
        const auto models = File (__FILE__).getParentDirectory().getParentDirectory()
                                .getChildFile ("external/NeuralAmpModelerCore/example_models");
        const auto wavenet = models.getChildFile ("wavenet.nam");

        if (! wavenet.existsAsFile())
        {
            check (false, "the NAM example models are there", models.getFullPathName());
            return;
        }

        auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheckNam");
        folder.deleteRecursively();
        folder.createDirectory();

        // Copies of one model that differ only in the levels their metadata states
        auto withLevels = [&] (const String& name, double inputDbu, double outputDbu)
        {
            auto json = JSON::parse (wavenet);
            auto* metadata = json.getProperty ("metadata", var()).getDynamicObject();
            metadata->setProperty ("input_level_dbu", inputDbu);
            metadata->setProperty ("output_level_dbu", outputDbu);
            const auto file = folder.getChildFile (name);
            file.replaceWithText (JSON::toString (json, true));
            return file;
        };

        const auto at12 = withLevels ("out12.nam", 12.0, 12.0);
        const auto at18 = withLevels ("out18.nam", 12.0, 18.0);
        const auto id = BlockId::klt;
        const auto input = makeSine (220.0, 1.0, 0.1f);

        // Runs a block in its own chain position (stereo, the same on both sides)
        auto run = [&] (ChainBlock& block, const std::vector<float>& in)
        {
            AudioBuffer<float> buffer (2, kBlockSize);
            std::vector<float> left, right;

            for (size_t pos = 0; pos < in.size(); pos += (size_t) kBlockSize)
            {
                const auto n = (int) jmin ((size_t) kBlockSize, in.size() - pos);

                for (int ch = 0; ch < 2; ++ch)
                    buffer.copyFrom (ch, 0, in.data() + pos, n);

                block.process (buffer, n);
                left.insert (left.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + n);
                right.insert (right.end(), buffer.getReadPointer (1), buffer.getReadPointer (1) + n);
            }

            return std::make_pair (left, right);
        };

        auto capture = [&] (const File& file, float trimDb = 0.0f)
        {
            ChainBlock block (id);
            block.prepare (kSampleRate, kBlockSize);
            const auto error = block.getNam().load (file);
            block.getNam().setTrimDb (trimDb);
            block.setSource (ChainBlock::Source::nam);
            block.setEnabled (true);
            run (block, makeSine (220.0, 0.1, 0.1f));   // past the on ramp
            return std::make_pair (error, run (block, input).first);
        };

        {
            ChainBlock block (id);
            block.prepare (kSampleRate, kBlockSize);
            const auto error = block.getNam().load (wavenet);
            block.setSource (ChainBlock::Source::nam);
            block.setEnabled (true);
            run (block, makeSine (220.0, 0.1, 0.1f));
            const auto out = run (block, input);

            check (error.isEmpty() && block.getNam().isLoaded(), "a .nam file loads into a pedal block", error);
            check (finite (out.first) && rms (out.first) > 1.0e-4 && maxDiff (out.first, input) > 1.0e-3f,
                   "the capture plays in the block",
                   "level " + String (dB (rms (out.first)), 1) + " dB, input " + String (dB (rms (input)), 1) + " dB");
            check (maxDiff (out.first, out.second) == 0.0f, "both sides get the capture");

            block.setEnabled (false);
            run (block, makeSine (220.0, 0.1, 0.1f));   // past the off ramp
            check (maxDiff (run (block, input).first, input) == 0.0f, "switched off, the block passes the signal untouched");
        }

        {
            const auto plain = capture (at12);
            const auto hot = capture (at18);
            const auto trimmed = capture (at12, 6.0f);
            const auto rise = dB (rms (hot.second) / rms (plain.second));
            const auto trim = dB (rms (trimmed.second) / rms (plain.second));

            check (plain.first.isEmpty() && hot.first.isEmpty() && std::abs (rise - 6.0) < 0.05,
                   "a capture recorded 6 dB hotter (output_level_dbu) plays 6 dB louder: the pedal keeps its level",
                   String (rise, 2) + " dB");
            check (std::abs (trim - 6.0) < 0.05, "the block's level knob adds its dB", String (trim, 2) + " dB");

            // The amp lanes keep normalising loudness instead
            NamSlot amp12, amp18;
            amp12.prepare (kSampleRate, kBlockSize);
            amp18.prepare (kSampleRate, kBlockSize);
            amp12.load (at12);
            amp18.load (at18);
            auto a = input, b = input;

            for (size_t pos = 0; pos < a.size(); pos += (size_t) kBlockSize)
            {
                const auto n = (int) jmin ((size_t) kBlockSize, a.size() - pos);
                amp12.process (a.data() + pos, n);
                amp18.process (b.data() + pos, n);
            }

            check (maxDiff (a, b) == 0.0f, "amp lanes ignore the output level (they normalise loudness as before)");
        }

        {
            // Preset round trip, a moved file, and presets from before NAM in pedal blocks
            ChainBlock saved (id);
            saved.getNam().load (at12);
            saved.getNam().setTrimDb (-3.5f);
            saved.setSource (ChainBlock::Source::nam);
            const auto tree = saved.toValueTree();

            ChainBlock restored (id);
            StringArray problems;
            restored.fromValueTree (tree, &problems);

            check (problems.isEmpty() && restored.getSource() == ChainBlock::Source::nam && restored.getNam().isLoaded()
                       && restored.getNam().getFile() == at12 && std::abs (restored.getNam().getTrimDb() + 3.5f) < 1.0e-4f,
                   "a preset keeps the block's capture, source and level");

            auto moved = tree.createCopy();
            moved.setProperty ("nam", folder.getChildFile ("gone.nam").getFullPathName(), nullptr);
            restored.fromValueTree (moved, &problems);
            check (! restored.getNam().isLoaded() && problems.size() == 1, "a missing capture file is reported, not hidden",
                   problems.joinIntoString ("; "));

            restored.getNam().load (at12);
            auto old = tree.createCopy();
            old.removeProperty ("nam", nullptr);
            old.removeProperty ("namTrim", nullptr);
            old.setProperty ("source", 0, nullptr);
            restored.fromValueTree (old);
            check (! restored.getNam().isLoaded() && restored.getSource() == ChainBlock::Source::builtIn
                       && restored.getNam().getTrimDb() == 0.0f,
                   "a preset saved without a capture clears it");
        }

        {
            // The newer A2 models (what TONE3000 serves now) load and play too
            const auto a2 = capture (models.getChildFile ("A2.nam"));
            check (a2.first.isEmpty() && finite (a2.second) && rms (a2.second) > 1.0e-5, "an A2 model plays in a pedal block",
                   a2.first.isNotEmpty() ? a2.first : "level " + String (dB (rms (a2.second)), 1) + " dB");
        }

        folder.deleteRecursively();
    }

    void runRecorderTests()
    {
        std::cout << "\n== Input recording ==" << std::endl;

        const auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_recordings");
        folder.deleteRecursively();   // our own temporary folder

        auto readBack = [] (const File& f)
        {
            WavAudioFormat wav;
            std::vector<float> samples;

            if (auto stream = f.createInputStream())
                if (std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (stream.release(), true)); reader != nullptr)
                {
                    samples.resize ((size_t) reader->lengthInSamples);
                    float* channels[] = { samples.data() };
                    reader->read (channels, 1, 0, (int) reader->lengthInSamples);
                }

            return samples;
        };

        {
            // The take must be what the device delivered: the input gain and the rig stay out of it
            AudioEngine e;
            e.setInputGainDb (12.0f);
            e.setOutputGainDb (0.0f);
            e.prepare (kSampleRate, kBlockSize);

            const auto input = makeGuitarLikeInput (3.0, 0.25f);
            const auto file = folder.getChildFile ("take.wav");
            auto& recorder = e.getInputRecorder();
            const auto error = recorder.start (file, kSampleRate);
            render (e, input);
            const auto take = recorder.stop();
            const auto samples = readBack (file);

            check (error.isEmpty() && take.isComplete() && samples.size() == input.size()
                       && maxDiff (samples, input) == 0.0f,
                   "a take is the exact raw input: unprocessed, no input gain, every sample",
                   String ((int64) samples.size()) + " of " + String ((int64) input.size()) + " samples, "
                       + String (take.getSeconds(), 2) + " s");
            check (std::abs (take.peak - (float) peakOf (input)) < 1.0e-6f && take.clippedSamples == 0,
                   "the take reports its real peak", String (Decibels::gainToDecibels (take.peak), 1) + " dBFS");

            render (e, input);
            check (! recorder.isRecording() && readBack (file).size() == input.size(),
                   "playing after stop adds nothing to the take");

            const auto before = file.getLastModificationTime();
            const auto refused = recorder.start (file, kSampleRate);
            check (refused.isNotEmpty() && ! recorder.isRecording() && file.getLastModificationTime() == before
                       && readBack (file).size() == input.size(),
                   "an existing file is never overwritten", refused);
        }

        {
            // Stopping the device mid-take must show, not leave a silent gap in the file
            AudioEngine e;
            e.prepare (kSampleRate, kBlockSize);
            const auto input = makeGuitarLikeInput (1.0, 0.25f);
            const auto file = folder.getChildFile ("interrupted.wav");
            auto& recorder = e.getInputRecorder();
            recorder.start (file, kSampleRate);
            render (e, input);
            e.audioDeviceStopped();
            e.prepare (kSampleRate, kBlockSize);
            render (e, input);
            const auto needed = recorder.needsStopping();
            const auto take = recorder.stop();

            check (needed && take.deviceInterrupted && ! take.isComplete() && readBack (file).size() == input.size(),
                   "a device stop ends the take and marks it incomplete");
        }

        {
            // Board recording: inputs 1 and 2 go to a stereo file in that order and straight to the outputs
            AudioEngine e;
            e.prepare (kSampleRate, kBlockSize);
            const auto file = folder.getChildFile ("board.wav");
            std::vector<float> left (kBlockSize), right (kBlockSize), outL (kBlockSize), outR (kBlockSize);
            for (int i = 0; i < kBlockSize; ++i)
            {
                left[(size_t) i] = 0.25f * std::sin (0.05f * (float) i);
                right[(size_t) i] = -0.5f * std::sin (0.11f * (float) i);
            }
            const float* ins[] { left.data(), right.data() };
            float* outs[] { outL.data(), outR.data() };
            e.getInputRecorder().start (file, kSampleRate, 2);
            e.setBoardMonitor (true);
            for (int block = 0; block < 8; ++block)
                e.processBlock (ins, 2, outs, 2, kBlockSize);
            e.setBoardMonitor (false);
            const auto take = e.getInputRecorder().stop();

            AudioBuffer<float> read;
            WavAudioFormat wav;
            if (std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true)); reader != nullptr)
            {
                read.setSize ((int) reader->numChannels, (int) reader->lengthInSamples);
                reader->read (&read, 0, (int) reader->lengthInSamples, 0, true, true);
            }
            const auto sameAs = [&] (int ch, const std::vector<float>& want)
            {
                for (int i = 0; i < kBlockSize; ++i)
                    if (std::abs (read.getSample (ch, i) - want[(size_t) i]) > 1.0e-6f)
                        return false;
                return true;
            };
            check (take.isComplete() && read.getNumChannels() == 2 && read.getNumSamples() == 8 * kBlockSize
                       && sameAs (0, left) && sameAs (1, right),
                   "board recording writes inputs 1 and 2 to a stereo file, left and right in order");
            check (outL == left && outR == right, "board recording plays the board straight out, unchanged");
        }

        {
            // ...and from any pair of inputs, such as fixed-gain line inputs 5 and 6
            AudioEngine e;
            e.prepare (kSampleRate, kBlockSize);
            std::vector<float> silent (kBlockSize, 0.0f), left (kBlockSize, 0.3f), right (kBlockSize, -0.2f), outL (kBlockSize), outR (kBlockSize);
            const float* ins[] { silent.data(), silent.data(), silent.data(), silent.data(), left.data(), right.data() };
            float* outs[] { outL.data(), outR.data() };
            e.setBoardInputs (4);
            e.setBoardMonitor (true);
            e.processBlock (ins, 6, outs, 2, kBlockSize);
            e.setBoardMonitor (false);
            check (outL == left && outR == right, "board recording takes the chosen input pair (5 and 6 here)");
        }

        {
            InputRecorder recorder (1024);
            const auto file = folder.getChildFile ("dropped.wav");
            std::vector<float> tooMuch (5000, 0.5f);
            recorder.start (file, kSampleRate);
            recorder.push (tooMuch.data(), (int) tooMuch.size());
            recorder.push (tooMuch.data(), 64);
            const auto take = recorder.stop();

            check (take.droppedSamples == 5000 && take.samples == 64 && ! take.isComplete(),
                   "samples the disk thread could not take are reported, not hidden",
                   String (take.droppedSamples) + " lost");
        }

        {
            InputRecorder recorder;
            const auto file = folder.getChildFile ("full_scale.wav");
            std::vector<float> loud (256, 1.0f);
            recorder.start (file, kSampleRate);
            recorder.push (loud.data(), (int) loud.size());
            const auto take = recorder.stop();
            check (take.clippedSamples == 256, "a clipped input is reported", String (take.clippedSamples) + " samples");
        }

        {
            InputRecorder recorder;
            const auto file = folder.getChildFile ("empty.wav");
            recorder.start (file, kSampleRate);
            const auto take = recorder.stop();
            check (take.samples == 0 && ! take.isComplete() && ! file.exists(), "a take with no samples leaves no file");
        }

        {
            // The log must say what was on when, whichever way it was switched
            Rig rig (folder.getChildFile ("presets"));
            rig.getEngine().prepare (kSampleRate, kBlockSize);

            const auto id = blockIdFromIndex (0);
            const auto& info = getBlockInfo (id);
            auto& block = rig.getEngine().getBlock (id);
            auto& parameters = block.getParameters();
            auto knob = 0;

            while (parameters.spec (knob).isChoice())
                ++knob;

            const auto knobItem = info.name + " / " + parameters.spec (knob).name;
            const auto first = parameters.spec (knob).minValue;
            const auto range = parameters.spec (knob).maxValue - first;
            const auto wasOn = block.isEnabled();
            const auto wav = folder.getChildFile ("logged.wav");

            TakeLog log (rig);
            log.start ("test device");
            log.update (0.5);

            block.setEnabled (! wasOn);
            log.update (1.25);

            // One turn of a knob is one line, stamped when it stopped
            parameters.set (knob, first + range * 0.2f);
            log.update (2.0);
            parameters.set (knob, first + range * 0.4f);
            log.update (2.1);
            parameters.set (knob, first + range * 0.6f);
            log.update (2.2);
            log.update (2.3);
            log.update (2.6);

            rig.selectScene (1);
            log.update (3.0);

            // Still turning when the take ends
            parameters.set (knob, first + range * 0.8f);
            const auto wrote = log.finish (wav, 3.5);

            StringArray lines;
            wav.withFileExtension ("txt").readLines (lines);
            lines.removeEmptyStrings();

            auto find = [&] (const String& start)
            {
                int count = 0;

                for (const auto& line : lines)
                    if (line.startsWith (start))
                        ++count;

                return count;
            };

            const auto onOff = wasOn ? "OFF" : "ON";
            const auto settled = (String (first + range * 0.6f, 2) + " " + parameters.spec (knob).unit).trimEnd();
            const auto last = (String (first + range * 0.8f, 2) + " " + parameters.spec (knob).unit).trimEnd();

            check (wrote && find ("0.000\tPreset\t") == 1 && find ("0.000\t" + info.name + "\t") == 1,
                   "the take log opens with the state at the start of the take",
                   String (lines.size()) + " lines");
            check (find ("1.250\t" + info.name + "\t" + onOff) == 1, "a pedal switched during a take is logged with its time");
            check (find ("2.200\t" + knobItem + "\t" + settled) == 1
                       && find ("2.000\t" + knobItem) == 0 && find ("2.100\t" + knobItem) == 0,
                   "one turn of a knob is one line");
            check (find ("3.000\tScene\tB") == 1, "a scene change is logged");
            check (find ("3.500\t" + knobItem + "\t" + last) == 1, "a knob still moving at the end is logged");

            auto ordered = true;

            for (int i = 1; i < lines.size(); ++i)
                if (! lines[i].startsWith ("#") && ! lines[i - 1].startsWith ("#"))
                    ordered = ordered && lines[i - 1].getDoubleValue() <= lines[i].getDoubleValue();

            check (ordered, "the take log is in time order");

            const auto firstLog = wav.withFileExtension ("txt").loadFileAsString();
            log.start ("second take");
            check (log.finish (wav, 1.0) && wav.withFileExtension ("txt").loadFileAsString() == firstLog
                       && folder.getNumberOfChildFiles (File::findFiles, "logged*.txt") == 2,
                   "a take log never overwrites an existing file");
        }

        folder.deleteRecursively();
    }

    void runPerformanceLayoutTests()
    {
        std::cout << "\n== Preset performance modes ==" << std::endl;
        using T = Command::Type;
        using Mode = PerformanceLayout::Mode;
        const TemporaryFile directory;
        const ScopeGuard removeFixture { [&directory] { directory.getFile().deleteRecursively(); } };
        Rig rig (directory.getFile());
        const auto& layout = rig.getPerformanceLayout();
        check (layout.getMode() == Mode::scene && layout.getSlots().size() == 8
                   && layout.getAssignedScenes().count() == 8 && layout.getSlots().back() == Command { T::selectScene, 7 },
               "default scene mode assigns all eight scenes A-H");
        auto fiveScenes = layout;
        for (int index = 5; index < defaultSceneCount; ++index)
            fiveScenes.assign (index, {});
        const auto assignedScenes = fiveScenes.getAssignedScenes();
        check (assignedScenes.count() == 5 && assignedScenes[4] && ! assignedScenes[5],
               "only assigned scenes appear in the editor's scene list");
        fiveScenes.setMode (Mode::hybrid);
        fiveScenes.assign (0, { T::selectScene, 15 });
        fiveScenes.setMode (Mode::stomp);
        check (fiveScenes.getAssignedScenes().count() == 6 && fiveScenes.getAssignedScenes()[15],
               "the editor can reach scenes assigned in any performance mode");
        auto fullRow = layout;
        for (int i = builtInSceneCount; i < defaultSceneCount; ++i)
            fullRow.assign (i, { T::selectScene, i });
        auto oldRow = fullRow.toValueTree();
        check (PerformanceLayout::fromValueTree (oldRow).getAssignedScenes().count() == 8,
               "explicit assignments to all eight scenes survive when saved and recalled");
        oldRow.removeProperty ("version", nullptr);
        std::bitset<numScenes> savedScenes { (1u << builtInSceneCount) - 1u };
        savedScenes.set (6);
        const auto migrated = PerformanceLayout::fromValueTree (oldRow, savedScenes).getAssignedScenes();
        check (migrated.count() == 5 && migrated[6] && ! migrated[7],
               "the old default layout hides empty scenes but keeps a configured extra scene");
        auto stockFactory = layout;
        for (int i = builtInSceneCount; i < defaultSceneCount; ++i)
            stockFactory.assign (i, {});
        auto stockFactoryTree = stockFactory.toValueTree();
        check (PerformanceLayout::fromValueTree (stockFactoryTree, layout.getAssignedScenes(), true).getAssignedScenes().count() == 4,
               "an intentional blank in a newly saved Factory Default is kept");
        stockFactoryTree.setProperty ("version", 1, nullptr);
        check (PerformanceLayout::fromValueTree (stockFactoryTree, layout.getAssignedScenes(), true).getAssignedScenes().count() == 8,
               "the old stock Factory Default enables its existing scenes E-H");
        rig.assignPerformanceSlot (0, { T::toggleBlock, (int) BlockId::delay });
        rig.assignPerformanceSlot (7, { T::selectScene, 7 });
        rig.setStageViewActive (true);
        rig.execute ({ T::selectPreset, 7 });
        check (layout.getSlots()[0] == Command { T::selectScene, 0 } && rig.getCurrentScene() == 7,
               "scene-only slots reject stomps and numbered stage controls select scenes");

        rig.setPerformanceMode (Mode::stomp);
        const Command gate { T::toggleBlock, (int) BlockId::gate };
        const auto gateWasOn = rig.isPerformanceActionOn (gate);
        rig.performSlot (0);
        check (layout.getSlots().size() == 8 && rig.getCurrentScene() == 7 && rig.isPerformanceActionOn (gate) != gateWasOn,
               "stomp mode has eight pads and changes bypass within the current scene");
        rig.setPerformanceSlotCount (10);
        rig.assignPerformanceSlot (9, { T::toggleAmpChannel, 1 });

        rig.setPerformanceMode (Mode::hybrid);
        check (layout.getSlots().size() == 8 && layout.getSlots()[3].type == T::selectScene
                   && layout.getSlots()[4].type == T::toggleBlock,
               "hybrid starts with four scenes and four stomps");
        rig.setPerformanceSlotCount (16);
        rig.assignPerformanceSlot (15, { T::selectScene, 13 });
        const auto selectedForEditing = rig.selectPerformanceScene (15);
        const auto driveWasOn = rig.getEngine().getBlock (BlockId::kst).isEnabled();
        check (selectedForEditing && ! rig.selectPerformanceScene (4) && ! rig.selectPerformanceScene (16)
                   && rig.getCurrentScene() == 13 && rig.getEngine().getBlock (BlockId::kst).isEnabled() == driveWasOn,
               "scene editing selects the scene assigned to that card and does not execute a stomp");
        rig.assignPerformanceSlot (15, { T::selectScene, 15 });
        rig.performSlot (15);
        check (rig.getCurrentScene() == 15 && rig.isModified() && rig.savePresetAs ("Hybrid") == 0,
               "an added pad reaches scene P and its layout saves with the preset");

        auto legacy = rig.capturePreset();
        legacy.removeChild (legacy.getChildWithName ("Performance"), nullptr);
        auto oldScenes = legacy.getChildWithName ("Scenes");
        while (oldScenes.getNumChildren() > 4)
            oldScenes.removeChild (4, nullptr);
        legacy.setProperty ("scene", 0, nullptr);
        legacy.setProperty ("name", "Legacy", nullptr);
        rig.applyPreset (legacy);
        const auto loadedLegacy = pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 2000);
        check (loadedLegacy && layout.getMode() == Mode::scene && layout.getSlots().size() == 8
                   && layout.getAssignedScenes().count() == 4 && rig.getScene (0).name == "Clean",
               "legacy presets keep their configured scenes and gain the default layout with no placeholders assigned");
        rig.selectPreset (0);
        const auto loadedCustom = pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 2000);
        check (loadedCustom && layout.getMode() == Mode::hybrid && layout.getSlots().size() == 16
                   && layout.getSlots()[15] == Command { T::selectScene, 15 },
               "recall restores the mode and assignments from that preset");
        rig.setPerformanceMode (Mode::stomp);
        check (layout.getSlots().size() == 10 && layout.getSlots()[9] == Command { T::toggleAmpChannel, 1 },
               "each preset stores its three layouts independently");

        auto levels = rig.capturePreset();
        levels.setProperty ("level", 1.2f, nullptr);
        levels.setProperty ("scene", 0, nullptr);
        levels.getChildWithName ("Scenes").getChild (0).setProperty ("level", 3.0f, nullptr);
        rig.applyPreset (levels);
        const auto loadedLevels = pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 2000);
        check (loadedLevels && rig.getPresetLevelDb() == 3.0f, "a scene can recall its own output level");
        rig.setPresetLevelDb (-0.5f);
        const auto editedLevels = rig.capturePreset();
        check ((float) editedLevels.getProperty ("level") == 1.2f
                   && (float) editedLevels.getChildWithName ("Scenes").getChild (0).getProperty ("level") == -0.5f,
               "level edits in an overridden scene save independently from the preset level");
        rig.selectScene (1);
        const auto restoredLevel = rig.getPresetLevelDb();
        rig.selectScene (0);
        check (restoredLevel == 1.2f && rig.getPresetLevelDb() == -0.5f,
               "switching scenes restores the preset level and the edited scene level as appropriate");
    }

    void runPresetRecoveryTests()
    {
        std::cout << "\n== Preset recovery ==" << std::endl;
        const TemporaryFile directory;
        const ScopeGuard removeFixture { [&directory] { directory.getFile().deleteRecursively(); } };
        const auto ready = [] (Rig& rig) { return pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 2000); };
        Rig rig (directory.getFile());
        rig.setTempo (139.0f);
        const auto songA = rig.savePresetAs ("Song A");
        const auto factory = rig.savePresetAs ("Factory Default");
        const auto songAFile = rig.getPresets().getFileName (songA);
        rig.selectPreset (songA);
        check (songA >= 0 && factory >= 0 && ready (rig), "the saved presets load before editing");

        rig.setTempo (147.0f);
        rig.selectScene (2);
        rig.moveUnit (AudioEngine::numUnits - 1, 8);
        const auto draftOrder = rig.getChainOrder();
        rig.selectPreset (factory);
        const auto draft = rig.getPresets().getRecoveryPoints (songA);
        const auto saved = rig.getPresets().load (songA);
        check (draft.size() == 1 && saved && (float) saved->getProperty ("tempo") == 139.0f
                   && ! rig.getPresets().hasRecoveryPoints (factory),
               "switching away writes a recovery copy before replacing the live rig, leaving the saved preset intact");
        check (ready (rig) && rig.getCurrentPresetIndex() == factory, "a successful recovery write allows the preset switch");

        Rig restarted (directory.getFile());
        restarted.restoreSession (rig.captureSession());
        check (ready (restarted) && restarted.getCurrentPresetIndex() == factory
                   && ! restarted.restorePresetRecovery (songAFile, draft.getFirst()),
               "a session autosave and restart keep the recovery copy scoped to the correct preset");
        restarted.selectPreset (songA);
        check (ready (restarted) && restarted.getTempo() == 139.0f && ! restarted.isModified(),
               "regular recall uses the saved preset");
        restarted.setTempo (151.0f);
        check (restarted.restorePresetRecovery (songAFile, draft.getFirst()) && ready (restarted)
                   && restarted.getTempo() == 147.0f && restarted.getCurrentScene() == 2
                   && restarted.getChainOrder() == draftOrder && restarted.isModified()
                   && restarted.getPresets().getRecoveryPoints (songA).size() == 2,
               "restoring a copy recovers tempo, scene and chain while first preserving newer edits");

        restarted.selectPreset (factory);
        check (ready (restarted), "the restored edits can be backed up again");
        const auto recoveryBlocker = directory.getFile().getChildFile ("Recovery")
                                          .getChildFile (restarted.getPresets().getFileName (factory));
        const auto blocked = recoveryBlocker.replaceWithText ("not a directory");
        restarted.setTempo (161.0f);
        restarted.selectPreset (songA);
        check (blocked && ! restarted.isSwitchingPreset() && restarted.getCurrentPresetIndex() == factory
                   && restarted.getTempo() == 161.0f && restarted.isModified(),
               "if recovery storage cannot be written, the preset and unsaved edits stay active");
    }

    void runSetlistTests()
    {
        std::cout << "\n== Setlists and stage view ==" << std::endl;
        using T = Command::Type;

        const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_setlists");
        presetDir.deleteRecursively();   // our own temporary folder
        auto settle = [] { MessageManager::getInstance()->runDispatchLoopUntil (150); };

        {
            const auto directory = presetDir.getChildFile ("Banks");
            Rig banks (directory);
            banks.getEngine().prepare (kSampleRate, kBlockSize);
            for (int i = 1; i <= 10; ++i)
                banks.savePresetAs ("Preset " + String (i));
            banks.selectPreset (0);
            settle();
            banks.execute (Command::fromId ("bankUp"));
            check (banks.getGroupIndex() == 1 && banks.getSlotCount() == 2 && banks.getSlotName (0) == "Preset 9"
                       && banks.getPresetName() == "Preset 1" && banks.getCurrentSlot() == -1 && ! banks.isSwitchingPreset(),
                   "bank up previews the second group and leaves the first preset playing");
            const auto browsing = banks.captureSession();
            banks.execute ({ T::selectPreset, 3 });
            check (banks.getPresetName() == "Preset 1", "the partial bank ignores unassigned buttons");
            banks.execute ({ T::selectPreset, 0 });
            settle();
            check (banks.getCurrentPresetIndex() == 8 && banks.getCurrentSlot() == 0 && banks.getPresetName() == "Preset 9",
                   "preset button 1 selects preset 9 in bank 2");
            banks.execute ({ T::midiProgram, 1 });
            settle();
            check (banks.getGroupIndex() == 0 && banks.getCurrentSlot() == 1 && banks.getPresetName() == "Preset 2",
                   "unbound MIDI PC uses the global preset number in bank mode");
            banks.movePresetInBankOrder (1, 9);
            check (banks.getCurrentPresetIndex() == 9 && banks.getPresetName() == "Preset 2",
                   "reordering the library preserves the sounding preset by filename");
            Rig restored (directory);
            restored.restoreSession (browsing);
            settle();
            check (restored.getGroupIndex() == 1 && restored.getSlotName (1) == "Preset 2"
                       && restored.getPresetName() == "Preset 1" && restored.getCurrentSlot() == -1,
                   "reopening restores bank order and the bank being browsed independently of the sounding preset");
            String opened;
            const auto openEditor = [&] { opened = restored.getPresetName(); };
            restored.recallSlotWhenReady (3, openEditor);
            check (opened.isEmpty() && ! restored.isSwitchingPreset(), "an empty preset card cannot open the editor");
            restored.recallSlotWhenReady (0, openEditor);
            const auto waiting = opened.isEmpty() && restored.isSwitchingPreset();
            settle();
            check (waiting && opened == "Preset 10" && ! restored.isSwitchingPreset(),
                   "editing a different card opens the editor after its saved preset has loaded");
            restored.markModified();
            opened.clear();
            restored.recallSlotWhenReady (0, openEditor);
            check (opened == "Preset 10" && restored.isModified() && ! restored.isSwitchingPreset(),
                   "editing the active preset keeps its unsaved effects");

            Rig starting (directory);
            starting.restoreSession (browsing);
            String performed;
            SetlistPresetView bankView (starting, [] (const Command&) { return String(); }, {}, [&]
            {
                performed = starting.getPresetName();
                starting.setStageViewActive (true);
            });
            bankView.setSize (1280, 820);
            bankView.setVisible (true);
            bankView.refresh();
            const auto restoring = starting.isSwitchingPreset();
            if (auto* card = dynamic_cast<Button*> (findDescendant (bankView, "song-preset-1")); card != nullptr && card->onClick)
                card->onClick();
            check (restoring && pumpUntil ([&] { return starting.isStageViewActive(); }, 2000)
                       && performed == "Preset 2" && starting.getCurrentSlot() == 1 && ! starting.isSwitchingPreset(),
                   "clicking a bank card during session restore opens that preset's performance view after loading");

            int readyCalls = 0;
            starting.recallSlotWhenReady (0, [&] { readyCalls += 10; });
            starting.recallSlotWhenReady (0, [&] { ++readyCalls; });
            check (pumpUntil ([&] { return ! starting.isSwitchingPreset(); }, 2000)
                       && starting.getPresetName() == "Preset 10" && readyCalls == 1,
                   "repeated clicks while a preset loads keep only the latest navigation request");
        }

        {
            Rig rig (presetDir);
            rig.getEngine().prepare (kSampleRate, kBlockSize);

            for (const auto* name : { "Intro", "Verse", "Solo", "Outro" })
            {
                rig.savePresetAs (name);
                settle();
            }

            check (rig.getSlotCount() == 4 && rig.getActiveSetlist().isEmpty(), "without a setlist the bank order is used (4 presets)");

            check (rig.createSetlist ("Gig") && rig.getActiveSetlist() == "Gig" && rig.getSlotCount() == 0
                     && ! rig.createSetlist ("Gig"),
                   "create setlist \"Gig\" (empty, active); a second one with the same name is refused");
            check (rig.createSong ("Opening") && rig.getGroupNames() == StringArray { "Opening" },
                   "creating a song makes it reusable and assigns it to the active setlist");

            rig.addPresetToSong (3);   // Outro
            rig.addPresetToSong (0);   // Intro
            rig.addPresetToSong (2);   // Solo
            rig.addPresetToSong (0);   // Intro again (encore)

            rig.execute ({ T::selectPreset, 0 });
            settle();
            const auto first = rig.getPresetName();
            rig.execute ({ T::nextPreset, 0 });
            settle();
            const auto second = rig.getPresetName();
            rig.execute ({ T::selectPreset, 3 });
            settle();
            const auto fourth = rig.getPresetName();
            const auto fourthSlot = rig.getCurrentSlot();
            rig.execute ({ T::nextPreset, 0 });
            settle();
            const auto wrapped = rig.getCurrentSlot();

            check (first == "Outro" && second == "Intro" && fourth == "Intro" && fourthSlot == 3 && wrapped == 0,
                   "keys / PC / next walk the setlist order, a preset listed twice keeps its own position, next wraps",
                   first + ", " + second + ", " + fourth + " @" + String (fourthSlot + 1));

            {
                rig.getSetlists().save ("Second", { "Verse.egpreset" });
                rig.setActiveSetlist ("Second");
                rig.setActiveSetlist ("Gig");
                rig.addSongToSetlist ("Second");
                check (rig.getSetlists().loadSongs ("Second") == std::optional<StringArray> { StringArray { "Second" } },
                       "a legacy setlist is migrated into a reusable song");
                String openedPreset;
                SetlistPresetView view (rig, [] (const Command&) { return String(); },
                                        [&] { openedPreset = rig.getPresetName(); });
                view.setSize (1280, 820);
                view.setVisible (true);
                view.refresh();
                const auto findTile = [&view] (int slot)
                {
                    return dynamic_cast<Button*> (findDescendant (view, "song-preset-" + String (slot)));
                };
                auto* firstTile = findTile (0);
                auto* fourthTile = findTile (3);
                auto* fifthTile = findTile (4);
                auto* eighthTile = findTile (7);
                check (firstTile != nullptr && fourthTile != nullptr && fifthTile != nullptr && eighthTile != nullptr
                           && fourthTile->getWidth() >= 200 && fourthTile->getHeight() >= 135
                           && firstTile->getY() == fourthTile->getY() && fifthTile->getY() > fourthTile->getY()
                           && fifthTile->getY() == eighthTile->getY() && firstTile->getX() == fifthTile->getX()
                           && fourthTile->getX() == eighthTile->getX() && findTile (8) == nullptr,
                       "setlist mode shows eight stage-sized slots in two rows of four");
                check (fifthTile != nullptr && ! fifthTile->isEnabled() && eighthTile != nullptr && ! eighthTile->isEnabled(),
                       "unassigned slots are visible and disabled");
                if (fourthTile != nullptr)
                {
                    fourthTile->triggerClick();
                    settle();
                    view.refresh();
                }
                check (rig.getCurrentSlot() == 3 && rig.getPresetName() == "Intro" && fourthTile != nullptr && fourthTile->getToggleState(),
                       "clicking a large button recalls its exact setlist slot and highlights it");
                rig.execute ({ T::selectPreset, 0 });
                settle();
                view.refresh();
                check (fourthTile != nullptr && ! fourthTile->getToggleState(), "external preset changes move the highlight");

                if (auto* song = dynamic_cast<Button*> (findDescendant (view, "song-bank-1")))
                {
                    song->triggerClick();
                    settle();
                }
                check (rig.getActiveSetlist() == "Gig" && rig.getActiveSong() == "Second" && rig.getPresetName() == "Outro"
                           && findTile (0) != nullptr && findTile (0)->isEnabled()
                           && findTile (1) != nullptr && ! findTile (1)->isEnabled() && findTile (7) != nullptr,
                       "selecting a shorter song updates assignments and keeps the eight-slot grid");

                rig.getSetlists().save ("Long", { "Verse.egpreset", "Outro.egpreset", "Verse.egpreset",
                                                 "Outro.egpreset", "Verse.egpreset", "Outro.egpreset",
                                                 "Verse.egpreset", "Missing.egpreset", "Outro.egpreset" });
                rig.setActiveSetlist ("Long");
                view.refresh();
                auto* ninthTile = findTile (8);
                check (findTile (7) != nullptr && ! findTile (7)->isEnabled() && ninthTile != nullptr && ninthTile->isEnabled(),
                       "existing songs retain access to presets beyond eight and missing files stay disabled");
                rig.execute ({ T::selectPreset, 8 });
                settle();
                view.refresh();
                check (ninthTile != nullptr && ninthTile->getToggleState()
                           && view.getLocalBounds().contains (view.getLocalArea (ninthTile, ninthTile->getLocalBounds())),
                       "the grid scrolls to a selected preset beyond the first eight");
                if (auto* edit = dynamic_cast<Button*> (findDescendant (view, "edit-preset-0")))
                {
                    edit->triggerClick();
                    settle();
                }
                check (openedPreset == "Verse" && rig.getCurrentSlot() == 0,
                       "pressing a native card's edit button recalls that slot and opens the pedalboard",
                       "editor: " + openedPreset + ", preset: " + rig.getPresetName());
                rig.selectSlot (8);
                settle();
                rig.setActiveSetlist ("Gig");
            }

            rig.movePresetInSong (0, 2);
            rig.removePresetFromSong (3);
            check (rig.getSlotCount() == 3 && rig.getSlotName (2) == "Outro"
                     && rig.getSetlists().loadSongs ("Gig") == std::optional<StringArray> { StringArray { "Opening", "Second" } },
                   "move / remove edit the song while the setlist keeps its song references");

            check (rig.createSetlist ("Encore"), "create a second performance setlist");
            rig.addSongToSetlist ("Second");
            rig.addSongToSetlist ("Opening");
            rig.execute ({ T::bankUp });
            check (rig.getActiveSong() == "Opening" && rig.getSlotName (2) == "Outro"
                       && rig.getPresetName() == "Outro" && ! rig.isSwitchingPreset(),
                   "bank up browses the next song and a reused song has the same edited presets");
            rig.moveSongInSetlist (1, 0);
            check (rig.getActiveSong() == "Opening" && rig.getGroupIndex() == 0
                       && rig.getSetlists().loadSongs ("Encore") == std::optional<StringArray> { StringArray { "Opening", "Second" } },
                   "reordering a setlist keeps the selected song and persists the new order");
            rig.execute ({ T::midiProgram, 3, 1 });
            check (rig.getActiveSong() == "Opening", "a missing MIDI song slot leaves the selected song alone");
            rig.execute ({ T::midiProgram, 0, 1 });
            settle();
            check (rig.getActiveSong() == "Second" && rig.getPresetName() == "Verse",
                   "MIDI Bank Select addresses a song and PC addresses its preset slot");
            rig.selectAllSongs();
            check (rig.isAllSongs() && rig.getGroupNames().contains ("Opening"), "All songs exposes the reusable song library");
            rig.setActiveSetlist ("Gig");

            // A deleted preset shows as missing and is skipped with a message.
            rig.selectPreset (rig.getPresets().indexOfFileName ("Solo.egpreset"));
            settle();
            rig.deleteCurrentPreset();
            check (rig.getSlotName (1).startsWith ("(missing)") && rig.getSlotCount() == 3,
                   "a preset deleted from the bank shows as (missing) in the setlist", rig.getSlotName (1));

            rig.selectSlot (0);
            settle();
            check (rig.isSlotAvailable (0) && ! rig.isSlotAvailable (1) && rig.isSlotAvailable (2),
                   "the preset selector can disable missing setlist slots");
            rig.execute ({ T::nextPreset, 0 });
            settle();
            check (rig.getCurrentSlot() == 2 && rig.getPresetName() == "Outro", "next skips a missing setlist slot");

            const auto session = rig.captureSession();
            rig.setActiveSetlist ({});
            check (rig.getSlotCount() == 3 && rig.getActiveSetlist().isEmpty(), "back to bank order (3 presets left)");

            Rig restarted (presetDir);
            restarted.restoreSession (session);
            settle();
            check (restarted.getActiveSetlist() == "Gig" && restarted.getSlotCount() == 3,
                   "the active setlist survives a restart");

            check (restarted.deleteActiveSetlist() && restarted.getActiveSetlist().isEmpty()
                     && ! restarted.getSetlists().exists ("Gig"),
                   "delete setlist moves the file to the Recycle Bin and returns to bank order");

            restarted.execute ({ T::toggleStageView, 0 });
            const auto on = restarted.isStageViewActive();
            restarted.execute ({ T::toggleStageView, 0 });
            check (on && ! restarted.isStageViewActive() && Command::fromId ("toggleStageView") == Command { T::toggleStageView, 0 }
                     && ! KeyBindings().getKey ({ T::toggleStageView, 0 }).isValid(),
                   "stage view command toggles (no key by default since the one-screen window)");
        }

        presetDir.deleteRecursively();
    }

    //==============================================================================
    void runPluginSlotTests (const Array<PluginDescription>& plugins)
    {
        for (const auto& d : plugins)
        {
            std::cout << "\n== Plug-in slot with " << d.name << " ==" << std::endl;
            const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_slot");
            presetDir.deleteRecursively();   // our own temporary folder
            Rig rig (presetDir);
            auto& amp = rig.getAmpController();
            auto& slot = rig.getEngine().getAmp().getSlot (0);
            amp.load (d);

            if (! pumpUntil ([&] { return amp.isLoaded() && ! amp.isBusy(); }, 15000)
                || amp.getPlugin()->getParameters().isEmpty())
            {
                check (false, d.name + ": loaded with a parameter for the slot tests");
                continue;
            }

            MessageManager::getInstance()->runDispatchLoopUntil (1500);   // let the plug-in finish initialising

            auto* parameter = amp.getPlugin()->getParameters()[0];
            parameter->setValueNotifyingHost (0.2f);
            const auto first = amp.getStateForSaving();
            parameter->setValueNotifyingHost (0.8f);
            const auto second = amp.getStateForSaving();

            // Control: does a parameter show the state at all? some plug-ins' are unassigned macros, not in it.
            amp.applyState (first);
            pumpUntil ([&] { return ! amp.isBusy(); }, 15000);
            const auto stateVisible = std::abs (parameter->getValue() - 0.2f) < 0.01f;

            //== A preset selected while the first restore still runs must not leave the amp silent
            amp.load (d, first);
            const auto holding = pumpUntil ([&] { return amp.isLoaded() && slot.isOutputHeld() && ! amp.getPluginName().endsWith ("(loading)"); }, 15000);
            amp.applyState (second);
            const auto finished = pumpUntil ([&] { return ! amp.isBusy(); }, 15000);
            parameter = amp.getPlugin()->getParameters()[0];

            check (holding && finished && ! slot.isOutputHeld(),
                   d.name + ": a state applied during the first restore does not leave the slot silent");

            if (stateVisible)
                check (std::abs (parameter->getValue() - 0.8f) < 0.01f, d.name + ": and that later state is the one that wins",
                       "value " + String (parameter->getValue(), 3));
            else
                info ("UNVERIFIED: which state won cannot be read from " + d.name + "'s parameters: listening test needed.");

            //== A failed load leaves the slot as it was: same plug-in, same identity
            auto missing = d;
            missing.name = "Missing Plug-in";
            missing.fileOrIdentifier = presetDir.getChildFile ("missing.vst3").getFullPathName();
            missing.uniqueId = d.uniqueId + 1;
            missing.deprecatedUid = d.deprecatedUid + 1;

            auto* before = amp.getPlugin();
            amp.load (missing);
            pumpUntil ([&] { return ! amp.isBusy(); }, 15000);
            const auto after = amp.toValueTree();
            PluginDescription saved;
            const auto savedOk = after.isValid() && after.getNumChildren() > 0 && saved.loadFromXml (*after.getChild (0).createXml());

            check (amp.getPlugin() == before && ! amp.hasSamePlugin (missing) && amp.hasSamePlugin (d)
                     && savedOk && saved.isDuplicateOf (d) && after.getProperty ("state").toString().isNotEmpty(),
                   d.name + ": after a failed load the slot still reports and saves the plug-in that is running");

            amp.unload();
            presetDir.deleteRecursively();
            break;   // one plug-in is enough
        }
    }

    void runPluginKnobTests (const Array<PluginDescription>& plugins)
    {
        std::cout << "\n== VST3 card knobs ==" << std::endl;

        {
            ChainBlock block (BlockId::delay);
            auto ok = true;

            for (int i = 0; i < ChainBlock::maxPluginKnobs; ++i)
                ok &= block.addPluginKnob ({ i % ChainBlock::maxPlugins, "p" + String (i), "P" + String (i) });

            const auto refusedSeventh = ! block.addPluginKnob ({ 0, "extra", "Extra" });
            const auto refusedDuplicate = [&] { block.removePluginKnob (5); return ! block.addPluginKnob ({ 0, "p0", "again" }); }();

            ChainBlock restored (BlockId::delay);
            restored.addPluginKnob ({ 0, "old", "Old" });
            restored.fromValueTree (block.toValueTree());

            ChainBlock none (BlockId::delay);
            none.addPluginKnob ({ 0, "old", "Old" });
            none.fromValueTree (ChainBlock (BlockId::delay).toValueTree());

            check (ok && refusedSeventh && refusedDuplicate && restored.getPluginKnobs() == block.getPluginKnobs()
                     && none.getPluginKnobs().empty(),
                   "card knobs: max 6, no duplicates, saved with the block (a preset without knobs clears them)");
        }

        for (const auto& d : plugins)
        {
            const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_knobs");
            presetDir.deleteRecursively();   // our own temporary folder
            Rig rig (presetDir);
            auto& controller = rig.getBlockController (BlockId::delay, 1);
            controller.load (d);

            if (! pumpUntil ([&] { return controller.isLoaded() && ! controller.isBusy(); }, 15000)
                || controller.getPlugin()->getParameters().isEmpty())
                continue;

            auto* p = controller.getPlugin()->getParameters()[0];
            const auto key = PluginParameters::knobKey (1, PluginParameters::idOf (*p));
            const auto set = rig.setParameterNormalised ("delay", key, 0.25f);
            const auto value = p->getValue();
            const auto wrong = rig.setParameterNormalised ("delay", PluginParameters::knobKey (1, "no-such-id"), 0.5f);

            check (set && std::abs (value - 0.25f) < 0.01f && ! wrong && rig.isModified(),
                   d.name + ": a MIDI CC reaches a hosted parameter through its card knob (" + p->getName (30) + ")",
                   "value " + String (value, 3) + " = " + p->getCurrentValueAsText());

            controller.unload();
            presetDir.deleteRecursively();
            break;   // one plug-in is enough
        }
    }

    //==============================================================================
    void runSplitTests()
    {
        std::cout << "\n== Parallel split ==" << std::endl;
        const auto input = makeGuitarLikeInput (1.0, 0.25f);

        auto fuzzEngine = [] (AudioEngine& e)
        {
            e.setOutputGainDb (0.0f);
            e.getBlock (BlockId::klt).setEnabled (true);
            setParam (e.getBlock (BlockId::klt), "mode", 1.0f);
            e.prepare (kSampleRate, kBlockSize);
        };

        AudioEngine plain;
        fuzzEngine (plain);
        const auto fuzz = render (plain, input);
        const auto order = plain.getChainOrder();
        const auto kltPos = (int) (std::find (order.begin(), order.end(), (int) BlockId::klt) - order.begin());

        auto splitAroundKlt = [&] (bool kltInLaneB)
        {
            AudioEngine::SplitLayout s;
            s.enabled = true;
            s.start = kltPos;
            s.end = kltPos + 1;
            s.laneB = kltInLaneB ? 1u << (int) BlockId::klt : 0u;
            return s;
        };

        auto expect = [&] (float dryGain, float fuzzGain, int channel)
        {
            std::vector<float> y (fuzz.left.size());
            const auto& f = channel == 0 ? fuzz.left : fuzz.right;
            for (size_t i = 0; i < y.size(); ++i)
                y[i] = dryGain * input[i] + fuzzGain * f[i];
            return y;
        };

        {
            AudioEngine e;
            fuzzEngine (e);
            e.setSplit (splitAroundKlt (false));
            e.prepare (kSampleRate, kBlockSize);
            allocationCount.store (0);
            const auto r = render (e, input, 2, 0, kBlockSize, {}, true);
            check (maxDiff (r.left, expect (1.0f, 1.0f, 0)) < 1.0e-4f && maxDiff (r.right, expect (1.0f, 1.0f, 1)) < 1.0e-4f,
                   "split around the fuzz, lane B empty: output = fuzz + dry (parallel dry path)",
                   "max diff " + String (maxDiff (r.left, expect (1.0f, 1.0f, 0)), 6));
            check (allocationCount.load() == 0, "parallel split: no heap allocation in the audio callback");
        }

        {
            AudioEngine e;
            fuzzEngine (e);
            e.setSplit (splitAroundKlt (true));
            e.getSplitParameters().set (AudioEngine::laneBLevel, -6.0206f);
            e.getSplitParameters().set (AudioEngine::laneAPan, -100.0f);
            e.prepare (kSampleRate, kBlockSize);
            const auto r = render (e, input);
            check (maxDiff (r.left, expect (1.0f, 0.5f, 0)) < 1.0e-4f && maxDiff (r.right, expect (0.0f, 0.5f, 1)) < 1.0e-4f,
                   "fuzz in lane B at -6 dB, lane A (dry) balanced hard left: L = dry + fuzz/2, R = fuzz/2");
        }

        {
            AudioEngine e;
            fuzzEngine (e);
            const auto before = e.getChainOrder();
            AudioEngine::SplitLayout bad;
            bad.enabled = true;
            bad.start = 5;
            bad.end = 5;
            e.setSplit (bad);
            const auto rejected = ! e.getSplit().enabled;
            e.setSplit (splitAroundKlt (true));
            auto reversed = before;
            std::reverse (reversed.begin(), reversed.end());
            e.setChainOrder (reversed);
            check (rejected && e.getSplit() == splitAroundKlt (true) && e.getChainOrder() == reversed,
                   "an empty split is rejected; split and chain order are set independently");

            // Changing the split while playing goes through the re-order fade: no click.
            AudioEngine live;
            fuzzEngine (live);
            live.getBlock (BlockId::delay).setEnabled (true);
            live.prepare (kSampleRate, kBlockSize);
            const auto sine = makeSine (220.0, 1.0, 0.3f);
            const auto r = render (live, sine, 2, 0, kBlockSize, [&] (size_t pos) { if (pos == at (0.5)) live.setSplit (splitAroundKlt (true)); });
            const auto steady = jmax (maxStep (r.left, at (0.3), at (0.5)), maxStep (r.left, at (0.7), at (1.0)));
            const auto transition = maxStep (r.left, at (0.5), at (0.56));
            check (transition <= steady * 1.25f + 1.0e-4f, "switching to a parallel split while playing is click-free",
                   "max step " + String (transition, 4) + " vs steady " + String (steady, 4));
        }

        //== Rig: presets store the split; older presets have none
        {
            const auto presetDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_split");
            presetDir.deleteRecursively();   // our own temporary folder
            Rig rig (presetDir);
            const auto none = rig.capturePreset();

            const auto delayPos = (int) (std::find (order.begin(), order.end(), (int) BlockId::delay) - order.begin());
            rig.startSplitAt (delayPos);
            rig.endSplitAfter (delayPos + 1);   // delay + reverb
            rig.setUnitInLaneB ((int) BlockId::reverb, true);
            rig.getEngine().getSplitParameters().set (AudioEngine::laneBLevel, -3.0f);
            const auto withSplit = rig.capturePreset();

            auto legacy = none.createCopy();
            legacy.removeChild (legacy.getChildWithName ("Split"), nullptr);

            rig.applyPreset (legacy);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            const auto clearedByLegacy = ! rig.getSplit().enabled && rig.getEngine().getSplitParameters().get (AudioEngine::laneBLevel) == 0.0f;

            rig.applyPreset (withSplit);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            const auto s = rig.getSplit();

            check (clearedByLegacy && s.enabled && s.start == delayPos && s.end == delayPos + 2 && s.isLaneB ((int) BlockId::reverb)
                     && ! s.isLaneB ((int) BlockId::delay) && rig.getEngine().getSplitParameters().get (AudioEngine::laneBLevel) == -3.0f,
                   "preset stores the split (delay in lane A, reverb in lane B, lane B -3 dB); older presets have none");

            // Switching a two-circuit pedal on with both circuits off starts its first circuit.
            {
                auto& kot = rig.getEngine().getBlock (BlockId::kot);
                auto& p = kot.getParameters();
                kot.setEnabled (false);
                p.set (p.indexOf ("redOn"), 0.0f);
                p.set (p.indexOf ("yellowOn"), 0.0f);
                rig.toggleBlock (BlockId::kot);
                check (kot.isEnabled() && p.get (p.indexOf ("redOn")) >= 0.5f,
                       "switching KOT on with both sides off turns the red side on (not silent)");
            }

            // A preset saved before JRY / KOT / OCT existed keeps its order; JRY and KOT go before the amp, OCT right
            // after STR (where it sits on the board it was added for).
            auto old = rig.capturePreset();
            old.removeChild (old.getChildWithName ("Split"), nullptr);
            old.setProperty ("order", "reverb,gate,compressor,str,kst,dbd,cpd,klt,amp,modulation,delay", nullptr);
            rig.applyPreset (old);
            pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000);
            const auto upgraded = rig.getEngine().getChainOrder();
            const AudioEngine::ChainOrder expected { (int) BlockId::reverb, (int) BlockId::gate, (int) BlockId::compressor, (int) BlockId::str,
                                                     (int) BlockId::oct, (int) BlockId::kst, (int) BlockId::dbd, (int) BlockId::cpd, (int) BlockId::klt,
                                                     (int) BlockId::jry, (int) BlockId::kot, AudioEngine::ampUnit,
                                                     (int) BlockId::modulation, (int) BlockId::delay };
            check (upgraded == expected, "an older preset (11 units) keeps its chain order; the new drives go before the amp, OCT after STR");

            auto oldStock = rig.capturePreset();
            oldStock.removeChild (oldStock.getChildWithName ("Split"), nullptr);
            oldStock.setProperty ("version", 3, nullptr);
            oldStock.setProperty ("order", "gate,compressor,str,kst,dbd,cpd,klt,jry,kot,amp,modulation,delay,reverb", nullptr);
            rig.applyPreset (oldStock);
            check (pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000)
                   && rig.getChainOrder() == AudioEngine::defaultChainOrder()
                   && rig.getChainOrder().back() == AudioEngine::ampUnit,
                   "legacy stock presets recall with modulation, delay and reverb before the amp");
            oldStock.setProperty ("version", 4, nullptr);
            rig.applyPreset (oldStock);
            check (pumpUntil ([&] { return ! rig.isSwitchingPreset(); }, 3000)
                   && rig.getChainOrder()[10] == AudioEngine::ampUnit,
                   "explicitly saved chain orders still round-trip");
            presetDir.deleteRecursively();
        }
    }

    void listDevices()
    {
        std::cout << "\n== Audio devices (not opened) ==" << std::endl;
        AudioDeviceManager dm;
        OwnedArray<AudioIODeviceType> types;
        dm.createAudioDeviceTypes (types);

        for (auto* t : types)
        {
            t->scanForDevices();
            info (t->getTypeName() + ": " + t->getDeviceNames (false).joinIntoString (" | "));
        }
    }
}

int main (int argc, char* argv[])
{
    const ScopedJuceInitialiser_GUI juce;   // VST3 hosting needs a message manager

    StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (String (CharPointer_UTF8 (argv[i])));

    std::cout << "EGHostCheck (JUCE " << SystemStats::getJUCEVersion() << ")" << std::endl;

    for (int i = 0; i + 1 < args.size(); ++i)
        if (args[i] == "--opaque")
            opaquePlugins.add (args[i + 1]);

    if (const int index = args.indexOf ("--render-spatial-di"); index >= 0 && index + 3 < args.size())
        return renderSpatialDI (File (args[index + 1]), File (args[index + 2]), File (args[index + 3])) ? 0 : 1;

    if (const int index = args.indexOf ("--render-preset-di"); index >= 0 && index + 3 < args.size())
        return renderPresetDI (File (args[index + 1]), File (args[index + 2]), File (args[index + 3])) ? 0 : 1;

    if (const int index = args.indexOf ("--check-spatial-voices"); index >= 0)
    {
        checkSpatialVoices (index + 1 < args.size() ? File (args[index + 1]) : File());
        return failures == 0 ? 0 : 1;
    }

    if (const auto index = args.indexOf ("--check-delay-tempo"); index >= 0 && index + 5 < args.size())
    {
        const TemporaryFile directory;
        const ScopeGuard removeFixture { [&directory] { directory.getFile().deleteRecursively(); } };
        Rig rig (directory.getFile());
        const auto found = rig.getLibrary().addPluginFile (File (args[index + 1]));
        if (found.isEmpty())
            return 1;

        StringPairArray hostSync;
        hostSync.set (found.getFirst().name, args[index + 2]);
        rig.setHostSyncParameters (hostSync);

        auto& engine = rig.getEngine();
        engine.prepare (kSampleRate, kBlockSize);
        engine.setOutputGainDb (0.0f);
        auto& delay = engine.getBlock (BlockId::delay);
        delay.setSource (ChainBlock::Source::external);
        rig.toggleBlock (BlockId::delay);
        auto& controller = rig.getBlockController (BlockId::delay);
        controller.load (found.getFirst());
        if (! pumpUntil ([&] { return controller.isLoaded() && ! controller.isBusy(); }, 8000))
            return 1;

        auto* plugin = controller.getPlugin();
        auto* sync = PluginParameters::find (plugin, args[index + 2]);
        auto* division = PluginParameters::find (plugin, args[index + 3]);
        auto* mix = PluginParameters::find (plugin, args[index + 4]);
        auto* feedback = PluginParameters::find (plugin, args[index + 5]);
        if (sync == nullptr || division == nullptr || mix == nullptr || feedback == nullptr)
            return 1;

        check (sync->getValue() >= 0.5f, "the delay plug-in's host sync is switched on at load");
        PluginParameters::set (*mix, 0.7f);
        PluginParameters::set (*feedback, 0.0f);
        PluginParameters::set (*division, 0.0f);
        auto echoMs = [&]
        {
            const auto at = [] (double secs) { return (size_t) std::lround (secs * kSampleRate); };
            render (engine, std::vector<float> (at (1.5), 0.0f));
            std::vector<float> input (at (1.25), 0.0f);
            const auto start = at (0.10);
            input[start] = 0.65f;
            const auto out = render (engine, input);
            const auto first = out.left.begin() + (ptrdiff_t) at (0.25);
            const auto peak = std::max_element (first, out.left.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); });
            return std::abs (*peak) > 0.01f ? 1000.0 * ((double) (peak - out.left.begin()) - (double) start) / kSampleRate : 0.0;
        };

        rig.setTempo (120.0f);
        const auto quarter = echoMs();
        check (std::abs (quarter - 500.0) < 8.0, "120 BPM produces a 500 ms quarter-note echo", String (quarter, 2));

        PluginParameters::set (*sync, 0.0f);
        PluginParameters::set (*division, 0.25f);
        rig.tapTempo();
        Thread::sleep (740);
        rig.tapTempo();
        const auto dotted = echoMs();
        const auto expected = 45000.0 / rig.getTempo();
        check (sync->getValue() >= 0.5f && std::abs (dotted - expected) < 8.0,
               "the engine tap re-enables sync and uses the existing dotted-eighth division",
               String (dotted, 2) + " ms, expected " + String (expected, 2));

        PluginParameters::set (*sync, 0.0f);
        render (engine, std::vector<float> ((size_t) kBlockSize, 0.0f));
        auto preset = rig.capturePreset();
        preset.setProperty ("tempo", 90.0f, nullptr);
        rig.applyPreset (preset);
        const auto ready = pumpUntil ([&] { return ! rig.isSwitchingPreset() && ! controller.isBusy(); }, 8000);
        check (ready && sync->getValue() >= 0.5f && rig.getTempo() == 90.0f, "old saved states retain engine tempo sync on recall");
        return failures == 0 ? 0 : 1;
    }

    if (const auto index = args.indexOf ("--check-setlist"); index >= 0 && index + 2 < args.size())
    {
        Rig rig { File (args[index + 1]) };
        rig.onStatus = [] (const String& message) { info (message); };
        auto& engine = rig.getEngine();
        engine.prepare (kSampleRate, kBlockSize);
        engine.setOutputGainDb (0.0f);
        const auto ready = rig.setActiveSetlist (args[index + 2]) && rig.getGroupCount() > 0;
        check (ready, "setlist found and populated");
        if (! ready)
            return 1;

        const auto input = makeGuitarLikeInput (2.0, 0.12f);
        bool sawPreset = false;
        for (int song = 0; song < rig.getGroupCount(); ++song)
        {
            rig.selectGroup (song);
            for (int i = 0; i < rig.getSlotCount(); ++i)
            {
                rig.execute ({ Command::Type::selectPreset, i });
                const auto deadline = Time::getMillisecondCounterHiRes() + 8000.0;
                while (rig.isSwitchingPreset() && Time::getMillisecondCounterHiRes() < deadline)
                    MessageManager::getInstance()->runDispatchLoopUntil (25);

                check (rig.getCurrentSlot() == i && ! rig.isSwitchingPreset() && rig.getPresetName() == rig.getSlotName (i),
                       rig.getActiveSong() + ": recall slot " + String (i + 1),
                       rig.getPresetName() + " @ " + String (rig.getTempo(), 1) + " BPM");
                const auto output = render (engine, input);
                const auto peak = jmax (peakOf (output.left), peakOf (output.right));
                const auto rmsStereo = std::sqrt ((std::pow (rms (output.left), 2) + std::pow (rms (output.right), 2)) * 0.5);
                check (peak > 0.001 && peak < 0.999 && std::isfinite (rmsStereo), "preset renders below clipping",
                       "RMS " + String (dB (rmsStereo), 1) + " dBFS, peak " + String (dB (peak), 1) + " dBFS");

                const auto snapshot = args.indexOf ("--snapshot");
                if (! sawPreset && snapshot >= 0 && snapshot + 1 < args.size())
                {
                    SetlistPresetView view (rig, [] (const Command& command) { return String (command.index + 1); }, [] {});
                    view.setSize (1440, 900);
                    view.refresh();
                    FileOutputStream stream { File (args[snapshot + 1]) };
                    check (stream.openedOk() && stream.setPosition (0) && stream.truncate().wasOk()
                               && PNGImageFormat().writeImageToStream (view.createComponentSnapshot (view.getLocalBounds()), stream),
                           "setlist preset screen captured");
                }
                sawPreset = true;
            }
        }
        check (sawPreset, "setlist contains preset assignments");
        return failures == 0 ? 0 : 1;
    }

    if (const auto index = args.indexOf ("--pedal-report"); index >= 0 && index + 1 < args.size())
    {
        runPedalReport (File (args[index + 1].unquoted()));
        return 0;
    }

    if (const auto index = args.indexOf ("--render-chains"); index >= 0 && index + 3 < args.size())
    {
        PluginLibrary library;
        runRenderChains (library, File (args[index + 1].unquoted()), File (args[index + 2].unquoted()),
                         File (args[index + 3].unquoted()), args.contains ("sweep"),
                         [&]
                         {
                             for (const auto& arg : args)
                                 if (arg.startsWith ("only="))
                                     return arg.fromFirstOccurrenceOf ("only=", false, false);
                             return String();
                         }());
        return failures == 0 ? 0 : 1;
    }

    if (args.contains ("--devices"))
        listDevices();

    runEngineTests();
    {
        AudioEngine engine;
        engine.prepare (kSampleRate, kBlockSize);
        engine.setInputChannel (1);
        engine.setInputGainDb (12.0f);
        auto& trainer = engine.getTrainerAudio();
        trainer.enable (true);
        std::array<float, kBlockSize> other {}, guitar {}, left {}, right {};
        guitar.fill (0.0625f);
        const float* inputs[] { other.data(), guitar.data() };
        float* outputs[] { left.data(), right.data() };
        engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
        TrainerAudio::Packet packet;
        check (trainer.read (packet) && packet.count == kBlockSize && packet.sampleRate == kSampleRate
                   && std::all_of (packet.samples.begin(), packet.samples.begin() + packet.count,
                                   [] (float sample) { return sample == 0.0625f; }),
               "Trainer receives the selected raw input before gain or effects");

        // Compare the output with input gated off by selecting the silent channel.
        engine.setInputChannel (0);
        trainer.enable (false);
        for (int i = 0; i < 30; ++i)
            engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
        auto energy = [] (const auto& samples)
        {
            return std::inner_product (samples.begin(), samples.end(), samples.begin(), 0.0);
        };
        const auto baseline = energy (left);
        trainer.schedule ({ Time::getMillisecondCounterHiRes() - 6.0, 930.0, 0.04, 0.13f, false, 0 });
        engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
        check (energy (left) > baseline + 0.0001 && energy (right) > 0.0001 && ! trainer.read (packet),
               "Trainer tones mix into both device outputs with capture disabled");
        engine.panic();
        engine.processBlock (inputs, 2, outputs, 2, kBlockSize);
        check (energy (left) == 0.0 && energy (right) == 0.0, "Engine panic silences Trainer tones");
    }
    runEffectTests();
    runPedalboardTests();
    runPracticeToolTests();
    runAmpCaptureTests();
    runMidiTests();
    runPerformanceLayoutTests();
    runPresetRecoveryTests();
    runSetlistTests();
    runRecorderTests();
    runNamPedalTests();
    runCaptureTests();
    runSplitTests();

    PluginLibrary library;

    if (const auto index = args.indexOf ("--amp-report"); index >= 0 && index + 2 < args.size())
    {
        runAmpReport (library, File (args[index + 1].unquoted()), File (args[index + 2].unquoted()),
                      index + 3 < args.size() ? File (args[index + 3].unquoted()) : File());
        return failures == 0 ? 0 : 1;
    }
    Array<PluginDescription> targets;

    if (const auto index = args.indexOf ("--plugin"); index >= 0 && index + 1 < args.size())
    {
        const File file (args[index + 1]);
        const auto found = library.addPluginFile (file);
        check (! found.isEmpty(), "VST3 file scanned: " + file.getFullPathName());
        targets.addArray (found);
    }

    if (const auto findIndex = args.indexOf ("--find"); findIndex >= 0 && findIndex + 1 < args.size())
    {
        std::cout << "\n== Scanning default VST3 folders ==" << std::endl;
        library.scanDefaultVst3Locations (File::getSpecialLocation (File::tempDirectory).getChildFile ("EGHostCheck_deadmans"));

        for (const auto& d : library.getKnownPlugins().getTypes())
            info (d.name + " - " + d.manufacturerName + " - " + d.fileOrIdentifier);

        const auto named = library.findNamed (args[findIndex + 1]);
        check (named.has_value(), "'" + args[findIndex + 1] + "' found in default VST3 folders");

        if (named.has_value())
            if (std::none_of (targets.begin(), targets.end(), [&] (const PluginDescription& t) { return t.isDuplicateOf (*named); }))
                targets.add (*named);
    }

    if (const auto index = args.indexOf ("--warmup"); index >= 0 && index + 1 < args.size())
        warmupSeconds = args[index + 1].getDoubleValue();

    for (const auto& d : targets)
        runPluginTests (library, d, args.contains ("--app-state"));

    runRigTests (targets);
    runPluginSlotTests (targets);
    runPluginKnobTests (targets);

    std::cout << "\n" << (failures == 0 ? "ALL CHECKS PASSED" : String (failures) + " CHECK(S) FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
