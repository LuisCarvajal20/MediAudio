#include "PluginEditor.h"

using namespace medi;

namespace
{
    constexpr int N = MediAudioProcessor::numBands;

    float freqToX (float f, juce::Rectangle<float> r)
    {
        return r.getX() + r.getWidth() * std::log10 (f / 20.0f) / 3.0f;   // 20 Hz - 20 kHz
    }

    juce::Path smoothPath (const std::vector<juce::Point<float>>& pts)
    {
        juce::Path p;
        if (pts.size() < 3) return p;
        p.startNewSubPath (pts[0]);
        for (size_t i = 1; i + 1 < pts.size(); ++i)
            p.quadraticTo (pts[i], (pts[i] + pts[i + 1]) * 0.5f);
        p.lineTo (pts.back());
        return p;
    }

    void panelBox (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour accent = edge)
    {
        g.setColour (panel);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (accent.withAlpha (0.55f));
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 6.0f, 1.0f);
    }
}

//==============================================================================
MediAudioEditor::MediLookAndFeel::MediLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, bg);
    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1b2029));
    setColour (juce::ComboBox::outlineColourId, edge);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, muted);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1b2029));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, orange.withAlpha (0.35f));
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1f2530));
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);
    setColour (juce::Slider::trackColourId, orange);
    setColour (juce::Slider::backgroundColourId, juce::Colour (0xff222836));
    setColour (juce::Slider::thumbColourId, text);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff1b2029));
    setColour (juce::Slider::textBoxOutlineColourId, edge);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, green);
    setColour (juce::ToggleButton::tickDisabledColourId, muted);
}

//==============================================================================
MediAudioEditor::MediAudioEditor (MediAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), spectrum (p), eqView (p)
{
    setLookAndFeel (&laf);
    setSize (1000, 620);

    addAndMakeVisible (spectrum);
    addAndMakeVisible (eqView);

    sourceBox.addItem ("Micrófono (entrada 3 / sidechain)", 1);
    sourceBox.addItem ("Entrada principal (canales 1-2)", 2);
    sourceBox.setSelectedId (proc.source.load() + 1, juce::dontSendNotification);
    sourceBox.onChange = [this] { proc.source.store (sourceBox.getSelectedId() - 1); };
    addAndMakeVisible (sourceBox);

    noiseSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    noiseSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
    noiseSlider.setRange (-70.0, -18.0, 0.5);
    noiseSlider.setTextValueSuffix (" dB");
    noiseSlider.setValue (proc.noiseLevelDb.load(), juce::dontSendNotification);
    noiseSlider.onValueChange = [this] { proc.noiseLevelDb.store ((float) noiseSlider.getValue()); };
    addAndMakeVisible (noiseSlider);

    noiseButton.onClick = [this] { proc.noiseOn.store (! proc.noiseOn.load()); };
    addAndMakeVisible (noiseButton);

    measureButton.setColour (juce::TextButton::buttonColourId, orange);
    measureButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    measureButton.onClick = [this]
    {
        if (proc.isMeasuring()) proc.cancelMeasurement();
        else                    proc.startMeasurement();
    };
    addAndMakeVisible (measureButton);

    eqToggle.setToggleState (proc.eqEnabled.load(), juce::dontSendNotification);
    eqToggle.onClick = [this] { proc.eqEnabled.store (eqToggle.getToggleState()); };
    addAndMakeVisible (eqToggle);

    targetBox.addItem ("Plana", 1);
    targetBox.addItem ("Suave (-0,5 dB/oct)", 2);
    targetBox.addItem ("Cálida (-1 dB/oct)", 3);
    targetBox.setSelectedId (proc.targetIdx.load() + 1, juce::dontSendNotification);
    targetBox.onChange = [this]
    {
        proc.targetIdx.store (targetBox.getSelectedId() - 1);
        proc.applyCorrectionFromMeasurement();
    };
    addAndMakeVisible (targetBox);

    strengthSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    strengthSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 22);
    strengthSlider.setRange (0.0, 100.0, 5.0);
    strengthSlider.setTextValueSuffix (" %");
    strengthSlider.setValue (proc.strength.load() * 100.0, juce::dontSendNotification);
    strengthSlider.onValueChange = [this]
    {
        proc.strength.store ((float) strengthSlider.getValue() / 100.0f);
        proc.applyCorrectionFromMeasurement();
    };
    addAndMakeVisible (strengthSlider);

    resetButton.onClick = [this] { proc.resetEq(); };
    addAndMakeVisible (resetButton);

    startTimerHz (25);
}

MediAudioEditor::~MediAudioEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void MediAudioEditor::resized()
{
    auto r = getLocalBounds().reduced (10);
    r.removeFromTop (38);                                   // cabecera

    sidebar = r.removeFromRight (220);
    r.removeFromRight (10);

    auto top = r.removeFromTop (82);
    inputPanel  = top.removeFromLeft ((top.getWidth() - 8) / 2);
    top.removeFromLeft (8);
    outputPanel = top;
    r.removeFromTop (8);

    spectrum.setBounds (r.removeFromTop (262));
    r.removeFromTop (8);
    eqView.setBounds (r);

    sourceBox.setBounds (inputPanel.getX() + 10, inputPanel.getY() + 26, inputPanel.getWidth() - 20, 24);

    auto o = outputPanel.reduced (10);
    o.removeFromTop (24);
    noiseButton.setBounds (o.removeFromRight (104).withHeight (26));
    o.removeFromRight (8);
    noiseSlider.setBounds (o.withHeight (26));

    auto s = sidebar.reduced (12);
    measureButton.setBounds (s.getX(), s.getY(), s.getWidth(), 48);
    eqToggle.setBounds (s.getX(), sidebar.getY() + 236, s.getWidth(), 24);
    targetBox.setBounds (s.getX(), sidebar.getY() + 288, s.getWidth(), 24);
    strengthSlider.setBounds (s.getX(), sidebar.getY() + 342, s.getWidth(), 24);
    resetButton.setBounds (s.getX(), sidebar.getY() + 380, s.getWidth(), 28);
}

void MediAudioEditor::timerCallback()
{
    const float lvl = proc.micLevelDb.load();
    shownLevel = lvl > shownLevel ? lvl : juce::jmax (lvl, shownLevel - 1.5f);
    roomLevel  = roomLevel * 0.93f + lvl * 0.07f;

    const bool meas = proc.isMeasuring();
    if (meas)
        measureButton.setButtonText ("Midiendo… " + juce::String ((int) (proc.getMeasureProgress() * 100.0f))
                                     + " %  (cancelar)");
    else
        measureButton.setButtonText ("Medir la sala");

    noiseButton.setButtonText (proc.noiseOn.load() ? "Detener" : "Ruido rosa");
    noiseButton.setEnabled (! meas);
    repaint();
}

//==============================================================================
void MediAudioEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    // ---- cabecera ----
    g.setColour (orange);
    g.fillEllipse (14.0f, 10.0f, 26.0f, 26.0f);
    g.setColour (juce::Colours::black);
    g.setFont (font (16.0f, true));
    g.drawText ("M", juce::Rectangle<float> (14.0f, 10.0f, 26.0f, 26.0f), juce::Justification::centred);
    g.setColour (text);
    g.setFont (font (18.0f, true));
    g.drawText ("MediAudio", 48, 8, 160, 30, juce::Justification::centredLeft);
    g.setColour (muted);
    g.setFont (font (12.0f));
    g.drawText ("Afinación de sala · RTA 1/3 de octava + EQ gráfico de 31 bandas", 190, 8, 560, 30,
                juce::Justification::centredLeft);

    // ---- panel de entrada ----
    panelBox (g, inputPanel, green);
    g.setColour (green);
    g.setFont (font (11.0f, true));
    g.drawText ("ENTRADA  —  LO QUE MIDE EL MICRÓFONO", inputPanel.getX() + 10, inputPanel.getY() + 5, 340, 18,
                juce::Justification::centredLeft);

    auto meter = juce::Rectangle<float> ((float) inputPanel.getX() + 10.0f, (float) inputPanel.getBottom() - 20.0f,
                                         (float) inputPanel.getWidth() - 20.0f, 8.0f);
    g.setColour (juce::Colour (0xff0a0c10));
    g.fillRoundedRectangle (meter, 3.0f);
    const float frac = juce::jlimit (0.0f, 1.0f, (shownLevel + 80.0f) / 80.0f);
    juce::ColourGradient grad (green, meter.getX(), 0.0f, red, meter.getRight(), 0.0f, false);
    grad.addColour (0.78, yellow);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * frac), 3.0f);

    // ---- panel de salida ----
    panelBox (g, outputPanel, pink);
    g.setColour (pink);
    g.setFont (font (11.0f, true));
    g.drawText ("SALIDA  —  RUIDO ROSA HACIA EL PA", outputPanel.getX() + 10, outputPanel.getY() + 5, 340, 18,
                juce::Justification::centredLeft);
    g.setColour (muted);
    g.setFont (font (10.5f));
    g.drawText ("Nivel del ruido (dBFS RMS). Empieza bajo y sube poco a poco.", outputPanel.getX() + 10,
                outputPanel.getBottom() - 22, outputPanel.getWidth() - 20, 16, juce::Justification::centredLeft);

    // ---- barra lateral ----
    panelBox (g, sidebar);
    auto s = sidebar.reduced (12);

    // progreso / estado de la medición
    {
        auto pr = juce::Rectangle<float> ((float) s.getX(), (float) sidebar.getY() + 68.0f, (float) s.getWidth(), 6.0f);
        g.setColour (juce::Colour (0xff222836));
        g.fillRoundedRectangle (pr, 3.0f);
        if (proc.isMeasuring())
        {
            g.setColour (orange);
            g.fillRoundedRectangle (pr.withWidth (pr.getWidth() * proc.getMeasureProgress()), 3.0f);
        }
        g.setFont (font (11.0f));
        if (proc.measureFailed)
        {
            g.setColour (red);
            g.drawFittedText ("No llega señal del micrófono. Revisa el envío al canal 3 y que Reaper esté en Play.",
                              s.getX(), sidebar.getY() + 78, s.getWidth(), 30, juce::Justification::topLeft, 3);
        }
        else if (proc.hasMeasurement && ! proc.isMeasuring())
        {
            g.setColour (green);
            g.drawText ("Medición aplicada al EQ", s.getX(), sidebar.getY() + 78, s.getWidth(), 16,
                        juce::Justification::centredLeft);
        }
    }

    // nivel de la sala
    g.setColour (muted);
    g.setFont (font (11.0f, true));
    g.drawText ("NIVEL DE LA SALA", s.getX(), sidebar.getY() + 120, s.getWidth(), 16, juce::Justification::centredLeft);

    g.setColour (orange);
    g.setFont (font (38.0f, true));
    g.drawText (juce::String (roomLevel, 1), s.getX(), sidebar.getY() + 138, 130, 44, juce::Justification::centredLeft);
    g.setColour (muted);
    g.setFont (font (13.0f));
    g.drawText ("dBFS", s.getX() + 128, sidebar.getY() + 152, 60, 24, juce::Justification::centredLeft);

    juce::String msg; juce::Colour mc = muted;
    if (roomLevel < -50.0f)      { msg = "Nivel bajo: sube la ganancia del micro"; mc = yellow; }
    else if (roomLevel > -8.0f)  { msg = "Demasiado alto: baja la ganancia";       mc = red;    }
    else                         { msg = "Nivel correcto";                         mc = ok;     }
    g.setColour (mc);
    g.setFont (font (11.5f));
    g.drawText (msg, s.getX(), sidebar.getY() + 184, s.getWidth(), 16, juce::Justification::centredLeft);

    g.setColour (edge);
    g.drawHorizontalLine (sidebar.getY() + 212, (float) s.getX(), (float) s.getRight());

    g.setColour (muted);
    g.setFont (font (11.0f, true));
    g.drawText ("CORRECCIÓN", s.getX(), sidebar.getY() + 216, s.getWidth(), 16, juce::Justification::centredLeft);
    g.setFont (font (11.0f));
    g.drawText ("Curva objetivo", s.getX(), sidebar.getY() + 270, s.getWidth(), 16, juce::Justification::centredLeft);
    g.drawText ("Intensidad de la corrección", s.getX(), sidebar.getY() + 324, s.getWidth(), 16,
                juce::Justification::centredLeft);

    g.setColour (muted.withAlpha (0.85f));
    g.setFont (font (10.5f));
    g.drawFittedText ("1. Envía el micro de medición al canal 3 de la pista de MediAudio.\n"
                      "2. Pulsa Play en Reaper y luego «Medir la sala».\n"
                      "3. La corrección se aplica sola al EQ. Con «Ruido rosa» puedes comprobar el resultado.",
                      s.getX(), sidebar.getY() + 424, s.getWidth(), 128, juce::Justification::topLeft, 9);
}

//==============================================================================
void MediAudioEditor::SpectrumView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (b, 6.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (b.reduced (0.5f), 6.0f, 1.0f);

    auto plot = b.withTrimmedLeft (36).withTrimmedBottom (20).withTrimmedTop (24).withTrimmedRight (10);
    constexpr float dbMin = -100.0f, dbMax = -10.0f;
    auto dbToY = [&] (float db)
    {
        return juce::jmap (juce::jlimit (dbMin, dbMax, db), dbMin, dbMax, plot.getBottom(), plot.getY());
    };

    // zonas del espectro
    struct Region { const char* name; float f0, f1; };
    const Region regions[] = { { "Sub-graves", 20, 60 }, { "Graves", 60, 250 }, { "Medios", 250, 2000 },
                               { "Presencia", 2000, 6000 }, { "Agudos", 6000, 20000 } };
    g.setFont (font (11.0f, true));
    for (auto& rg : regions)
    {
        const float x0 = freqToX (rg.f0, plot), x1 = freqToX (rg.f1, plot);
        g.setColour (muted);
        g.drawText (rg.name, juce::Rectangle<float> (x0, b.getY() + 4, x1 - x0, 16), juce::Justification::centred);
        if (rg.f0 > 20.0f)
        {
            g.setColour (edge);
            g.drawVerticalLine ((int) x0, plot.getY() - 6.0f, plot.getBottom());
        }
    }

    // rejilla
    g.setFont (font (10.0f));
    for (int db = -90; db <= -10; db += 10)
    {
        const float y = dbToY ((float) db);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (muted);
        g.drawText (juce::String (db), juce::Rectangle<float> (b.getX() + 2, y - 7, 30, 14), juce::Justification::centredRight);
    }
    const struct { float f; const char* t; } fl[] = { { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" },
                                                      { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } };
    for (auto& f : fl)
    {
        const float x = freqToX (f.f, plot);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        g.setColour (muted);
        g.drawText (f.t, juce::Rectangle<float> (x - 20, plot.getBottom() + 3, 40, 14), juce::Justification::centred);
    }

    g.saveState();
    g.reduceClipRegion (plot.toNearestInt());

    auto points = [&] (const std::array<float, N>& v)
    {
        std::vector<juce::Point<float>> pts;
        for (int i = 0; i < N; ++i)
            pts.push_back ({ freqToX (MediAudioProcessor::bandFreqs[(size_t) i], plot), dbToY (v[(size_t) i]) });
        return pts;
    };

    // objetivo y medición
    if (proc.hasMeasurement)
    {
        g.setColour (ok.withAlpha (0.9f));
        g.strokePath (smoothPath (points (proc.targetDb)), juce::PathStrokeType (1.4f));
        g.setColour (purple);
        g.strokePath (smoothPath (points (proc.measuredDb)), juce::PathStrokeType (1.8f));
    }

    // espectro en vivo
    auto live = points (proc.liveDb);
    auto line = smoothPath (live);
    auto area = line;
    area.lineTo (live.back().x, plot.getBottom());
    area.lineTo (live.front().x, plot.getBottom());
    area.closeSubPath();
    juce::ColourGradient fill (cyan.withAlpha (0.55f), 0.0f, plot.getY(), cyan.withAlpha (0.05f), 0.0f, plot.getBottom(), false);
    g.setGradientFill (fill);
    g.fillPath (area);
    g.setColour (cyan);
    g.strokePath (line, juce::PathStrokeType (1.6f));
    g.restoreState();

    // leyenda
    float lx = plot.getRight() - 230.0f;
    const float ly = plot.getBottom() - 18.0f;
    auto legend = [&] (juce::Colour c, const char* t, float w)
    {
        g.setColour (c);
        g.fillRect (lx, ly + 5.0f, 12.0f, 3.0f);
        g.setColour (muted);
        g.setFont (font (10.5f));
        g.drawText (t, juce::Rectangle<float> (lx + 16.0f, ly, w, 14.0f), juce::Justification::centredLeft);
        lx += w + 20.0f;
    };
    legend (cyan, "Ahora", 40.0f);
    legend (purple, "Medición", 56.0f);
    legend (ok, "Objetivo", 52.0f);
}

//==============================================================================
juce::Rectangle<float> MediAudioEditor::EqView::plotArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (36).withTrimmedBottom (20).withTrimmedTop (24).withTrimmedRight (10);
}

void MediAudioEditor::EqView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (b, 6.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (b.reduced (0.5f), 6.0f, 1.0f);

    g.setColour (muted);
    g.setFont (font (11.0f, true));
    g.drawText ("ECUALIZADOR GRÁFICO  ·  arrastra las barras · doble clic = 0 dB", 12, 4, 480, 16, juce::Justification::centredLeft);

    auto plot = plotArea();
    const float y0 = plot.getCentreY();
    const float half = plot.getHeight() * 0.5f;
    const bool on = proc.eqEnabled.load();

    g.setFont (font (10.0f));
    for (int db = -12; db <= 12; db += 6)
    {
        const float y = y0 - (float) db / 12.0f * half;
        g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.18f : 0.06f));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (muted);
        g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (b.getX() + 2, y - 7, 30, 14),
                    juce::Justification::centredRight);
    }

    const float bw = plot.getWidth() / (float) N;
    const int labelled[] = { 2, 5, 8, 11, 14, 17, 20, 23, 26, 29 };
    for (int i = 0; i < N; ++i)
    {
        const float gain = proc.bandGain[(size_t) i].load();
        const float cx = plot.getX() + bw * ((float) i + 0.5f);
        const float y = y0 - gain / 12.0f * half;
        auto bar = juce::Rectangle<float> (cx - bw * 0.36f, juce::jmin (y, y0), bw * 0.72f, std::max (2.0f, std::abs (y - y0)));

        auto c = std::abs (gain) < 0.05f ? muted.withAlpha (0.5f) : (gain < 0.0f ? red : ok);
        g.setColour (on ? c : c.withAlpha (0.3f));
        g.fillRoundedRectangle (bar, 2.0f);

        if (std::abs (gain) >= 1.0f)
        {
            g.setColour (on ? text : muted);
            g.setFont (font (9.5f));
            const float ty = gain > 0 ? bar.getY() - 13.0f : bar.getBottom() + 1.0f;
            g.drawText (juce::String (gain, 1), juce::Rectangle<float> (cx - 18, ty, 36, 12), juce::Justification::centred);
        }
    }

    g.setColour (muted);
    g.setFont (font (10.0f));
    for (int i : labelled)
    {
        const float f = MediAudioProcessor::bandFreqs[(size_t) i];
        const juce::String t = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k"
                                            : juce::String (f, f == 31.5f ? 1 : 0);
        g.drawText (t, juce::Rectangle<float> (plot.getX() + bw * ((float) i + 0.5f) - 22, plot.getBottom() + 3, 44, 14),
                    juce::Justification::centred);
    }
}

void MediAudioEditor::EqView::setFromMouse (juce::Point<float> pos, bool)
{
    auto plot = plotArea();
    const float bw = plot.getWidth() / (float) N;
    const int band = juce::jlimit (0, N - 1, (int) ((pos.x - plot.getX()) / bw));
    const float gain = (plot.getCentreY() - pos.y) / (plot.getHeight() * 0.5f) * 12.0f;
    const float g = std::round (juce::jlimit (MediAudioProcessor::maxCutDb, MediAudioProcessor::maxBoostDb, gain) * 10.0f) / 10.0f;
    proc.bandGain[(size_t) band].store (std::abs (g) < 0.15f ? 0.0f : g);
    proc.coeffDirty.store (true);
}

void MediAudioEditor::EqView::mouseDoubleClick (const juce::MouseEvent& e)
{
    auto plot = plotArea();
    const float bw = plot.getWidth() / (float) N;
    const int band = juce::jlimit (0, N - 1, (int) ((e.position.x - plot.getX()) / bw));
    proc.bandGain[(size_t) band].store (0.0f);
    proc.coeffDirty.store (true);
}
