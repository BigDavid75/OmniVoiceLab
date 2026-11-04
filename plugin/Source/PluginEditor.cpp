#include "PluginEditor.h"
#include "UIData.h"
#if JucePlugin_Build_Standalone
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

namespace
{
constexpr int kBaseW = 1400, kBaseH = 800;

const char* mimeFor (const juce::String& file)
{
    const auto ext = file.fromLastOccurrenceOf (".", false, false).toLowerCase();
    if (ext == "html") return "text/html";
    if (ext == "js") return "text/javascript";
    if (ext == "css") return "text/css";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "png") return "image/png";
    if (ext == "json") return "application/json";
    if (ext == "woff2") return "font/woff2";
    return "application/octet-stream";
}

juce::String wrapperName (juce::AudioProcessor::WrapperType t)
{
    return juce::AudioProcessor::getWrapperTypeDescription (t);
}
} // namespace

OmniVoiceEditor::OmniVoiceEditor (OmniVoiceProcessor& p)
    : AudioProcessorEditor (p), proc (p), browser (makeOptions())
{
    addAndMakeVisible (browser);
    constrainer.setSizeLimits (kBaseW / 2, kBaseH / 2, kBaseW * 2, kBaseH * 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    setSize ((int) (kBaseW * 0.85), (int) (kBaseH * 0.85));
    browser.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (30);
}

OmniVoiceEditor::~OmniVoiceEditor()
{
    stopTimer();
    for (auto& [id, _] : gestureUntil)
        if (auto* prm = proc.apvts.getParameter (id)) prm->endChangeGesture();
}

void OmniVoiceEditor::resized() { browser.setBounds (getLocalBounds()); }

juce::WebBrowserComponent::Options OmniVoiceEditor::makeOptions()
{
    auto opts = juce::WebBrowserComponent::Options {}
                    .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
                    .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
                                                 .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("OmniVoiceLab")))
                    .withNativeIntegrationEnabled()
                    .withKeepPageLoadedWhenBrowserIsHidden()
                    .withResourceProvider ([this] (const juce::String& url) { return getResource (url); })
                    .withEventListener ("ready", [this] (const juce::var&) { handleReady(); })
                    .withEventListener ("setParam", [this] (const juce::var& e) { handleSetParam (e); })
                    .withEventListener ("uiState", [this] (const juce::var& e) { proc.setUiState (e["json"].toString()); })
                    .withEventListener ("openAudioSettings", [] (const juce::var&) {
                       #if JucePlugin_Build_Standalone
                        if (auto* holder = juce::StandalonePluginHolder::getInstance())
                            holder->showAudioSettingsDialog();
                       #endif
                    });
    return opts;
}

std::optional<juce::WebBrowserComponent::Resource> OmniVoiceEditor::getResource (const juce::String& url)
{
    auto path = url.upToFirstOccurrenceOf ("?", false, false);
    auto file = path.fromLastOccurrenceOf ("/", false, false);
    if (file.isEmpty()) file = "index.html";

    for (int i = 0; i < UIData::namedResourceListSize; ++i)
    {
        if (file == UIData::originalFilenames[i])
        {
            int size = 0;
            if (const auto* data = UIData::getNamedResource (UIData::namedResourceList[i], size))
            {
                std::vector<std::byte> bytes ((size_t) size);
                std::memcpy (bytes.data(), data, (size_t) size);
                return juce::WebBrowserComponent::Resource { std::move (bytes), mimeFor (file) };
            }
        }
    }
    return std::nullopt;
}

//==============================================================================
juce::var OmniVoiceEditor::paramSnapshot (bool onlyChanged)
{
    auto* obj = new juce::DynamicObject();
    for (const auto& d : omni::paramDefs())
    {
        const float value = proc.apvts.getRawParameterValue (d.id)->load();
        auto it = lastSent.find (d.id);
        if (onlyChanged && it != lastSent.end() && std::abs (it->second - value) < 1.0e-6f) continue;
        lastSent[d.id] = value;
        obj->setProperty (d.id, value);
    }
    return juce::var (obj);
}

void OmniVoiceEditor::handleReady()
{
    uiReady = true;
    auto* info = new juce::DynamicObject();
    info->setProperty ("wrapper", wrapperName (proc.wrapperType));
    info->setProperty ("sampleRate", proc.getSampleRate());
    info->setProperty ("blockSize", proc.getBlockSize());
    info->setProperty ("version", JucePlugin_VersionString);

    auto* init = new juce::DynamicObject();
    init->setProperty ("params", paramSnapshot (false));
    init->setProperty ("ui", proc.getUiState());
    init->setProperty ("info", juce::var (info));
    browser.emitEventIfBrowserIsVisible ("init", juce::var (init));
}

void OmniVoiceEditor::handleSetParam (const juce::var& e)
{
    const auto id = e["id"].toString();
    auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id));
    if (prm == nullptr) return;
    const float value = (float) (double) e["value"];
    lastSent[id] = value; // don't echo the UI's own edit back
    if (gestureUntil.find (id) == gestureUntil.end()) prm->beginChangeGesture();
    gestureUntil[id] = juce::Time::getMillisecondCounterHiRes() + 350.0;
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

//==============================================================================
juce::var OmniVoiceEditor::level (const omni::ScopeBuffer& s)
{
    s.readLast (tmpA.data(), 1024);
    float sum = 0, peak = 0;
    for (int i = 0; i < 1024; ++i) { sum += tmpA[(size_t) i] * tmpA[(size_t) i]; peak = juce::jmax (peak, std::abs (tmpA[(size_t) i])); }
    auto* o = new juce::DynamicObject();
    o->setProperty ("rms", std::sqrt (sum / 1024.0f));
    o->setProperty ("peak", peak);
    return juce::var (o);
}

/** Mimics AnalyserNode.getByteFrequencyData (min -100 dB, max -30 dB) with 512 output bins. */
juce::Array<juce::var> OmniVoiceEditor::spectrum (const omni::ScopeBuffer& a, const omni::ScopeBuffer* b, std::vector<float>& smooth, float smoothing)
{
    a.readLast (tmpA.data(), 2048);
    if (b != nullptr)
    {
        b->readLast (tmpB.data(), 2048);
        for (int i = 0; i < 2048; ++i) tmpA[(size_t) i] = 0.5f * (tmpA[(size_t) i] + tmpB[(size_t) i]);
    }
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    std::copy (tmpA.begin(), tmpA.end(), fftData.begin());
    window.multiplyWithWindowingTable (fftData.data(), 2048);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    juce::Array<juce::var> out;
    out.ensureStorageAllocated (512);
    for (int i = 0; i < 1024; ++i)
        smooth[(size_t) i] = smoothing * smooth[(size_t) i] + (1.0f - smoothing) * fftData[(size_t) i] / 1024.0f;
    for (int i = 0; i < 512; ++i)
    {
        const float mag = juce::jmax (smooth[(size_t) i * 2], smooth[(size_t) i * 2 + 1]);
        const float db = omni::gainToDb (mag);
        out.add (juce::jlimit (0, 255, (int) ((db + 100.0f) / 70.0f * 255.0f)));
    }
    return out;
}

juce::var OmniVoiceEditor::buildTelemetry()
{
    auto& t = proc.telemetry;
    auto* o = new juce::DynamicObject();

    auto wave = [this] (const omni::ScopeBuffer& s, const omni::ScopeBuffer* s2) {
        s.readLast (tmpA.data(), 1024);
        if (s2) s2->readLast (tmpB.data(), 1024);
        juce::Array<juce::var> arr;
        arr.ensureStorageAllocated (512);
        for (int i = 0; i < 512; ++i)
        {
            float v = tmpA[(size_t) i * 2];
            if (s2) v = 0.5f * (v + tmpB[(size_t) i * 2]);
            arr.add (std::round (v * 10000.0f) / 10000.0f);
        }
        return arr;
    };
    o->setProperty ("inWave", wave (t.input, nullptr));
    o->setProperty ("outWave", wave (t.outL, &t.outR));

    auto* levels = new juce::DynamicObject();
    levels->setProperty ("input", level (t.input));
    levels->setProperty ("prepIn", level (t.prepIn));
    levels->setProperty ("prepOut", level (t.prepOut));
    levels->setProperty ("morph", level (t.morph));
    levels->setProperty ("outL", level (t.outL));
    levels->setProperty ("outR", level (t.outR));
    o->setProperty ("levels", juce::var (levels));

    o->setProperty ("outSpec", spectrum (t.outL, &t.outR, smoothOut, 0.78f));
    o->setProperty ("morphSpec", spectrum (t.morph, nullptr, smoothMorph, 0.6f));

    // new pitch points since the previous frame
    juce::Array<juce::var> pts;
    const int written = proc.pitchRing.written.load (std::memory_order_acquire);
    int from = juce::jmax (lastPitchRead, written - 64);
    for (int i = from; i < written; ++i)
    {
        const auto& pp = proc.pitchRing.data[(size_t) (i % omni::PitchRing::N)];
        juce::Array<juce::var> trip { pp.raw, pp.out, pp.target };
        pts.add (trip);
    }
    lastPitchRead = written;
    o->setProperty ("pitch", pts);

    o->setProperty ("gate", t.gateOpen.load());
    o->setProperty ("deEss", t.deEssReduction.load());
    o->setProperty ("carrierHz", t.carrierHz.load());
    o->setProperty ("pos", t.positionSec.load());
    o->setProperty ("cpu", proc.loadMeasurer.getLoadAsPercentage());
    return juce::var (o);
}

void OmniVoiceEditor::timerCallback()
{
    // end UI-driven automation gestures after a short idle period
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (auto it = gestureUntil.begin(); it != gestureUntil.end();)
    {
        if (now > it->second)
        {
            if (auto* prm = proc.apvts.getParameter (it->first)) prm->endChangeGesture();
            it = gestureUntil.erase (it);
        }
        else ++it;
    }

    if (! uiReady) return;

    // host automation / preset recall -> UI
    auto changed = paramSnapshot (true);
    if (auto* d = changed.getDynamicObject(); d != nullptr && ! d->getProperties().isEmpty())
        browser.emitEventIfBrowserIsVisible ("params", changed);

    browser.emitEventIfBrowserIsVisible ("telemetry", buildTelemetry());
}
