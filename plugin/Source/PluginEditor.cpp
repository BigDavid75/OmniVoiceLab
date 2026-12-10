#include "PluginEditor.h"
#include "UIData.h"
#if JucePlugin_Build_Standalone
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

namespace
{
constexpr int kBaseW = 1400, kBaseH = 800;
constexpr int kDockH = 46; // native Metamorph drag dock under the WebView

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
    proc.addChangeListener (this);
    constrainer.setSizeLimits (kBaseW / 2, kBaseH / 2, kBaseW * 2, kBaseH * 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    setSize ((int) (kBaseW * 0.85), (int) (kBaseH * 0.85) + kDockH);
    browser.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (30);
}

OmniVoiceEditor::~OmniVoiceEditor()
{
    stopTimer();
    proc.removeChangeListener (this);
    for (auto& [id, _] : gestureUntil)
        if (auto* prm = proc.apvts.getParameter (id)) prm->endChangeGesture();
}

void OmniVoiceEditor::resized()
{
    const auto area = getLocalBounds().withTrimmedBottom (kDockH);
    const bool proOpen = autoTuneView != nullptr && autoTuneView->isVisible();
    // A native WebView is a heavyweight child window that some platforms keep on top even when hidden,
    // so while the Auto-Tune Pro editor is open the WebView is also collapsed to an empty rectangle.
    browser.setBounds (proOpen ? juce::Rectangle<int> (area.getX(), area.getY(), 1, 1) : area);
    if (autoTuneView) autoTuneView->setBounds (area);
}

void OmniVoiceEditor::showAutoTune (bool show)
{
    if (show && ! autoTuneView)
    {
        autoTuneView = std::make_unique<omni::at::AutoTuneEditorComponent> (proc, [this] { showAutoTune (false); });
        addChildComponent (*autoTuneView);
    }
    if (autoTuneView) autoTuneView->setVisible (show);
    browser.setVisible (! show);
    resized();
}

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
                    .withEventListener ("morph", [this] (const juce::var& e) { handleMorphCommand (e["cmd"].toString()); })
                    .withEventListener ("openAutoTune", [this] (const juce::var&) { showAutoTune (true); })
                    .withEventListener ("sig", [this] (const juce::var& e) { handleSignatureCommand (e); })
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
    o->setProperty ("morph", morphTelemetry());
    o->setProperty ("sig", signatureLive());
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

    // full Artist Signature state only when it changed (it carries analyses, chain, history, presets)
    auto& ses = proc.getSignatureSession();
    if (ses.getVersion() != sentSignatureVersion || ses.isBusy())
    {
        sentSignatureVersion = ses.getVersion();
        browser.emitEventIfBrowserIsVisible ("sigState", ses.toVar());
    }
}

//==============================================================================
// Metamorph: commands from the web UI + native drag dock
//==============================================================================
void OmniVoiceEditor::handleMorphCommand (const juce::String& cmd)
{
    using S = OmniVoiceProcessor::MorphState;
    const auto st = proc.getMorphStatus();
    if (cmd == "capture") proc.startCapture();
    else if (cmd == "stop") proc.stopCaptureAndProcess();
    else if (cmd == "toggle") st.state == S::Capturing ? proc.stopCaptureAndProcess() : proc.startCapture();
    else if (cmd == "cancel") proc.cancelInference();
    else if (cmd == "clear") proc.clearMorphResult();
    else if (cmd == "audition") proc.setAuditioning (! st.auditioning);
    else if (cmd == "revealModels") { st.modelDirectory.createDirectory(); st.modelDirectory.revealToUser(); }
    else if (cmd == "revealFile" && st.file.existsAsFile()) st.file.revealToUser();
    repaint (dockBounds());
}

juce::var OmniVoiceEditor::morphTelemetry()
{
    static const char* names[] = { "idle", "capturing", "processing", "ready", "error" };
    const auto st = proc.getMorphStatus();
    auto* o = new juce::DynamicObject();
    o->setProperty ("state", names[(int) st.state]);
    o->setProperty ("captured", st.capturedSeconds);
    o->setProperty ("max", st.maxSeconds);
    o->setProperty ("progress", st.progress);
    o->setProperty ("stage", st.stage);
    o->setProperty ("engine", st.engine);
    o->setProperty ("error", st.error);
    o->setProperty ("file", st.file.getFileName());
    o->setProperty ("modelDir", st.modelDirectory.getFullPathName());
    o->setProperty ("auditioning", st.auditioning);
    return juce::var (o);
}

juce::Rectangle<int> OmniVoiceEditor::dockBounds() const { return getLocalBounds().removeFromBottom (kDockH); }
juce::Rectangle<int> OmniVoiceEditor::recordButtonBounds() const { return dockBounds().reduced (8, 7).removeFromLeft (150); }
juce::Rectangle<int> OmniVoiceEditor::secondaryButtonBounds() const { return dockBounds().reduced (8, 7).removeFromRight (110); }
juce::Rectangle<int> OmniVoiceEditor::dragHandleBounds() const
{
    auto r = dockBounds().reduced (8, 7);
    r.removeFromLeft (158);
    r.removeFromRight (118);
    return r;
}

void OmniVoiceEditor::paint (juce::Graphics& g)
{
    using S = OmniVoiceProcessor::MorphState;
    g.fillAll (juce::Colour (0xff12151b));

    const auto dock = dockBounds();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c2029), 0, (float) dock.getY(), juce::Colour (0xff14171d), 0, (float) dock.getBottom(), false));
    g.fillRect (dock);
    g.setColour (juce::Colour (0xff2a2f39));
    g.drawLine ((float) dock.getX(), (float) dock.getY() + 0.5f, (float) dock.getRight(), (float) dock.getY() + 0.5f);

    const auto st = proc.getMorphStatus();
    const juce::Colour purple (0xffc455f5), cyan (0xff3ee6d6), red (0xffff3b47), ink (0xffc9d1dc), dim (0xff7d8796);
    auto fontOf = [] (float h, bool bold) { return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain)); };

    // --- Record / Stop button ---
    const auto rec = recordButtonBounds().toFloat();
    const bool capturing = st.state == S::Capturing;
    const bool busy = st.state == S::Processing;
    g.setColour (juce::Colour (capturing ? 0xff3a1820 : 0xff222731));
    g.fillRoundedRectangle (rec, 6.0f);
    g.setColour (capturing ? red : juce::Colour (0xff3a4150));
    g.drawRoundedRectangle (rec.reduced (0.5f), 6.0f, 1.0f);
    auto dot = rec.withWidth (rec.getHeight()).reduced (rec.getHeight() * 0.3f);
    g.setColour (busy ? dim : red);
    if (capturing) g.fillRect (dot.reduced (1.5f)); else g.fillEllipse (dot);
    g.setColour (busy ? dim : ink);
    g.setFont (fontOf (13.0f, true));
    const auto secs = juce::String ((int) st.capturedSeconds / 60).paddedLeft ('0', 2) + ":" + juce::String ((int) st.capturedSeconds % 60).paddedLeft ('0', 2);
    g.drawText (capturing ? "Stop  " + secs : "Record", rec.withTrimmedLeft (rec.getHeight()), juce::Justification::centredLeft);

    // --- centre: drag handle / progress / status ---
    const auto mid = dragHandleBounds().toFloat();
    g.setColour (juce::Colour (0xff0e1116));
    g.fillRoundedRectangle (mid, 6.0f);
    juce::String text;
    juce::Colour accent = dim;
    if (st.state == S::Capturing)
    {
        const float frac = (float) (st.capturedSeconds / juce::jmax (1.0, st.maxSeconds));
        g.setColour (red.withAlpha (0.25f));
        g.fillRoundedRectangle (mid.withWidth (mid.getWidth() * frac), 6.0f);
        text = "METAMORPH  Capturing the vocal - play your take, then press Stop (max " + juce::String ((int) st.maxSeconds) + " s)";
        accent = red;
    }
    else if (st.state == S::Processing)
    {
        g.setGradientFill (juce::ColourGradient (cyan.withAlpha (0.55f), mid.getX(), 0, purple.withAlpha (0.55f), mid.getRight(), 0, false));
        g.fillRoundedRectangle (mid.withWidth (juce::jmax (12.0f, mid.getWidth() * st.progress)), 6.0f);
        text = "Processing...  " + juce::String (juce::roundToInt (st.progress * 100.0f)) + "%   " + st.stage;
        accent = ink;
    }
    else if (st.state == S::Ready)
    {
        g.setColour (hoverDrag ? purple.withAlpha (0.35f) : purple.withAlpha (0.18f));
        g.fillRoundedRectangle (mid, 6.0f);
        // grip dots
        g.setColour (purple);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 2; ++j)
                g.fillEllipse (mid.getX() + 12.0f + (float) j * 6.0f, mid.getCentreY() - 7.0f + (float) i * 6.0f, 3.0f, 3.0f);
        text = "Drag Me  ->  " + st.file.getFileName();
        accent = juce::Colours::white;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
    else if (st.state == S::Error)
    {
        text = "Metamorph error: " + st.error;
        accent = juce::Colour (0xffff8a98);
    }
    else
        text = "METAMORPH  Press Record, play the vocal in your DAW, then Stop to transform it";
    if (st.state != S::Ready) setMouseCursor (juce::MouseCursor::NormalCursor);
    g.setColour (purple.withAlpha (0.6f));
    g.drawRoundedRectangle (mid.reduced (0.5f), 6.0f, 1.0f);
    g.setColour (accent);
    g.setFont (fontOf (12.5f, st.state == S::Ready));
    g.drawFittedText (text, mid.toNearestInt().reduced (st.state == S::Ready ? 30 : 12, 0), juce::Justification::centredLeft, 1);

    // --- secondary button: Cancel / Clear ---
    const auto sec = secondaryButtonBounds().toFloat();
    const bool hasSecondary = st.state == S::Processing || st.state == S::Capturing || st.state == S::Ready || st.state == S::Error;
    g.setColour (juce::Colour (0xff222731).withAlpha (hasSecondary ? 1.0f : 0.4f));
    g.fillRoundedRectangle (sec, 6.0f);
    g.setColour (juce::Colour (0xff3a4150));
    g.drawRoundedRectangle (sec.reduced (0.5f), 6.0f, 1.0f);
    g.setColour (hasSecondary ? ink : dim.withAlpha (0.5f));
    g.setFont (fontOf (12.5f, false));
    g.drawText (st.state == S::Ready || st.state == S::Error ? "Clear" : "Cancel", sec, juce::Justification::centred);
}

void OmniVoiceEditor::mouseDown (const juce::MouseEvent& e)
{
    using S = OmniVoiceProcessor::MorphState;
    dragStarted = false;
    const auto st = proc.getMorphStatus().state;
    if (recordButtonBounds().contains (e.getPosition()) && st != S::Processing)
        handleMorphCommand ("toggle");
    else if (secondaryButtonBounds().contains (e.getPosition()))
        handleMorphCommand (st == S::Ready || st == S::Error ? "clear" : "cancel");
}

void OmniVoiceEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragStarted || ! dragHandleBounds().contains (e.getMouseDownPosition()) || e.getDistanceFromDragStart() < 4) return;
    const auto st = proc.getMorphStatus();
    if (st.state != OmniVoiceProcessor::MorphState::Ready || ! st.file.existsAsFile()) return;

    dragStarted = true;
    // Hands the rendered WAV to the OS drag-and-drop system: drop it on a DAW track to import the take.
    performExternalDragDropOfFiles ({ st.file.getFullPathName() }, false, this, [this] { dragStarted = false; });
}

void OmniVoiceEditor::mouseUp (const juce::MouseEvent&) { dragStarted = false; }

void OmniVoiceEditor::mouseMove (const juce::MouseEvent& e)
{
    const bool h = dragHandleBounds().contains (e.getPosition());
    if (h != hoverDrag) { hoverDrag = h; repaint (dockBounds()); }
}

void OmniVoiceEditor::mouseExit (const juce::MouseEvent&)
{
    if (hoverDrag) { hoverDrag = false; repaint (dockBounds()); }
}

//==============================================================================
// Artist Signature Engine: UI commands
//==============================================================================
void OmniVoiceEditor::chooseFile (const juce::String& title, const juce::String& patterns, bool save, std::function<void (const juce::File&)> done)
{
    fileChooser = std::make_unique<juce::FileChooser> (title, juce::File::getSpecialLocation (juce::File::userMusicDirectory), patterns);
    const int chooserFlags = (save ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                                   : juce::FileBrowserComponent::openMode) | juce::FileBrowserComponent::canSelectFiles;
    fileChooser->launchAsync (chooserFlags, [done] (const juce::FileChooser& fc) {
        const auto f = fc.getResult();
        if (f != juce::File()) done (f);
    });
}

juce::var OmniVoiceEditor::signatureLive()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("capturing", proc.isSignatureCapturing());
    o->setProperty ("captured", proc.getSignatureCaptureSeconds());
    o->setProperty ("captureMax", proc.getSignatureCaptureLimit());
    o->setProperty ("compGr", proc.getSignatureChain().compGainReduction.load());
    juce::Array<juce::var> peaks;
    for (auto& p : proc.getSignatureChain().layerPeak) peaks.add (p.load());
    o->setProperty ("layerPeaks", peaks);
    o->setProperty ("order", proc.getSignatureOrder());
    return juce::var (o);
}

void OmniVoiceEditor::handleSignatureCommand (const juce::var& e)
{
    auto& ses = proc.getSignatureSession();
    const auto cmd = e["cmd"].toString();
    const auto audio = juce::String ("*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    if (cmd == "captureStart") proc.startSignatureCapture();
    else if (cmd == "captureStop")
    {
        auto take = proc.stopSignatureCapture();
        if (take.getNumSamples() > (int) (proc.getSampleRate() * 0.5))
            ses.setSource (std::move (take), proc.getSampleRate(), "Captured take " + juce::Time::getCurrentTime().formatted ("%H:%M:%S"));
    }
    else if (cmd == "loadSource")
        chooseFile ("Load a raw vocal", audio, false, [this] (const juce::File& f) { proc.getSignatureSession().loadSourceFile (f); });
    else if (cmd == "loadReference")
        chooseFile ("Load a reference song or vocal", audio, false, [this] (const juce::File& f) { proc.getSignatureSession().loadReferenceFile (f); });
    else if (cmd == "clearReference") ses.clearReference();
    else if (cmd == "generate") ses.request (e["prompt"].toString(), false);
    else if (cmd == "followUp") ses.request (e["prompt"].toString(), true);
    else if (cmd == "cancel") ses.cancel();
    else if (cmd == "apply") ses.apply ((bool) e["force"]);
    else if (cmd == "discard") ses.discard();
    else if (cmd == "undo") ses.undo();
    else if (cmd == "redo") ses.redo();
    else if (cmd == "ab") ses.toggleAB();
    else if (cmd == "restore") ses.restore ((int) e["index"]);
    else if (cmd == "audition") ses.audition (e["which"].toString());
    else if (cmd == "order") ses.setOrder (e["order"].toString());
    else if (cmd == "presetSave") ses.savePreset (e["name"].toString().trim().isEmpty() ? juce::String ("Signature Preset") : e["name"].toString().trim());
    else if (cmd == "presetLoad") ses.loadPreset (e["id"].toString());
    else if (cmd == "presetRename") { ses.presets.rename (e["id"].toString(), e["name"].toString()); ses.sendChangeMessage(); sentSignatureVersion = 0; }
    else if (cmd == "presetFavorite") { ses.presets.setFavorite (e["id"].toString(), (bool) e["favorite"]); sentSignatureVersion = 0; }
    else if (cmd == "presetDuplicate") { juce::String id; ses.presets.duplicate (e["id"].toString(), id); sentSignatureVersion = 0; }
    else if (cmd == "presetDelete") { ses.presets.remove (e["id"].toString()); sentSignatureVersion = 0; }
    else if (cmd == "presetExport")
    {
        const auto id = e["id"].toString();
        chooseFile ("Export preset", "*.ovlpreset", true, [this, id] (const juce::File& f) {
            proc.getSignatureSession().presets.exportTo (id, f.withFileExtension ("ovlpreset"));
        });
    }
    else if (cmd == "presetImport")
        chooseFile ("Import preset", "*.ovlpreset", false, [this] (const juce::File& f) {
            juce::String id;
            proc.getSignatureSession().presets.importFrom (f, id);
            sentSignatureVersion = 0;
        });
    else if (cmd == "revealPresets") { omni::sig::PresetManager::folder().createDirectory(); omni::sig::PresetManager::folder().revealToUser(); }
    else if (cmd == "revealProfiles") { omni::sig::ProfileLibrary::userProfilesFolder().createDirectory(); omni::sig::ProfileLibrary::userProfilesFolder().revealToUser(); }
}
