#include "PluginEditor.h"
#include <algorithm>

namespace
{
    constexpr float W = 1280.0f;
    bool isBlackKey (int n) { const int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
}

Rectangle<float> CBEditor::denorm (Rectangle<float> n) const
{
    return Rectangle<float> (n.getX() * W, n.getY() * designH, n.getWidth() * W, n.getHeight() * designH);
}

// Frameless, transparent window shaped by the skin artwork (per-pixel alpha). Drag it
// anywhere, mouse wheel resizes it, right-click closes it. It draws the same live skin.
class CBEditor::PopOut : public Component
{
public:
    explicit PopOut (CBEditor& e) : ed (e)
    {
        setOpaque (false);
        const float s = jmin (0.75f, 700.0f / ed.designH);
        setSize (roundToInt (W * s), roundToInt (ed.designH * s));
        addToDesktop (ComponentPeer::windowAppearsOnTaskbar | ComponentPeer::windowIsSemiTransparent);
        setTopLeftPosition (60, 60);
        setVisible (true);
        toFront (false);
    }

    void paint (Graphics& g) override { ed.paintContent (g, (float) getWidth() / W, true); }

    void mouseDown (const MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown()) { ed.togglePopOut(); return; }
        if (! ed.handleClick (e.position / ((float) getWidth() / W)))
            dragger.startDraggingComponent (this, e);
    }
    void mouseDrag (const MouseEvent& e) override { dragger.dragComponent (this, e, nullptr); }

    void mouseWheelMove (const MouseEvent&, const MouseWheelDetails& d) override
    {
        const float f = d.deltaY > 0.0f ? 1.06f : 1.0f / 1.06f;
        const int w = jlimit (300, 1900, roundToInt ((float) getWidth() * f));
        setSize (w, roundToInt ((float) w * ed.designH / W));
    }

private:
    CBEditor& ed;
    ComponentDragger dragger;
};

CBEditor::~CBEditor() { stopTimer(); }

void CBEditor::togglePopOut()
{
    if (popOut != nullptr)
    {
        Component::SafePointer<CBEditor> sp (this);          // never delete a window inside its own click
        MessageManager::callAsync ([sp] { if (sp != nullptr) sp->popOut.reset(); });
    }
    else
        popOut.reset (new PopOut (*this));
}

void CBEditor::applyAspect()
{
    constrainer.setFixedAspectRatio ((double) (W / designH));
    constrainer.setSizeLimits (400, roundToInt (400.0f * designH / W), 1920, roundToInt (1920.0f * designH / W));
    const float area = (float) getWidth() * (float) getHeight();
    const int w = jmin (roundToInt (std::sqrt (area * W / designH)), roundToInt (780.0f * W / designH));
    setSize (w, roundToInt ((float) w * designH / W));
}

CBEditor::CBEditor (CBProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    screenScale = jlimit (0.8f, 1.05f, proc.screenScale.load());

    const File packRoot = File::getSpecialLocation (File::userDocumentsDirectory)
                              .getChildFile ("ChicagoBeatsVisualizer").getChildFile ("skinpacks");
    packRoot.findChildFiles (packDirs, File::findDirectories, false, "*");
    std::sort (packDirs.begin(), packDirs.end(),
               [] (const File& a, const File& b) { return a.getFileName() < b.getFileName(); });
    for (int i = 0; i < packDirs.size() && ! packMode; ++i)
        if (loadPack (packDirs[i])) { packIndex = i; packMode = true; }

    layout();
    for (int i = 0; i < numCols; ++i) resetCol (i, true);

    skinFolder = File::getSpecialLocation (File::userDocumentsDirectory)
                    .getChildFile ("ChicagoBeatsVisualizer").getChildFile ("skins");
    skinFolder.createDirectory();
    loadSkinList();
    if (! packMode && skins.size() > 0) stepSkin (1);

    constrainer.setFixedAspectRatio ((double) (W / designH));
    constrainer.setSizeLimits (400, roundToInt (400.0f * designH / W), 1920, roundToInt (1920.0f * designH / W));
    setConstrainer (&constrainer);
    setResizable (true, true);                       // bottom-right drag handle

    const int w = roundToInt (jmin (W * jlimit (0.5f, 1.5f, proc.uiScale.load()), 780.0f * W / designH));
    setSize (w, roundToInt ((float) w * designH / W));
    startTimerHz (30);
}

void CBEditor::resized()
{
    scale = (float) getWidth() / W;
    proc.uiScale = scale;
}

// Positions the visualizer screen, the control strip under it and the keyboard.
// The screen is anchored at the top centre; the strip and keys follow its bottom edge.
void CBEditor::layout()
{
    if (packMode)                                   // everything comes from skin.json
    {
        canvas        = denorm (pack.screen);
        btnOn         = denorm (pack.on);    btnOff  = denorm (pack.off);
        btnRew        = denorm (pack.rew);   btnFf   = denorm (pack.ff);
        btnPrev       = denorm (pack.prev);  btnNext = denorm (pack.next);
        btnDice       = denorm (pack.dice);
        btnMinus      = denorm (pack.minus); btnPlus = denorm (pack.plus);
        btnScaleMinus = btnScalePlus = Rectangle<float>();
        chipMatrix = Rectangle<float> (10.0f, 10.0f,  58.0f, 18.0f);      // vertical stack in the corner
        chipStars  = Rectangle<float> (10.0f, 32.0f,  58.0f, 18.0f);
        chipCar    = Rectangle<float> (10.0f, 54.0f,  58.0f, 18.0f);
        chipWarp   = Rectangle<float> (10.0f, 76.0f,  58.0f, 18.0f);
        chipFit    = Rectangle<float> (10.0f, 98.0f,  58.0f, 18.0f);
        chipPop    = Rectangle<float> (10.0f, 120.0f, 58.0f, 18.0f);
        return;
    }

    const float cw = 880.0f * screenScale, ch = 495.0f * screenScale;      // exactly 16:9, so a 16:9 picture fits with no bars and no crop
    canvas = Rectangle<float> (W * 0.5f - cw * 0.5f, 22.0f, cw, ch);

    stripY = canvas.getBottom() + 14.0f;
    kbY    = stripY + 56.0f;
    kbH    = jlimit (30.0f, 110.0f, designH - kbY - 8.0f);
    strip  = Rectangle<float> (canvas.getX(), stripY, cw, 50.0f);

    const float widths[7] = { 96.0f, 80.0f, 90.0f, 64.0f, 34.0f, 64.0f, 64.0f };
    float total = 0.0f;
    for (float w : widths) total += w;
    const float gap = (cw - total) / 8.0f;
    float x = canvas.getX() + gap;
    for (int i = 0; i < 7; ++i)
    {
        grp[i] = Rectangle<float> (x, stripY, widths[i], 50.0f);
        x += widths[i] + gap;
    }

    const float by = stripY + 17.0f, bh = 26.0f;
    btnOn         = Rectangle<float> (grp[0].getX(),          by, 46.0f, bh);
    btnOff        = Rectangle<float> (grp[0].getX() + 50.0f,  by, 46.0f, bh);
    rMeter        = Rectangle<float> (grp[1].getX(),          by, 80.0f, bh);
    rSpec         = Rectangle<float> (grp[2].getX(),          by, 90.0f, bh);
    btnPrev       = Rectangle<float> (grp[3].getX(),          by, 30.0f, bh);
    btnNext       = Rectangle<float> (grp[3].getX() + 34.0f,  by, 30.0f, bh);
    btnDice       = Rectangle<float> (grp[4].getX() + 3.0f,   by - 1.0f, 28.0f, 28.0f);
    btnMinus      = Rectangle<float> (grp[5].getX(),          by, 30.0f, bh);
    btnPlus       = Rectangle<float> (grp[5].getX() + 34.0f,  by, 30.0f, bh);
    btnScaleMinus = Rectangle<float> (grp[6].getX(),          by, 30.0f, bh);
    btnScalePlus  = Rectangle<float> (grp[6].getX() + 34.0f,  by, 30.0f, bh);

    const float cx = canvas.getX() + 14.0f, cy = canvas.getY() + 12.0f;
    chipMatrix = Rectangle<float> (cx,           cy, 58.0f, 18.0f);
    chipStars  = Rectangle<float> (cx + 62.0f,   cy, 58.0f, 18.0f);
    chipCar    = Rectangle<float> (cx + 124.0f,  cy, 58.0f, 18.0f);
    chipWarp   = Rectangle<float> (cx + 186.0f,  cy, 58.0f, 18.0f);
    chipFit    = Rectangle<float> (cx + 248.0f,  cy, 58.0f, 18.0f);
    chipPop    = Rectangle<float> (cx + 310.0f,  cy, 58.0f, 18.0f);
}

bool CBEditor::loadPack (const File& dir)
{
    const Image art = ImageFileFormat::loadFrom (dir.getChildFile ("skin.png"));
    const var j = JSON::parse (dir.getChildFile ("skin.json"));
    if (! art.isValid() || ! j.isObject()) return false;

    auto rect = [] (const var& a) -> Rectangle<float>
    {
        if (auto* arr = a.getArray())
            if (arr->size() >= 4)
                return Rectangle<float> ((float) (*arr)[0], (float) (*arr)[1], (float) (*arr)[2], (float) (*arr)[3]);
        return Rectangle<float>();
    };

    Pack p;
    p.name = dir.getFileName();
    p.art = art;
    p.screen = rect (j["screen"]);
    p.meter = rect (j["meter"]);
    p.spectrum = rect (j["spectrum"]);
    p.radiusTop = (float) j.getProperty ("radiusTop", var (0.0));
    const var b = j["buttons"];
    p.on = rect (b["on"]);       p.off = rect (b["off"]);
    p.rew = rect (b["rew"]);     p.play = rect (b["play"]);   p.ff = rect (b["ff"]);
    p.prev = rect (b["prev"]);   p.next = rect (b["next"]);
    p.dice = rect (b["dice"]);   p.minus = rect (b["minus"]); p.plus = rect (b["plus"]);
    if (auto* ws = j["woofers"].getArray())
        for (auto& w : *ws)
            if (auto* a = w.getArray())
                if (a->size() >= 3)
                {
                    Pack::Woofer f;
                    f.x = (float) (*a)[0];  f.y = (float) (*a)[1];  f.r = (float) (*a)[2];
                    p.woofers.add (f);
                }

    if (p.screen.isEmpty()) return false;
    pack = p;
    designH = W * (float) art.getHeight() / (float) art.getWidth();
    return true;
}

void CBEditor::stepPack (int dir)                // the two SKIN MODE thumbnails
{
    if (packDirs.isEmpty()) return;
    for (int tries = 0; tries < packDirs.size(); ++tries)
    {
        packIndex = (packIndex + dir + packDirs.size()) % packDirs.size();
        if (loadPack (packDirs[packIndex])) break;
    }
    layout();
    applyAspect();
    for (int i = 0; i < numCols; ++i) resetCol (i, true);
}

void CBEditor::stepPicture (int dir)             // rewind / fast-forward: pictures shown inside the screen
{
    loadSkinList();
    const int n = skins.size();
    if (n == 0) { skin = Image(); skinIndex = -1; return; }
    skinIndex += dir;
    if (skinIndex < -1) skinIndex = n - 1;
    if (skinIndex >= n) skinIndex = -1;
    skin = skinIndex >= 0 ? ImageFileFormat::loadFrom (skins[skinIndex]) : Image();
}

void CBEditor::stepSize (float factor)           // the  -  /  +  buttons: whole plugin window
{
    const int w = jlimit (400, 1920, roundToInt (getWidth() * factor));
    setSize (w, roundToInt ((float) w * designH / W));
}

void CBEditor::stepScreen (float delta)          // the screen  -  /  +  buttons: visualizer only
{
    screenScale = jlimit (0.8f, 1.05f, screenScale + delta);
    proc.screenScale = screenScale;
    layout();
}

void CBEditor::resetCol (int i, bool scatter)
{
    cols[i].len   = 6 + rng.nextInt (12);
    cols[i].speed = 3.0f + rng.nextFloat() * 6.0f;
    cols[i].y     = scatter ? rng.nextFloat() * canvas.getHeight()
                            : -rng.nextFloat() * 120.0f;
}

// ---------------------------------------------------------------- skins
void CBEditor::loadSkinList()
{
    skins.clear();
    skinFolder.findChildFiles (skins, File::findFiles, false, "*.png;*.jpg;*.jpeg;*.gif");
}

void CBEditor::stepSkin (int dir)
{
    loadSkinList();
    if (skins.isEmpty()) { skin = Image(); skinIndex = -1; return; }
    skinIndex = (skinIndex + dir + skins.size()) % skins.size();
    skin = ImageFileFormat::loadFrom (skins[skinIndex]);
}

void CBEditor::randomize()
{
    static const uint32 palette[] = { 0xffff1a1a, 0xffffc233, 0xff2d7bff, 0xff19e08a, 0xffb04bff, 0xffffffff };
    accent = Colour (palette[rng.nextInt (6)]);
    showMatrix = rng.nextBool();
    showStars  = rng.nextBool();
    showWarp   = rng.nextBool();
    if (! showMatrix && ! showStars) showMatrix = true;
    if (packMode)
    {
        if (packDirs.size() > 1) stepPack (1 + rng.nextInt (packDirs.size() - 1));
        return;
    }
    loadSkinList();
    if (skins.size() > 1) stepSkin (1 + rng.nextInt (skins.size() - 1));
}

bool CBEditor::handleClick (Point<float> pt)
{
    if (chipMatrix.contains (pt))    { showMatrix = ! showMatrix;         return true; }
    if (chipStars.contains (pt))     { showStars  = ! showStars;          return true; }
    if (chipCar.contains (pt))       { showCar    = ! showCar;            return true; }
    if (chipWarp.contains (pt))      { showWarp   = ! showWarp;           return true; }
    if (chipFit.contains (pt))       { fitMode    = (fitMode + 1) % 3;    return true; }
    if (chipPop.contains (pt))       { togglePopOut();                    return true; }
    if (btnOn.contains (pt))         { *proc.vfxOn = true;                return true; }
    if (btnOff.contains (pt))        { *proc.vfxOn = false;               return true; }
    if (btnRew.contains (pt))        { stepPicture (-1);                  return true; }
    if (btnFf.contains (pt))         { stepPicture (1);                   return true; }
    if (btnPrev.contains (pt))       { if (packMode) stepPack (-1); else stepSkin (-1); return true; }
    if (btnNext.contains (pt))       { if (packMode) stepPack (1);  else stepSkin (1);  return true; }
    if (btnDice.contains (pt))       { randomize();                       return true; }
    if (btnMinus.contains (pt))      { stepSize (0.9f);                   return true; }
    if (btnPlus.contains (pt))       { stepSize (1.1f);                   return true; }
    if (btnScaleMinus.contains (pt)) { stepScreen (-0.05f);               return true; }
    if (btnScalePlus.contains (pt))  { stepScreen (0.05f);                return true; }
    return false;
}

void CBEditor::mouseDown (const MouseEvent& e) { handleClick (e.position / scale); }

// ---------------------------------------------------------------- audio analysis + motion
void CBEditor::analyse()
{
    proc.copyLatestSamples (fftData.data(), CBProcessor::fftSize);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) CBProcessor::fftSize);
    std::fill (fftData.begin() + CBProcessor::fftSize, fftData.end(), 0.0f);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const double binHz = proc.sampleRate.load() / (double) CBProcessor::fftSize;
    for (int b = 0; b < numBands; ++b)
    {
        const double f0 = 30.0 * std::pow (16000.0 / 30.0, b / (double) numBands);
        const double f1 = 30.0 * std::pow (16000.0 / 30.0, (b + 1) / (double) numBands);
        const int lo = jmax (1, (int) std::floor (f0 / binHz));
        const int hi = jmin (CBProcessor::fftSize / 2 - 1, jmax (lo + 1, (int) std::ceil (f1 / binHz)));
        float m = 0.0f;
        for (int k = lo; k <= hi; ++k) m = jmax (m, fftData[(size_t) k]);
        const float db = Decibels::gainToDecibels (m / (CBProcessor::fftSize * 0.25f), -90.0f);
        const float level = jlimit (0.0f, 1.0f, jmap (db, -70.0f, 0.0f, 0.0f, 1.0f));
        bands[b] = jmax (level, bands[b] * 0.85f);
    }

    float lo = 0, hi = 0;
    for (int i = 0; i < 12; ++i)  lo += bands[i];
    for (int i = 48; i < 64; ++i) hi += bands[i];
    bass   = jlimit (0.0f, 1.0f, std::pow (lo / 12.0f, 1.5f) * 1.6f);
    treble = jlimit (0.0f, 1.0f, hi / 16.0f);
    bassEnv = jmax (bass, bassEnv * 0.90f);

    // spring: kick slams the cone out, it overshoots and rebounds
    const float accel = (bass - coneX) * 0.55f - coneV * 0.22f;
    coneV += accel;
    coneX = jlimit (-0.35f, 1.25f, coneX + coneV);

    dispL = jmax (proc.peakL.exchange (0.0f), dispL * 0.88f);
    dispR = jmax (proc.peakR.exchange (0.0f), dispR * 0.88f);

    for (int i = 0; i < 128; ++i)
        keyDisp[i] = jmax (proc.keyVel[i].load(), keyDisp[i] * 0.90f);
}

void CBEditor::timerCallback()
{
    analyse();

    const bool vfxNow = *proc.vfxOn;
    phase += 0.25f;
    lastLift = carLift;
    carLift = vfxNow ? jlimit (0.0f, 1.25f, coneX) : 0.0f;
    if (vfxNow)
    {
        wheelAngle += 0.18f + bassEnv * 0.12f;
        if (showCar && lastLift > 0.35f && carLift < lastLift - 0.12f)      // front wheels landed
            for (int i = 0; i < 5; ++i)
            {
                Dust d;
                d.p = { canvas.getCentreX() + (90.0f + rng.nextFloat() * 20.0f) * carScale(),
                        canvas.getBottom() - 24.0f * carScale() };
                d.v = { (rng.nextFloat() - 0.3f) * 3.0f, -rng.nextFloat() * 1.5f };
                d.r = 4.0f + rng.nextFloat() * 4.0f;
                dust.add (d);
            }
    }
    for (int i = dust.size(); --i >= 0;)
    {
        auto& d = dust.getReference (i);
        d.p += d.v;  d.v *= 0.95f;  d.r += 0.4f;  d.life -= 0.04f;
        if (d.life <= 0.0f) dust.remove (i);
    }

    if (vfxNow)
    {
        if (showMatrix)
            for (int i = 0; i < numCols; ++i)
            {
                cols[i].y += cols[i].speed * (1.0f + treble * 2.0f);
                if (cols[i].y - cols[i].len * 14.0f > canvas.getHeight()) resetCol (i, false);
            }

        if (showStars)
        {
            if (rng.nextFloat() < 0.03f + bassEnv * 0.25f)
            {
                Star s;
                s.p = { canvas.getX() + rng.nextFloat() * canvas.getWidth() * 0.7f, canvas.getY() };
                s.v = { 8.0f + rng.nextFloat() * 8.0f, 3.0f + rng.nextFloat() * 4.0f };
                stars.add (s);
            }
            for (int i = stars.size(); --i >= 0;)
            {
                auto& s = stars.getReference (i);
                s.p += s.v;
                s.life -= 0.025f;
                if (s.life <= 0.0f || ! canvas.expanded (40.0f).contains (s.p)) stars.remove (i);
            }
        }
    }
    repaint();
    if (popOut != nullptr) popOut->repaint();
}

// ---------------------------------------------------------------- painting
void CBEditor::paint (Graphics& g) { paintContent (g, scale, false); }

void CBEditor::paintContent (Graphics& g, float s, bool pop)
{
    g.addTransform (AffineTransform::scale (s));
    const bool vfx = *proc.vfxOn;

    if (packMode)                                           // artwork is the whole interface
    {
        if (! pop) g.fillAll (Colours::black);              // pop-out stays transparent
        g.drawImage (pack.art, 0, 0, (int) W, (int) designH, 0, 0, pack.art.getWidth(), pack.art.getHeight());
        drawCanvas (g, vfx);                                // live layers inside the artwork's screen
        drawPackOverlays (g, vfx);
        return;
    }

    g.fillAll (Colours::black);
    g.setGradientFill (ColourGradient (accent.withAlpha (0.30f), W * 0.5f, designH * 0.5f,
                                       Colours::black, 0.0f, 0.0f, true));
    g.fillRect (0.0f, 0.0f, W, designH);

    // towers first: they are straight, fill the side space, and the screen
    // is drawn over their inner edges so they stick out from behind it
    const float shake = vfx ? bassEnv * 3.0f : 0.0f;
    const float exc   = vfx ? coneX : 0.0f;
    drawTower (g, { 112.0f, 360.0f },  210.0f, 692.0f, exc, shake);
    drawTower (g, { 1168.0f, 360.0f }, 210.0f, 692.0f, exc, shake);

    drawCanvas (g, vfx);
    drawFrame (g);
    drawPanels (g);
    drawKeyboard (g);
}

void CBEditor::drawCanvas (Graphics& g, bool vfx)
{
    Path clip;
    if (packMode && pack.radiusTop > 0.0f)                  // arch-shaped screen
    {
        const float rr = jmin (pack.radiusTop * W, canvas.getWidth() * 0.5f, canvas.getHeight() * 0.5f);
        clip.addRoundedRectangle (canvas.getX(), canvas.getY(), canvas.getWidth(), canvas.getHeight(),
                                  rr, rr, true, true, false, false);
    }
    else
        clip.addRoundedRectangle (canvas, 18.0f);
    g.saveState();
    g.reduceClipRegion (clip);

    if (! packMode)
    {
        g.setGradientFill (ColourGradient (accent.withAlpha (0.45f), canvas.getCentreX(), canvas.getBottom(),
                                           Colour (0xff050505), canvas.getCentreX(), canvas.getY(), false));
        g.fillRect (canvas);                                // backdrop (shows around a fitted picture)
    }

    if (skin.isValid())
    {
        const int iw = skin.getWidth(), ih = skin.getHeight();
        Rectangle<int> dst = canvas.toNearestInt();
        int sx = 0, sy = 0, sw = iw, sh = ih;

        if (fitMode == 0)                                   // whole picture visible
        {
            const float k = jmin (canvas.getWidth() / (float) iw, canvas.getHeight() / (float) ih);
            dst = Rectangle<int> (roundToInt ((float) iw * k), roundToInt ((float) ih * k))
                      .withCentre (canvas.getCentre().toInt());
        }
        else if (fitMode == 1)                              // fill the screen, crop the edges
        {
            const float ir = (float) iw / (float) ih, cr = canvas.getWidth() / canvas.getHeight();
            if (ir > cr) sw = roundToInt ((float) sh * cr); else sh = roundToInt ((float) sw / cr);
            sx = (iw - sw) / 2;
            sy = (ih - sh) / 2;
        }

        if (vfx && showWarp && bassEnv > 0.02f)             // picture bends and sways with the bass
        {
            const int N = 24, ex = 6 + (int) (14.0f * bassEnv);
            for (int i = 0; i < N; ++i)
            {
                const int d0 = dst.getY() + (i * dst.getHeight()) / N;
                const int d1 = dst.getY() + ((i + 1) * dst.getHeight()) / N;
                const int s0 = sy + (i * sh) / N, s1 = sy + ((i + 1) * sh) / N;
                const int off = (int) (std::sin (phase + (float) i * 0.55f) * 7.0f * bassEnv);
                g.drawImage (skin, dst.getX() - ex + off, d0, dst.getWidth() + 2 * ex, jmax (1, d1 - d0),
                             sx, s0, sw, jmax (1, s1 - s0));
            }
        }
        else
            g.drawImage (skin, dst.getX(), dst.getY(), dst.getWidth(), dst.getHeight(), sx, sy, sw, sh);
    }
    else if (! packMode)
    {
        g.setColour (Colours::white.withAlpha (0.5f));
        g.setFont (Font (18.0f, Font::bold));
        g.drawText ("Drop .png / .jpg / .gif skins into Documents\\ChicagoBeatsVisualizer\\skins",
                    canvas.toNearestInt(), Justification::centred);
    }

    if (vfx)
    {
        g.setColour (accent.withAlpha (bassEnv * 0.18f));   // bass pulse wash
        g.fillRect (canvas);

        if (showMatrix)
        {
            g.setFont (Font (Font::getDefaultMonospacedFontName(), 12.0f, Font::plain));
            static const String chars ("01ABCDEF<>/|=+*");
            for (int i = 0; i < numCols; ++i)
            {
                const float x = canvas.getX() + i * 14.0f;
                if (x > canvas.getRight()) break;
                for (int k = 0; k < cols[i].len; ++k)
                {
                    const float y = canvas.getY() + cols[i].y - k * 14.0f;
                    if (y < canvas.getY() - 14.0f || y > canvas.getBottom()) continue;
                    const float a = 1.0f - (float) k / (float) cols[i].len;
                    g.setColour ((k == 0 ? Colours::white : accent).withAlpha (a * 0.8f));
                    g.drawSingleLineText (String::charToString (chars[rng.nextInt (chars.length())]),
                                          (int) x, (int) y);
                }
            }
        }

        if (showStars)
            for (auto& s : stars)
            {
                const auto tail = s.p - s.v * 8.0f;
                g.setGradientFill (ColourGradient (Colours::white.withAlpha (s.life), s.p.x, s.p.y,
                                                   Colours::transparentWhite, tail.x, tail.y, false));
                g.drawLine (s.p.x, s.p.y, tail.x, tail.y, 2.0f);
                g.setColour (Colours::white.withAlpha (s.life));
                g.fillEllipse (s.p.x - 2.0f, s.p.y - 2.0f, 4.0f, 4.0f);
            }
    }

    // spectrum bars along the bottom of the screen (always live)
    const float bw = canvas.getWidth() / numBands;
    for (int b = 0; b < numBands; ++b)
    {
        const float h = bands[b] * canvas.getHeight() * 0.40f;
        const float x = canvas.getX() + b * bw;
        g.setColour (accent.withAlpha (0.85f));
        g.fillRect (x + 1.0f, canvas.getBottom() - h, bw - 2.0f, h);
        g.setColour (Colours::white);
        g.fillRect (x + 1.0f, canvas.getBottom() - h, bw - 2.0f, 2.0f);
    }

    if (showCar) drawCar (g);
    g.restoreState();

    auto chip = [&] (Rectangle<float> r, const String& t, bool on)
    {
        g.setColour (on ? accent : Colour (0xcc050505));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (on ? Colours::white : accent.withAlpha (0.7f));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
        g.setFont (Font (10.0f, Font::bold));
        g.drawText (t, r, Justification::centred);
    };
    chip (chipMatrix, "MATRIX", showMatrix);
    chip (chipStars,  "STARS",  showStars);
    chip (chipCar,    "CAR",    showCar);
    chip (chipWarp,   "WARP",   showWarp);
    chip (chipFit,    fitMode == 0 ? "FIT" : (fitMode == 1 ? "FILL" : "STRETCH"), true);
    chip (chipPop,    "POP",    popOut != nullptr);
}

// Side-view Batmobile. The front end lifts on every kick (hydraulic bounce) while
// the rear wheels stay planted; chrome 5-spoke spinners keep turning; red
// underglow pulses; dust puffs on each landing.
void CBEditor::drawCar (Graphics& g)
{
    const float carS = carScale();
    const float u = carS / 0.9f;
    const float gx = canvas.getCentreX(), gy = canvas.getBottom() - 24.0f * carS;
    const float lift = carLift * 14.0f * u;
    const float glow = 0.35f + 0.65f * bassEnv;

    g.setGradientFill (ColourGradient (accent.withAlpha (glow * 0.7f), gx, gy,
                                       Colours::transparentBlack, gx + 190.0f * u, gy, true));
    g.fillEllipse (gx - 190.0f * u, gy - 14.0f * u, 380.0f * u, 28.0f * u);          // underglow

    g.saveState();
    const float pivotX = gx - 100.0f * carS;                              // rear contact patch
    const float ang = -std::atan2 (lift, 200.0f * carS);                  // nose rises, rear stays down
    g.addTransform (AffineTransform::scale (carS).translated (gx, gy).rotated (ang, pivotX, gy));

    Path body;
    body.startNewSubPath (-160.0f, -24.0f);
    body.lineTo (-170.0f, -62.0f);
    body.lineTo (-128.0f, -48.0f);
    body.lineTo (-95.0f, -62.0f);
    body.lineTo (-40.0f, -70.0f);
    body.lineTo (-5.0f, -73.0f);
    body.lineTo (32.0f, -58.0f);
    body.lineTo (112.0f, -44.0f);
    body.lineTo (176.0f, -30.0f);
    body.lineTo (150.0f, -17.0f);
    body.lineTo (60.0f, -14.0f);
    body.lineTo (-60.0f, -14.0f);
    body.closeSubPath();
    body = body.createPathWithRoundedCorners (10.0f);

    ColourGradient paint (Colour (0xff4a4a4a), 0.0f, -73.0f, Colour (0xff010101), 0.0f, -14.0f, false);
    paint.addColour (0.25, Colour (0xff101010));
    g.setGradientFill (paint);
    g.fillPath (body);
    g.setColour (Colours::white.withAlpha (0.45f));
    g.strokePath (body, PathStrokeType (1.2f));

    Path glass;                                                           // canopy
    glass.addQuadrilateral (-34.0f, -66.0f, 0.0f, -69.0f, 26.0f, -56.0f, -42.0f, -58.0f);
    g.setColour (Colour (0xff5fb8c4).withAlpha (0.55f));
    g.fillPath (glass);

    g.setColour (Colour (0xffff2a2a).withAlpha (0.55f + 0.45f * bassEnv)); // four red side slits
    for (int i = 0; i < 4; ++i)
    {
        const float x = -80.0f + (float) i * 16.0f;
        Path slit;
        slit.addQuadrilateral (x, -44.0f, x + 8.0f, -44.0f, x + 4.0f, -30.0f, x - 4.0f, -30.0f);
        g.fillPath (slit);
    }

    g.setColour (Colour (0xff9fd8ff).withAlpha (0.35f));                  // headlight + glow
    g.fillEllipse (133.0f, -42.0f, 44.0f, 16.0f);
    Path hl;
    hl.addQuadrilateral (128.0f, -34.0f, 162.0f, -33.0f, 162.0f, -30.0f, 130.0f, -31.0f);
    g.setColour (Colours::white);
    g.fillPath (hl);

    for (float wx : { -100.0f, 100.0f })                                  // chrome 5-spoke spinners
    {
        const float wy = -26.0f;
        g.setColour (Colours::black);
        g.fillEllipse (wx - 30.0f, wy - 30.0f, 60.0f, 60.0f);             // wheel arch
        g.setColour (Colour (0xff0a0a0a));
        g.fillEllipse (wx - 26.0f, wy - 26.0f, 52.0f, 52.0f);             // tyre
        g.setGradientFill (ColourGradient (Colour (0xfff5f5f5), wx - 20.0f, wy - 20.0f,
                                           Colour (0xff555555), wx + 20.0f, wy + 20.0f, false));
        g.fillEllipse (wx - 20.0f, wy - 20.0f, 40.0f, 40.0f);             // rim
        g.setColour (Colour (0xff0d0d0d));
        g.fillEllipse (wx - 15.0f, wy - 15.0f, 30.0f, 30.0f);
        g.setColour (Colour (0xffe6e6e6));
        for (int k = 0; k < 5; ++k)
        {
            const float a = wheelAngle + (float) k * MathConstants<float>::twoPi / 5.0f;
            g.drawLine (wx + std::cos (a) * 3.0f,  wy + std::sin (a) * 3.0f,
                        wx + std::cos (a) * 17.0f, wy + std::sin (a) * 17.0f, 4.5f);
        }
        g.fillEllipse (wx - 5.0f, wy - 5.0f, 10.0f, 10.0f);               // hub
    }
    g.restoreState();

    for (auto& d : dust)                                                  // landing puffs
    {
        g.setColour (Colour (0xffbbbbbb).withAlpha (d.life * 0.35f));
        g.fillEllipse (d.p.x - d.r, d.p.y - d.r, 2.0f * d.r, 2.0f * d.r);
    }
}

void CBEditor::drawMeterRect (Graphics& g, Rectangle<float> r)
{
    g.setColour (Colour (0xf0050505));
    g.fillRoundedRectangle (r, 4.0f);
    const float cw = r.getWidth() / 12.0f, rh = r.getHeight() / 4.0f;
    const float meters[4] = { dispL, dispR, bass, treble };
    for (int m = 0; m < 4; ++m)
        for (int s = 0; s < 12; ++s)
        {
            const bool lit = jlimit (0.0f, 1.0f, meters[m]) * 12.0f > (float) s;
            g.setColour (lit ? (s >= 9 ? Colours::white : accent) : Colour (0xff1c1c1c));
            g.fillRect (r.getX() + (float) s * cw + 1.0f, r.getY() + (float) m * rh + 1.5f, cw - 2.0f, rh - 3.0f);
        }
}

void CBEditor::drawSpecRect (Graphics& g, Rectangle<float> r)
{
    g.setColour (Colour (0xf0050505));
    g.fillRoundedRectangle (r, 4.0f);
    const float bw = r.getWidth() / 16.0f;
    for (int b = 0; b < 16; ++b)
    {
        float v = 0; for (int k = 0; k < 4; ++k) v = jmax (v, bands[b * 4 + k]);
        const float h = v * (r.getHeight() - 4.0f);
        g.setColour (Colours::white);
        g.fillRect (r.getX() + (float) b * bw + 1.5f, r.getBottom() - 2.0f - h, bw - 3.0f, h);
    }
}

// Live parts drawn on top of a skin pack's artwork: the cone of every woofer is the
// artwork itself, re-drawn bigger inside the woofer circle so it really pushes out;
// plus LED flare, live meters, and the ON/OFF state.
void CBEditor::drawPackOverlays (Graphics& g, bool vfx)
{
    const float exc = vfx ? coneX : 0.0f;
    const float aw = (float) pack.art.getWidth(), ah = (float) pack.art.getHeight();
    const AffineTransform toDesign = AffineTransform::scale (W / aw, designH / ah);
    const float led = 0.15f + 0.65f * bassEnv;

    for (auto& w : pack.woofers)
    {
        const float cx = w.x * W, cy = w.y * designH, r = w.r * W;
        Path clip;
        clip.addEllipse (cx - r, cy - r, 2.0f * r, 2.0f * r);
        g.saveState();
        g.reduceClipRegion (clip);
        const float k = 1.0f + 0.09f * exc;
        g.drawImageTransformed (pack.art, toDesign.followedBy (AffineTransform::scale (k, k, cx, cy)));
        g.setColour (Colours::black.withAlpha (0.18f * jlimit (0.0f, 1.0f, exc)));   // depth shadow
        g.fillEllipse (cx - r, cy - r, 2.0f * r, 2.0f * r);
        g.restoreState();

        g.setColour (accent.withAlpha (led));                                          // LED flare
        g.drawEllipse (cx - r, cy - r, 2.0f * r, 2.0f * r, jmax (2.0f, r * 0.05f));
    }

    drawMeterRect (g, denorm (pack.meter));
    drawSpecRect (g, denorm (pack.spectrum));

    if (! vfx)                                                                         // show OFF state
    {
        g.setColour (Colour (0xcc000000));
        g.fillRoundedRectangle (btnOn, 8.0f);
        g.setColour (accent);
        g.fillRoundedRectangle (btnOff, 8.0f);
        g.setColour (Colours::white);
        g.setFont (Font (15.0f, Font::bold));
        g.drawText ("OFF", btnOff, Justification::centred);
    }
}

void CBEditor::drawFrame (Graphics& g)
{
    const auto outer = canvas.expanded (14.0f);
    const float glow = 0.35f + 0.65f * bassEnv;
    for (int i = 4; i >= 1; --i)                                // soft glow
    {
        g.setColour (accent.withAlpha (glow * 0.08f * (float) (5 - i)));
        g.drawRoundedRectangle (outer.expanded ((float) i * 2.0f), 26.0f, 3.0f);
    }
    g.setColour (Colour (0xff050505));                          // black band + silver pinstripes
    g.drawRoundedRectangle (outer, 24.0f, 12.0f);
    g.setColour (Colour (0xffd8d8d8));
    g.drawRoundedRectangle (outer.expanded (6.0f), 30.0f, 1.4f);
    g.drawRoundedRectangle (outer.reduced (6.0f), 18.0f, 1.0f);
    g.setColour (accent.withAlpha (glow));
    g.drawRoundedRectangle (canvas.expanded (3.0f), 20.0f, 2.0f);
}

void CBEditor::pinstripe (Graphics& g, Rectangle<float> r, float radius)
{
    g.setColour (Colour (0xff050505));
    g.fillRoundedRectangle (r, radius);
    g.setColour (Colour (0xffd8d8d8));
    g.drawRoundedRectangle (r.reduced (1.0f), radius, 1.4f);
    g.setColour (Colour (0xffd8d8d8).withAlpha (0.6f));
    g.drawRoundedRectangle (r.reduced (6.0f), radius * 0.6f, 1.0f);
}

// One woofer: thin silver rings, glowing LED ring, and a cone made of fine
// concentric grooves. exc (0..1.25) pushes the cone toward the viewer: the cap
// grows and rises, the grooves spread, the LED ring flares.
void CBEditor::drawWoofer (Graphics& g, Point<float> c, float r, float exc)
{
    const float led = 0.25f + 0.75f * bassEnv;
    for (int i = 3; i >= 1; --i)
    {
        const float rr = r + 4.0f + i * 2.5f;
        g.setColour (accent.withAlpha (led * 0.10f * (float) (4 - i)));
        g.drawEllipse (c.x - rr, c.y - rr, 2.0f * rr, 2.0f * rr, 2.0f);
    }
    g.setColour (accent.withAlpha (led));
    g.drawEllipse (c.x - r - 4.0f, c.y - r - 4.0f, 2.0f * (r + 4.0f), 2.0f * (r + 4.0f), 1.8f);

    g.setColour (Colour (0xffd8d8d8));
    g.drawEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r, 1.4f);
    g.setColour (Colour (0xffd8d8d8).withAlpha (0.6f));
    g.drawEllipse (c.x - r * 0.93f, c.y - r * 0.93f, r * 1.86f, r * 1.86f, 1.0f);

    const float R = r * 0.86f;
    g.setColour (Colour (0xff020202));
    g.fillEllipse (c.x - R, c.y - R, 2.0f * R, 2.0f * R);

    const float capR = R * 0.26f * (1.0f + 0.25f * exc);
    const Point<float> capC (c.x + R * 0.02f, c.y - R * 0.22f * (1.0f + 0.5f * exc));

    const int N = 26;
    for (int i = 0; i < N; ++i)
    {
        const float t     = (float) i / (float) (N - 1);                  // 0 outer .. 1 inner
        const float rad   = jmap (t, R, capR * 1.15f) * (1.0f + 0.04f * exc * t);
        const float shift = std::pow (t, 1.4f);
        const float cx = c.x + (capC.x - c.x) * shift;
        const float cy = c.y + (capC.y - c.y) * shift;
        const float a  = 0.30f + 0.60f * (1.0f - t * 0.6f);
        g.setGradientFill (ColourGradient (Colour (0xff777777).withAlpha (a * 0.5f), cx, cy - rad,
                                           Colour (0xffeeeeee).withAlpha (a), cx, cy + rad, false));
        g.drawEllipse (cx - rad, cy - rad, 2.0f * rad, 2.0f * rad, 0.9f);
    }

    g.setColour (Colours::black);                                          // dust cap
    g.fillEllipse (capC.x - capR, capC.y - capR, 2.0f * capR, 2.0f * capR);
    Path arc;
    arc.addCentredArc (capC.x, capC.y, capR, capR, 0.0f, -2.4f, -0.7f, true);
    g.setColour (Colours::white.withAlpha (0.65f));
    g.strokePath (arc, PathStrokeType (1.3f));
}

// Tall three-woofer tower (black cabinet, silver pinstripes). Straight, not tilted.
void CBEditor::drawTower (Graphics& g, Point<float> c, float w, float h, float exc, float shake)
{
    c += { (rng.nextFloat() - 0.5f) * shake, (rng.nextFloat() - 0.5f) * shake };

    const Rectangle<float> cab (c.x - w * 0.5f, c.y - h * 0.5f, w, h);
    const float led = 0.25f + 0.75f * bassEnv;
    for (int i = 4; i >= 1; --i)                                           // glow behind the cabinet
    {
        g.setColour (accent.withAlpha (led * 0.05f * (float) (5 - i)));
        g.drawRoundedRectangle (cab.expanded ((float) i * 2.5f), 16.0f + (float) i * 2.0f, 3.0f);
    }
    pinstripe (g, cab, 14.0f);

    const float r = w * 0.40f;
    for (float f : { 0.20f, 0.49f, 0.78f })
        drawWoofer (g, { c.x, cab.getY() + h * f }, r, exc);

    const Rectangle<float> plate (c.x - 40.0f, cab.getBottom() - 34.0f, 80.0f, 16.0f);
    g.setColour (Colour (0xff0a0a0a));
    g.fillRoundedRectangle (plate, 3.0f);
    g.setColour (Colour (0xffd8d8d8));
    g.drawRoundedRectangle (plate, 3.0f, 1.0f);
    g.setFont (Font (9.0f, Font::bold));
    g.drawText ("CHICAGO BEATS", plate, Justification::centred);
}

void CBEditor::drawButton (Graphics& g, Rectangle<float> r, const String& t, bool on)
{
    g.setColour (on ? accent : Colour (0xff141414));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? Colours::white : accent.withAlpha (0.65f));
    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.5f);
    g.setFont (Font (14.0f, Font::bold));
    g.drawText (t, r, Justification::centred);
}

void CBEditor::drawPanels (Graphics& g)
{
    pinstripe (g, strip, 10.0f);

    static const char* names[7] = { "MOTION VFX", "DB METER", "SPECTRUM", "SKIN", "RANDOM", "SIZE", "SCREEN" };
    g.setFont (Font (10.0f, Font::bold));
    g.setColour (Colours::white);
    for (int i = 0; i < 7; ++i)
        g.drawText (names[i], Rectangle<float> (grp[i].getX() - 10.0f, stripY + 3.0f, grp[i].getWidth() + 20.0f, 13.0f),
                    Justification::centred);

    const bool vfx = *proc.vfxOn;
    drawButton (g, btnOn, "ON", vfx);
    drawButton (g, btnOff, "OFF", ! vfx);

    const float meters[4] = { dispL, dispR, bass, treble };                // 4 horizontal segmented meters
    for (int m = 0; m < 4; ++m)
        for (int s = 0; s < 12; ++s)
        {
            const bool lit = jlimit (0.0f, 1.0f, meters[m]) * 12.0f > (float) s;
            g.setColour (lit ? (s >= 9 ? Colours::white : accent) : Colour (0xff1c1c1c));
            g.fillRect (rMeter.getX() + s * 6.67f, rMeter.getY() + m * 6.5f, 5.4f, 5.0f);
        }

    for (int b = 0; b < 16; ++b)                                           // mini spectrum
    {
        float v = 0; for (int k = 0; k < 4; ++k) v = jmax (v, bands[b * 4 + k]);
        const float h = v * rSpec.getHeight();
        g.setColour (Colours::white);
        g.fillRect (rSpec.getX() + b * 5.6f, rSpec.getBottom() - h, 4.2f, h);
    }

    drawButton (g, btnPrev, "<", false);
    drawButton (g, btnNext, ">", false);

    g.setColour (Colour (0xfff0f0f0));                                     // randomizer dice
    g.fillRoundedRectangle (btnDice, 6.0f);
    g.setColour (accent);
    const float dw = btnDice.getWidth();
    for (auto d : { Point<float> (.25f, .25f), Point<float> (.75f, .25f), Point<float> (.5f, .5f),
                    Point<float> (.25f, .75f), Point<float> (.75f, .75f) })
        g.fillEllipse (btnDice.getX() + d.x * dw - 3.0f, btnDice.getY() + d.y * dw - 3.0f, 6.0f, 6.0f);

    drawButton (g, btnMinus, "-", false);
    drawButton (g, btnPlus, "+", false);
    drawButton (g, btnScaleMinus, "-", false);
    drawButton (g, btnScalePlus, "+", false);
}

void CBEditor::drawKeyboard (Graphics& g)
{
    const float x0 = canvas.getX(), y0 = kbY, kw = canvas.getWidth() / 36.0f, kh = kbH;
    int wi = 0;
    for (int n = 36; n <= 96; ++n)
        if (! isBlackKey (n))
        {
            const float v = keyDisp[n];
            const Rectangle<float> k (x0 + wi * kw, y0, kw - 1.0f, kh);
            g.setColour (Colours::white.interpolatedWith (accent, jlimit (0.0f, 1.0f, v)));
            g.fillRect (k);
            if (v > 0.05f)
            {
                g.setColour (accent.withAlpha (v * 0.6f));
                g.fillRect (k.getX(), k.getY() - 10.0f * v, k.getWidth(), 10.0f * v);
            }
            ++wi;
        }

    wi = 0;
    for (int n = 36; n <= 96; ++n)
        if (! isBlackKey (n)) ++wi;
        else
        {
            const float v = keyDisp[n];
            const Rectangle<float> k (x0 + wi * kw - kw * 0.3f, y0, kw * 0.6f, kh * 0.58f);
            g.setColour (Colour (0xff111111).interpolatedWith (accent, jlimit (0.0f, 1.0f, v)));
            g.fillRect (k);
            g.setColour (Colours::white.withAlpha (0.25f));
            g.drawRect (k, 1.0f);
        }
}
