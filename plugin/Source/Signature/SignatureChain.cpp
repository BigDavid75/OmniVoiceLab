#include "SignatureChain.h"

namespace omni::sig
{
void SigParams::attach (juce::AudioProcessorValueTreeState& s)
{
    auto g = [&s] (const juce::String& id) { auto* r = s.getRawParameterValue (id); jassert (r != nullptr); return r; };
    on = g ("sig_on");
    eqOn = g ("sig_eqOn"); eqHpf = g ("sig_eqHpf"); eqLow = g ("sig_eqLow"); eqMudFreq = g ("sig_eqMudFreq"); eqMud = g ("sig_eqMud");
    eqResFreq = g ("sig_eqResFreq"); eqRes = g ("sig_eqRes"); eqResQ = g ("sig_eqResQ"); eqPresFreq = g ("sig_eqPresFreq");
    eqPres = g ("sig_eqPres"); eqAir = g ("sig_eqAir");
    compOn = g ("sig_compOn"); compThresh = g ("sig_compThresh"); compRatio = g ("sig_compRatio"); compAttack = g ("sig_compAttack");
    compRelease = g ("sig_compRelease"); compMakeup = g ("sig_compMakeup");
    satOn = g ("sig_satOn"); satMode = g ("sig_satMode"); satDrive = g ("sig_satDrive"); satTone = g ("sig_satTone"); satMix = g ("sig_satMix");
    dlyOn = g ("sig_dlyOn"); dlyDiv = g ("sig_dlyDiv"); dlyFeedback = g ("sig_dlyFeedback"); dlyTone = g ("sig_dlyTone");
    dlyPingPong = g ("sig_dlyPingPong"); dlyReturn = g ("sig_dlyReturn");
    verbOn = g ("sig_verbOn"); verbSize = g ("sig_verbSize"); verbDamp = g ("sig_verbDamp"); verbPredelay = g ("sig_verbPredelay");
    verbTone = g ("sig_verbTone"); verbReturn = g ("sig_verbReturn");
    width = g ("sig_width"); out = g ("sig_out"); hupInterval = g ("sig_hupInterval"); hdnInterval = g ("sig_hdnInterval");
    for (int l = 0; l < kNumLayers; ++l)
    {
        const juce::String k = juce::String ("sig_") + layerKey (l);
        layer[(size_t) l] = { g (k + "On"), g (k + "Gain"), g (k + "Pan"), g (k + "Mute"), g (k + "Solo"), g (k + "Tone"), g (k + "Verb"), g (k + "Dly") };
    }
}

void SignatureChain::prepare (double sampleRate, int block)
{
    sr = sampleRate;
    maxBlock = juce::jmax (32, block);
    eq.prepare (sr);
    comp.prepare (sr);
    sat.prepare (sr);
    delay.prepare (sr);
    reverb.prepare (sr, maxBlock);
    for (auto& l : layers)
    {
        l.shifter.prepare (sr);
        l.toneL.reset();
        l.toneR.reset();
        l.gain.prepare (sr, 30.0, 0.0f);
        l.panL.prepare (sr, 30.0, 0.707f);
        l.panR.prepare (sr, 30.0, 0.707f);
        l.delayLine.assign ((size_t) (sr * 0.06) + 4, 0.0f);
        l.delayLine2.assign ((size_t) (sr * 0.06) + 4, 0.0f);
        l.dw = l.dw2 = 0;
        l.lastTone = -1.0f;
    }
    leadToneL.reset(); leadToneR.reset();
    leadLastTone = -1.0f;
    // start every smoother at its current parameter value (no fade from unity after load / in offline renders)
    {
        const auto& lp = p.layer[Lead];
        const float g = b (lp.on) && ! b (lp.mute) ? Map::layerGain (f (lp.gain)) : 0.0f;
        const float pan = Map::pan (f (lp.pan));
        leadGainL.prepare (sr, 30.0, g * juce::jmin (1.0f, 1.0f - pan));
        leadGainR.prepare (sr, 30.0, g * juce::jmin (1.0f, 1.0f + pan));
        outGain.prepare (sr, 30.0, omni::dbToGain (Map::outDb (f (p.out))));
    }
    dlySend.assign ((size_t) maxBlock, 0.0f);
    verbSend.assign ((size_t) maxBlock, 0.0f);
    layerBuf.assign ((size_t) maxBlock, 0.0f);
    layerBuf2.assign ((size_t) maxBlock, 0.0f);
    layers[Double].shifter2.prepare (sr); // only the Double layer is a stereo pair
}

void SignatureChain::setOrder (const std::array<int, kNumInserts>& o) noexcept
{
    packedOrder.store ((o[0] & 15) | ((o[1] & 15) << 4) | ((o[2] & 15) << 8));
}

std::array<int, kNumInserts> SignatureChain::getOrder() const noexcept
{
    const int v = packedOrder.load();
    return { v & 15, (v >> 4) & 15, (v >> 8) & 15 };
}

juce::String SignatureChain::orderToString (const std::array<int, kNumInserts>& o)
{
    return juce::String (insertKey (o[0])) + "," + insertKey (o[1]) + "," + insertKey (o[2]);
}

bool SignatureChain::orderFromString (const juce::String& s, std::array<int, kNumInserts>& out)
{
    juce::StringArray parts;
    parts.addTokens (s, ",", {});
    if (parts.size() != kNumInserts) return false;
    std::array<int, kNumInserts> o {};
    uint32_t seen = 0;
    for (int i = 0; i < kNumInserts; ++i)
    {
        int idx = -1;
        for (int k = 0; k < kNumInserts; ++k) if (parts[i].trim() == insertKey (k)) idx = k;
        if (idx < 0 || (seen & (1u << idx))) return false;
        seen |= 1u << idx;
        o[(size_t) i] = idx;
    }
    out = o;
    return true;
}

int SignatureChain::diatonicOffset (int midi, int steps, int key, uint16_t mask) noexcept
{
    if (mask == 0) mask = 0b111111111111;
    const auto inScale = [&] (int n) { return ((mask >> (((n - key) % 12 + 12) % 12)) & 1u) != 0; };
    // snap the source note into the scale first
    int base = midi;
    if (! inScale (base))
        for (int d = 1; d <= 6; ++d)
        {
            if (inScale (midi - d)) { base = midi - d; break; }
            if (inScale (midi + d)) { base = midi + d; break; }
        }
    int n = base, remaining = std::abs (steps);
    const int dir = steps >= 0 ? 1 : -1;
    while (remaining > 0)
    {
        n += dir;
        if (inScale (n)) --remaining;
        if (std::abs (n - base) > 24) break;
    }
    return n - midi;
}

void SignatureChain::processLead (float* x, int n) noexcept
{
    if (! b (p.on)) return;
    const auto order = getOrder();
    for (int slot : order)
    {
        if (slot == EQ && b (p.eqOn))
            eq.process (x, n, { Map::hpfHz (f (p.eqHpf)), Map::bipolarDb (f (p.eqLow), 9.0f), Map::mudHz (f (p.eqMudFreq)),
                                Map::bipolarDb (f (p.eqMud)), Map::resHz (f (p.eqResFreq)), Map::resCutDb (f (p.eqRes)),
                                Map::resQ (f (p.eqResQ)), Map::presHz (f (p.eqPresFreq)), Map::bipolarDb (f (p.eqPres)),
                                Map::bipolarDb (f (p.eqAir)) });
        else if (slot == Comp && b (p.compOn))
        {
            comp.process (x, n, { Map::threshDb (f (p.compThresh)), Map::ratio (f (p.compRatio)), Map::attackMs (f (p.compAttack)),
                                  Map::releaseMs (f (p.compRelease)), Map::makeupDb (f (p.compMakeup)) });
            compGainReduction.store (comp.gainReductionDb(), std::memory_order_relaxed);
        }
        else if (slot == Sat && b (p.satOn))
            sat.process (x, n, { (int) std::lround (f (p.satMode)), Map::driveDb (f (p.satDrive)), f (p.satTone), f (p.satMix) });
    }
    if (! b (p.compOn)) compGainReduction.store (0.0f, std::memory_order_relaxed);
}

void SignatureChain::processStereo (const float* lead, float* L, float* R, int n, const LayerContext& ctx) noexcept
{
    if (! b (p.on)) return;
    n = juce::jmin (n, maxBlock);
    std::fill_n (dlySend.data(), n, 0.0f);
    std::fill_n (verbSend.data(), n, 0.0f);

    bool anySolo = false;
    for (const auto& lp : p.layer) anySolo = anySolo || (b (lp.on) && b (lp.solo));
    const auto audible = [&] (int l) {
        const auto& lp = p.layer[(size_t) l];
        return b (lp.on) && ! b (lp.mute) && (! anySolo || b (lp.solo));
    };
    const float width = Map::width (f (p.width));

    // ---- lead bus (the main chain output already in L/R) ----
    {
        const auto& lp = p.layer[Lead];
        const float g = audible (Lead) ? Map::layerGain (f (lp.gain)) : 0.0f;
        const float pan = juce::jlimit (-1.0f, 1.0f, Map::pan (f (lp.pan)) * juce::jmin (1.0f, width));
        leadGainL.target = g * juce::jmin (1.0f, 1.0f - pan);
        leadGainR.target = g * juce::jmin (1.0f, 1.0f + pan);
        const float tone = Map::layerToneHz (f (lp.tone));
        if (std::abs (tone - leadLastTone) > 1.0f) { leadToneL.setLowPass (sr, juce::jmin (tone, (float) sr * 0.45f), 0.7071); leadToneR.setLowPass (sr, juce::jmin (tone, (float) sr * 0.45f), 0.7071); leadLastTone = tone; }
        const bool filt = tone < 19000.0f;
        const float vs = f (lp.verb) * g, ds = f (lp.dly) * g;
        float peak = 0;
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            if (filt) { l = leadToneL.process (l); r = leadToneR.process (r); }
            L[i] = l * leadGainL.next();
            R[i] = r * leadGainR.next();
            verbSend[(size_t) i] += lead[i] * vs;
            dlySend[(size_t) i] += lead[i] * ds;
            peak = juce::jmax (peak, std::abs (L[i]), std::abs (R[i]));
        }
        layerPeak[Lead].store (peak, std::memory_order_relaxed);
    }

    // ---- generated layers ----
    const bool voiced = ctx.leadHz > 40.0f;
    const float leadMidi = voiced ? 69.0f + 12.0f * std::log2 (ctx.leadHz / 440.0f) : 0.0f;
    const int note = (int) std::lround (leadMidi);
    lfoPhase += (double) n / sr * 0.13;
    lfoPhase -= std::floor (lfoPhase);
    static constexpr int kSteps[4] = { 2, 3, 4, 5 }; // 3rd, 4th, 5th, 6th as scale-degree steps

    for (int l = Double; l < kNumLayers; ++l)
    {
        auto& st = layers[(size_t) l];
        const auto& lp = p.layer[(size_t) l];
        const bool on = b (lp.on);
        const bool aud = audible (l);
        const float g = aud ? Map::layerGain (f (lp.gain)) : 0.0f;
        st.gain.target = g;
        if (! on && st.gain.value < 1e-5f) { layerPeak[(size_t) l].store (0.0f, std::memory_order_relaxed); continue; } // idle layer costs nothing

        float semis = 0.0f, delayMs = 0.0f;
        switch (l)
        {
            case Double: semis = 0.09f * (float) std::sin (juce::MathConstants<double>::twoPi * lfoPhase); delayMs = 22.0f; break;
            case HarmUp: semis = voiced ? (float) diatonicOffset (note, kSteps[juce::jlimit (0, 3, (int) std::lround (f (p.hupInterval)))], ctx.key, ctx.scaleMask) : 0.0f; break;
            case HarmDown: semis = voiced ? (float) diatonicOffset (note, -kSteps[juce::jlimit (0, 3, (int) std::lround (f (p.hdnInterval)))], ctx.key, ctx.scaleMask) : 0.0f; break;
            case OctUp: semis = 12.0f; break;
            case OctDown: semis = -12.0f; break;
            case Atmos: semis = 0.05f; delayMs = 45.0f; break;
            default: break;
        }
        omni::at::ShiftControl c;
        c.ratio = std::pow (2.0f, semis / 12.0f);
        c.periodSamples = voiced ? (float) (sr / ctx.leadHz) : 0.0f;
        c.f0Hz = ctx.leadHz;
        c.formantCorrection = true; // keep the singer's own formants on every generated layer
        c.formantFactor = 1.0f;
        st.shifter.process (lead, layerBuf.data(), n, c);
        const bool pair = l == Double;
        if (pair)
        {
            // second voice of the stereo double: opposite detune drift, different delay, panned to the other side
            omni::at::ShiftControl c2 = c;
            c2.ratio = std::pow (2.0f, -0.07f * (float) std::sin (juce::MathConstants<double>::twoPi * (lfoPhase + 0.31)) / 12.0f);
            st.shifter2.process (lead, layerBuf2.data(), n, c2);
        }

        const float tone = Map::layerToneHz (f (lp.tone)) * (l == Atmos ? 0.35f : 1.0f);
        if (std::abs (tone - st.lastTone) > 1.0f)
        {
            st.toneL.setLowPass (sr, juce::jmin (tone, (float) sr * 0.45f), 0.7071);
            st.toneR.setLowPass (sr, juce::jmin (tone, (float) sr * 0.45f), 0.7071);
            st.lastTone = tone;
        }
        // Double: the pan control sets the spread of the pair (both sides); other layers pan normally
        const float pan = juce::jlimit (-1.0f, 1.0f, (pair ? std::abs (Map::pan (f (lp.pan))) : Map::pan (f (lp.pan))) * width);
        const float th = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        st.panL.target = std::cos (th) * 1.41421356f;
        st.panR.target = std::sin (th) * 1.41421356f;
        const int dsamp = (int) (delayMs * 0.001 * sr);
        const int dsize = (int) st.delayLine.size();
        const float vs = f (lp.verb), ds = f (lp.dly);
        float peak = 0;
        for (int i = 0; i < n; ++i)
        {
            float v = layerBuf[(size_t) i];
            if (dsamp > 0)
            {
                st.delayLine[(size_t) st.dw] = v;
                v = st.delayLine[(size_t) ((st.dw - dsamp + dsize) % dsize)];
                st.dw = (st.dw + 1) % dsize;
            }
            const float lg = st.gain.next(), pl = st.panL.next(), pr = st.panR.next();
            v = st.toneL.process (v) * lg;
            if (pair)
            {
                st.delayLine2[(size_t) st.dw2] = layerBuf2[(size_t) i];
                float v2 = st.delayLine2[(size_t) ((st.dw2 - (int) (0.031 * sr) + dsize) % dsize)];
                st.dw2 = (st.dw2 + 1) % dsize;
                v2 = st.toneR.process (v2) * lg;
                L[i] += (v * pl + v2 * pr) * 0.7071f; // mirrored pan: voice 1 at +pan, voice 2 at -pan
                R[i] += (v * pr + v2 * pl) * 0.7071f;
                v = 0.5f * (v + v2);
            }
            else
            {
                L[i] += v * pl;
                R[i] += v * pr;
            }
            verbSend[(size_t) i] += v * vs;
            dlySend[(size_t) i] += v * ds;
            peak = juce::jmax (peak, std::abs (v));
        }
        layerPeak[(size_t) l].store (peak, std::memory_order_relaxed);
    }

    // ---- space: tempo-synced delay + reverb returns ----
    if (b (p.dlyOn))
    {
        const double beats = SigDelay::divisionBeats ((int) std::lround (f (p.dlyDiv)));
        const float seconds = (float) (beats * 60.0 / juce::jlimit (40.0, 300.0, ctx.bpm));
        delay.process (dlySend.data(), L, R, n, seconds, Map::feedback (f (p.dlyFeedback)), Map::dlyToneHz (f (p.dlyTone)),
                       b (p.dlyPingPong), f (p.dlyReturn));
    }
    if (b (p.verbOn))
        reverb.process (verbSend.data(), L, R, n, f (p.verbSize), f (p.verbDamp), juce::jlimit (0.0f, 1.0f, width * 0.5f + 0.25f),
                        Map::predelayMs (f (p.verbPredelay)), Map::verbToneHz (f (p.verbTone)), f (p.verbReturn));

    outGain.target = omni::dbToGain (Map::outDb (f (p.out)));
    for (int i = 0; i < n; ++i)
    {
        const float g = outGain.next();
        L[i] *= g;
        R[i] *= g;
    }
}
} // namespace omni::sig
