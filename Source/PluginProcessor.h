#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <vector>

//==============================================================================
// MediAudio: analizador de sala (RTA 1/3 de octava) + ruido rosa + EQ gráfico
// de 31 bandas con corrección automática a partir de una medición.
//==============================================================================
class MediAudioProcessor : public juce::AudioProcessor,
                           private juce::Timer
{
public:
    static constexpr int   numBands = 31;
    static constexpr int   fftOrder = 14;
    static constexpr int   fftSize  = 1 << fftOrder;
    static constexpr float maxCutDb = -12.0f;
    static constexpr float maxBoostDb = 12.0f;

    static constexpr std::array<float, numBands> bandFreqs {
        20.f, 25.f, 31.5f, 40.f, 50.f, 63.f, 80.f, 100.f, 125.f, 160.f, 200.f,
        250.f, 315.f, 400.f, 500.f, 630.f, 800.f, 1000.f, 1250.f, 1600.f, 2000.f,
        2500.f, 3150.f, 4000.f, 5000.f, 6300.f, 8000.f, 10000.f, 12500.f, 16000.f, 20000.f };

    MediAudioProcessor();
    ~MediAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MediAudio"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==========================================================================
    // Estado compartido (hilo de audio <-> interfaz)
    std::array<std::atomic<float>, numBands> bandGain;   // dB por banda
    std::atomic<bool>  coeffDirty { true };
    std::atomic<bool>  eqEnabled  { true };
    std::atomic<bool>  noiseOn    { false };
    std::atomic<float> noiseLevelDb { -35.0f };           // dBFS RMS
    std::atomic<int>   source     { 0 };                  // 0 = micrófono (canal 3), 1 = entrada principal
    std::atomic<int>   targetIdx  { 0 };                  // 0 plana, 1 suave, 2 cálida
    std::atomic<float> strength   { 1.0f };               // 0..1
    std::atomic<float> micLevelDb { -120.0f };            // RMS por bloque

    // Datos de análisis (solo hilo de mensajes / interfaz)
    std::array<float, numBands> liveDb, measuredDb, targetDb;
    bool hasMeasurement = false;
    bool measureFailed  = false;

    void  startMeasurement();
    void  cancelMeasurement();
    bool  isMeasuring() const { return measuring; }
    float getMeasureProgress() const;
    void  applyCorrectionFromMeasurement();
    void  resetEq();

    static constexpr double discardSeconds = 1.5;
    static constexpr double measureSeconds = 10.0;

private:
    void timerCallback() override;
    void runFrame (int newSamples);
    void finishMeasurement();
    void updateCoefficients();

    //==========================================================================
    // EQ gráfico (biquads RBJ "peaking", en doble precisión)
    struct Peak { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; bool active = false; };
    std::array<Peak, numBands> peaks;
    std::array<std::array<double, numBands>, 2> zs1 {}, zs2 {};

    // Ruido rosa (Paul Kellet) con semilla independiente por canal
    struct Pink
    {
        float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
        juce::Random rng;
        float next()
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;
            b0 = 0.99886f * b0 + w * 0.0555179f;
            b1 = 0.99332f * b1 + w * 0.0750759f;
            b2 = 0.96900f * b2 + w * 0.1538520f;
            b3 = 0.86650f * b3 + w * 0.3104856f;
            b4 = 0.55000f * b4 + w * 0.5329522f;
            b5 = -0.7616f * b5 - w * 0.0168980f;
            const float p = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
            b6 = w * 0.115926f;
            return p;
        }
    };
    std::array<Pink, 2> pink;
    static constexpr float pinkNorm = 0.5696f;   // lleva el RMS del generador a 1.0 (0 dBFS RMS)
    float noiseEnv = 0.0f, envCoef = 0.001f;

    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<bool>   measuringFlag { false };   // el EQ se omite mientras se mide

    // FIFO audio -> análisis
    juce::AbstractFifo fifo { 65536 };
    std::array<float, 65536> fifoBuf {};

    // Análisis FFT
    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
    std::vector<float> fftData, ring;
    int ringPos = 0, sinceFrame = 0;
    std::array<double, numBands> livePow;
    std::array<double, numBands> accum {};
    int    accumCount = 0;
    double measureElapsed = 0.0;
    bool   measuring = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MediAudioProcessor)
};
