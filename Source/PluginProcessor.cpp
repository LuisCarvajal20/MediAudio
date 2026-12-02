#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
MediAudioProcessor::MediAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Entrada",   juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Salida",    juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Microfono", juce::AudioChannelSet::mono(),   true)),
      fft (fftOrder),
      window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann)
{
    for (auto& g : bandGain) g.store (0.0f);
    liveDb.fill (-120.0f);
    measuredDb.fill (-120.0f);
    targetDb.fill (-120.0f);
    livePow.fill (1.0e-12);
    fftData.assign ((size_t) fftSize * 2, 0.0f);
    ring.assign ((size_t) fftSize, 0.0f);
    pink[0].rng.setSeed (1234);
    pink[1].rng.setSeed (98765);
    startTimerHz (30);
}

MediAudioProcessor::~MediAudioProcessor()
{
    stopTimer();
}

//==============================================================================
bool MediAudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    if (l.getMainInputChannelSet()  != juce::AudioChannelSet::stereo()) return false;
    if (l.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;

    if (l.inputBuses.size() > 1)
    {
        const auto mic = l.getChannelSet (true, 1);
        if (! mic.isDisabled() && mic != juce::AudioChannelSet::mono())
            return false;
    }
    return true;
}

void MediAudioProcessor::prepareToPlay (double sr, int)
{
    sampleRate.store (sr);
    envCoef = 1.0f - std::exp (-1.0f / (0.05f * (float) sr));
    for (auto& a : zs1) a.fill (0.0);
    for (auto& a : zs2) a.fill (0.0);
    noiseEnv = 0.0f;
    coeffDirty.store (true);
}

//==============================================================================
void MediAudioProcessor::updateCoefficients()
{
    const double fs = sampleRate.load();
    constexpr double pi = 3.14159265358979323846;
    constexpr double q  = 4.3; // ~1/3 de octava

    for (int b = 0; b < numBands; ++b)
    {
        const double gDb = (double) bandGain[(size_t) b].load();
        auto& p = peaks[(size_t) b];
        const bool wasActive = p.active;
        p.active = std::abs (gDb) > 0.02 && (double) bandFreqs[(size_t) b] < 0.45 * fs;

        if (! p.active)
        {
            if (wasActive)
                for (int ch = 0; ch < 2; ++ch) { zs1[(size_t) ch][(size_t) b] = 0.0; zs2[(size_t) ch][(size_t) b] = 0.0; }
            continue;
        }

        const double A     = std::pow (10.0, gDb / 40.0);
        const double w0    = 2.0 * pi * (double) bandFreqs[(size_t) b] / fs;
        const double alpha = std::sin (w0) / (2.0 * q);
        const double cw    = std::cos (w0);
        const double a0    = 1.0 + alpha / A;

        p.b0 = (1.0 + alpha * A) / a0;
        p.b1 = (-2.0 * cw) / a0;
        p.b2 = (1.0 - alpha * A) / a0;
        p.a1 = (-2.0 * cw) / a0;
        p.a2 = (1.0 - alpha / A) / a0;
    }
}

void MediAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n     = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    if (n <= 0 || numCh <= 0) return;
    const int numMain = juce::jmin (2, numCh);

    // ---- 1) Señal que se analiza (micrófono o entrada principal) ----------
    int micCh = -1;
    if (getBusCount (true) > 1 && getBus (true, 1) != nullptr && getBus (true, 1)->isEnabled())
        micCh = getChannelIndexInProcessBlockBuffer (true, 1, 0);

    const bool useMic = (source.load() == 0) && micCh >= 0 && micCh < numCh;
    const float* in0 = buffer.getReadPointer (0);
    const float* in1 = numMain > 1 ? buffer.getReadPointer (1) : in0;
    const float* mic = useMic ? buffer.getReadPointer (micCh) : nullptr;

    auto sample = [&] (int i) -> float { return useMic ? mic[i] : 0.5f * (in0[i] + in1[i]); };

    double sumSq = 0.0;
    for (int i = 0; i < n; ++i) { const float s = sample (i); sumSq += (double) s * s; }
    micLevelDb.store ((float) (10.0 * std::log10 (sumSq / n + 1.0e-12)));

    int s1, c1, s2, c2;
    fifo.prepareToWrite (n, s1, c1, s2, c2);
    for (int i = 0; i < c1; ++i) fifoBuf[(size_t) (s1 + i)] = sample (i);
    for (int i = 0; i < c2; ++i) fifoBuf[(size_t) (s2 + i)] = sample (c1 + i);
    fifo.finishedWrite (c1 + c2);

    // ---- 2) Ruido rosa (sustituye a la señal con fundido suave) -----------
    float* out[2] = { buffer.getWritePointer (0), numMain > 1 ? buffer.getWritePointer (1) : nullptr };

    const float target = noiseOn.load() ? 1.0f : 0.0f;
    if (target > 0.0f || noiseEnv > 1.0e-4f)
    {
        const float gLin = juce::Decibels::decibelsToGain (noiseLevelDb.load()) * pinkNorm;
        for (int i = 0; i < n; ++i)
        {
            noiseEnv += (target - noiseEnv) * envCoef;
            for (int ch = 0; ch < numMain; ++ch)
                out[ch][i] = out[ch][i] * (1.0f - noiseEnv) + pink[(size_t) ch].next() * gLin * noiseEnv;
        }
    }

    // ---- 3) EQ gráfico de 31 bandas ---------------------------------------
    if (eqEnabled.load() && ! measuringFlag.load())
    {
        if (coeffDirty.exchange (false))
            updateCoefficients();

        for (int ch = 0; ch < numMain; ++ch)
        {
            float* d = out[ch];
            for (int b = 0; b < numBands; ++b)
            {
                const auto& p = peaks[(size_t) b];
                if (! p.active) continue;

                double z1 = zs1[(size_t) ch][(size_t) b];
                double z2 = zs2[(size_t) ch][(size_t) b];
                for (int i = 0; i < n; ++i)
                {
                    const double x = d[i];
                    const double y = p.b0 * x + z1;
                    z1 = p.b1 * x - p.a1 * y + z2;
                    z2 = p.b2 * x - p.a2 * y;
                    d[i] = (float) y;
                }
                zs1[(size_t) ch][(size_t) b] = z1;
                zs2[(size_t) ch][(size_t) b] = z2;
            }
        }
    }
    else if (coeffDirty.load())
    {
        // Mantiene los coeficientes al día aunque el EQ esté en bypass
        coeffDirty.store (false);
        updateCoefficients();
    }

    for (int ch = numMain; ch < numCh; ++ch)
        buffer.clear (ch, 0, n);
}

//==============================================================================
// Análisis (hilo de mensajes, 30 Hz)
void MediAudioProcessor::timerCallback()
{
    const int avail = fifo.getNumReady();
    if (avail <= 0) return;

    int s1, c1, s2, c2;
    fifo.prepareToRead (avail, s1, c1, s2, c2);
    auto push = [this] (const float* src, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            ring[(size_t) ringPos] = src[i];
            ringPos = (ringPos + 1) % fftSize;
        }
        sinceFrame += count;
    };
    if (c1 > 0) push (fifoBuf.data() + s1, c1);
    if (c2 > 0) push (fifoBuf.data() + s2, c2);
    fifo.finishedRead (c1 + c2);

    if (sinceFrame >= fftSize / 4)
    {
        const int n = sinceFrame;
        sinceFrame = 0;
        runFrame (n);
    }
}

void MediAudioProcessor::runFrame (int newSamples)
{
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
    std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);

    window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const double sr   = sampleRate.load();
    const double binW = sr / (double) fftSize;
    const double nyq  = 0.5 * sr;
    const double norm = 4.0 / (double) fftSize;           // sinusoide de amplitud A -> magnitud A
    const double edge = std::pow (2.0, 1.0 / 6.0);        // bordes de 1/3 de octava
    const int    maxBin = fftSize / 2 - 1;

    std::array<double, numBands> pw {};
    for (int b = 0; b < numBands; ++b)
    {
        const double fc = (double) bandFreqs[(size_t) b];
        const double lo = fc / edge;
        const double hi = juce::jmin (fc * edge, nyq);
        const int loBin = (int) std::ceil (lo / binW);
        const int hiBin = juce::jmin ((int) std::floor (hi / binW), maxBin);

        double mean = 0.0;
        if (hiBin >= loBin)
        {
            for (int k = loBin; k <= hiBin; ++k)
            {
                const double m = (double) fftData[(size_t) k] * norm;
                mean += m * m;
            }
            mean /= (double) (hiBin - loBin + 1);
        }
        else
        {
            const int k = juce::jlimit (1, maxBin, (int) std::lround (fc / binW));
            const double m = (double) fftData[(size_t) k] * norm;
            mean = m * m;
        }
        pw[(size_t) b] = mean * juce::jmax (1.0, (hi - lo) / binW);
    }

    for (int b = 0; b < numBands; ++b)
    {
        livePow[(size_t) b] = livePow[(size_t) b] * 0.75 + pw[(size_t) b] * 0.25;
        liveDb[(size_t) b]  = (float) (10.0 * std::log10 (livePow[(size_t) b] + 1.0e-12));
    }

    if (measuring)
    {
        measureElapsed += newSamples;
        if (measureElapsed > discardSeconds * sr)
        {
            for (int b = 0; b < numBands; ++b) accum[(size_t) b] += pw[(size_t) b];
            ++accumCount;
        }
        if (measureElapsed >= (discardSeconds + measureSeconds) * sr)
            finishMeasurement();
    }
}

//==============================================================================
void MediAudioProcessor::startMeasurement()
{
    accum.fill (0.0);
    accumCount = 0;
    measureElapsed = 0.0;
    measureFailed = false;
    measuring = true;
    measuringFlag.store (true);
    noiseOn.store (true);
}

void MediAudioProcessor::cancelMeasurement()
{
    measuring = false;
    measuringFlag.store (false);
    noiseOn.store (false);
}

float MediAudioProcessor::getMeasureProgress() const
{
    if (! measuring) return 0.0f;
    const double total = (discardSeconds + measureSeconds) * sampleRate.load();
    return (float) juce::jlimit (0.0, 1.0, measureElapsed / total);
}

void MediAudioProcessor::finishMeasurement()
{
    measuring = false;
    measuringFlag.store (false);
    noiseOn.store (false);

    if (accumCount <= 0) { measureFailed = true; return; }

    double avg = 0.0;
    for (int b = 0; b < numBands; ++b)
    {
        measuredDb[(size_t) b] = (float) (10.0 * std::log10 (accum[(size_t) b] / accumCount + 1.0e-12));
        if (b >= 8 && b <= 23) avg += measuredDb[(size_t) b];
    }
    avg /= 16.0;

    if (avg < -85.0)           // no llegó señal del micrófono
    {
        measureFailed = true;
        hasMeasurement = false;
        return;
    }

    hasMeasurement = true;
    applyCorrectionFromMeasurement();
}

void MediAudioProcessor::applyCorrectionFromMeasurement()
{
    if (! hasMeasurement) return;

    static constexpr float tilts[3] = { 0.0f, -0.5f, -1.0f };   // dB/octava respecto a 1 kHz
    const float tilt = tilts[juce::jlimit (0, 2, targetIdx.load())];

    std::array<float, numBands> off {};
    for (int b = 0; b < numBands; ++b)
        off[(size_t) b] = tilt * std::log2 (bandFreqs[(size_t) b] / 1000.0f);

    // Nivel de referencia: media 125 Hz - 4 kHz
    double ref = 0.0;
    for (int b = 8; b <= 23; ++b) ref += measuredDb[(size_t) b] - off[(size_t) b];
    ref /= 16.0;

    std::array<float, numBands> dev {};
    for (int b = 0; b < numBands; ++b)
    {
        targetDb[(size_t) b] = (float) ref + off[(size_t) b];
        dev[(size_t) b] = measuredDb[(size_t) b] - targetDb[(size_t) b];
    }

    const float k = strength.load();
    for (int b = 0; b < numBands; ++b)
    {
        const float prev = dev[(size_t) juce::jmax (0, b - 1)];
        const float next = dev[(size_t) juce::jmin (numBands - 1, b + 1)];
        const float smooth = 0.25f * prev + 0.5f * dev[(size_t) b] + 0.25f * next;

        float g = -smooth * k;
        g = juce::jlimit (maxCutDb, 4.0f, g);                    // no se rellenan nulos con más de +4 dB
        if (bandFreqs[(size_t) b] < 40.0f || bandFreqs[(size_t) b] > 12500.0f)
            g = juce::jmin (g, 0.0f);                            // en los extremos solo se corta
        bandGain[(size_t) b].store (std::round (g * 10.0f) / 10.0f);
    }
    coeffDirty.store (true);
}

void MediAudioProcessor::resetEq()
{
    for (auto& g : bandGain) g.store (0.0f);
    coeffDirty.store (true);
}

//==============================================================================
void MediAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("MediAudio");
    juce::StringArray g;
    for (auto& v : bandGain) g.add (juce::String (v.load(), 1));
    xml.setAttribute ("gains", g.joinIntoString (","));
    xml.setAttribute ("eq", (int) eqEnabled.load());
    xml.setAttribute ("noise", (double) noiseLevelDb.load());
    xml.setAttribute ("source", source.load());
    xml.setAttribute ("target", targetIdx.load());
    xml.setAttribute ("strength", (double) strength.load());
    copyXmlToBinary (xml, dest);
}

void MediAudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        if (! xml->hasTagName ("MediAudio")) return;
        auto g = juce::StringArray::fromTokens (xml->getStringAttribute ("gains"), ",", "");
        for (int i = 0; i < juce::jmin (g.size(), numBands); ++i)
            bandGain[(size_t) i].store (juce::jlimit (maxCutDb, maxBoostDb, g[i].getFloatValue()));

        eqEnabled.store (xml->getIntAttribute ("eq", 1) != 0);
        noiseLevelDb.store ((float) xml->getDoubleAttribute ("noise", -35.0));
        source.store (xml->getIntAttribute ("source", 0));
        targetIdx.store (xml->getIntAttribute ("target", 0));
        strength.store ((float) xml->getDoubleAttribute ("strength", 1.0));
        coeffDirty.store (true);
    }
}

juce::AudioProcessorEditor* MediAudioProcessor::createEditor()
{
    return new MediAudioEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MediAudioProcessor();
}
