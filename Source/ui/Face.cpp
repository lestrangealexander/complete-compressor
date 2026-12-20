// Complete Compressor — the faceplate's own controls
#include "Face.h"

namespace cc::ui
{
//==============================================================================
Segments::Segments (juce::StringArray l, Style s) : labels (std::move (l)), style (std::move (s))
{
    hidden.assign ((size_t) labels.size(), false);
    disabled.assign ((size_t) labels.size(), false);
    for (int i = 0; i < labels.size(); ++i) tips.add ({});
}

void Segments::setSelected (int index)
{
    if (index != selected) { selected = index; repaint(); }
}

void Segments::setLabel (int index, const juce::String& text)
{
    if (juce::isPositiveAndBelow (index, labels.size()) && labels[index] != text) { labels.set (index, text); repaint(); }
}

void Segments::setSubLabels (juce::StringArray s) { subs = std::move (s); repaint(); }

void Segments::setCellVisible (int index, bool visible)
{
    if (! juce::isPositiveAndBelow (index, labels.size()) || hidden[(size_t) index] == ! visible) return;
    hidden[(size_t) index] = ! visible;
    hover = pressed = -1;
    repaint();
}

void Segments::setCellEnabled (int index, bool enabled, const juce::String& tooltip)
{
    if (! juce::isPositiveAndBelow (index, labels.size())) return;
    if (disabled[(size_t) index] == ! enabled && tips[index] == tooltip) return;
    disabled[(size_t) index] = ! enabled;
    tips.set (index, tooltip);
    repaint();
}

bool Segments::isCellEnabled (int index) const noexcept
{
    return juce::isPositiveAndBelow (index, labels.size()) && ! disabled[(size_t) index] && ! hidden[(size_t) index];
}

void Segments::pick (int index)
{
    if (isCellEnabled (index) && onPick != nullptr) onPick (index);
}

int Segments::visibleCount() const
{
    int n = 0;
    for (bool h : hidden) n += h ? 0 : 1;
    return std::max (1, n);
}

juce::Rectangle<float> Segments::cellArea (int index) const
{
    const auto inner = getLocalBounds().toFloat().reduced (kBorder);
    const bool v = style.vertical;
    const float along = v ? inner.getHeight() : inner.getWidth();
    const bool head = style.header.isNotEmpty();
    const int n = visibleCount();
    const float used = (head ? style.headerLength + kBorder : 0.0f) + kBorder * (float) (n - 1);
    const float cell = (along - used) / (float) n;
    float pos = head ? style.headerLength + kBorder : 0.0f;
    for (int i = 0; i < labels.size(); ++i)
    {
        if (hidden[(size_t) i]) continue;
        if (i == index)
            return v ? juce::Rectangle<float> (inner.getX(), inner.getY() + pos, inner.getWidth(), cell)
                     : juce::Rectangle<float> (inner.getX() + pos, inner.getY(), cell, inner.getHeight());
        pos += cell + kBorder;
    }
    return {};
}

int Segments::cellAt (juce::Point<float> p) const
{
    for (int i = 0; i < labels.size(); ++i)
        if (! hidden[(size_t) i] && cellArea (i).expanded (kBorder * 0.5f).contains (p)) return i;
    return -1;
}

juce::String Segments::getTooltip()
{
    const int i = cellAt (getMouseXYRelative().toFloat());
    return i >= 0 ? tips[i] : juce::String();
}

void Segments::paint (juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    const auto inner = outer.reduced (kBorder);
    juce::Path clip;
    clip.addRoundedRectangle (inner, kRadius - kBorder);

    g.setColour (col::salmon);
    g.fillRoundedRectangle (outer, kRadius);
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (clip);
        for (int i = 0; i < labels.size(); ++i)
        {
            if (hidden[(size_t) i]) continue;
            if (i == selected) g.setColour (col::white);
            else if (i == pressed && isCellEnabled (i)) g.setColour (col::salmonDk);
            else if (i == hover && isCellEnabled (i)) g.setColour (col::salmon.interpolatedWith (col::salmonDk, 0.5f));
            else continue;
            g.fillRect (cellArea (i));
        }
    }
    // rules between the header and the cells, the border over everything
    g.setColour (col::white);
    bool first = style.header.isEmpty();
    for (int i = 0; i < labels.size(); ++i)
    {
        if (hidden[(size_t) i]) continue;
        const auto a = cellArea (i);
        if (! first)
            g.fillRect (style.vertical ? juce::Rectangle<float> (outer.getX(), a.getY() - kBorder, outer.getWidth(), kBorder)
                                       : juce::Rectangle<float> (a.getX() - kBorder, outer.getY(), kBorder, outer.getHeight()));
        first = false;
    }
    g.drawRoundedRectangle (outer.reduced (kBorder * 0.5f), kRadius - kBorder * 0.5f, kBorder);

    if (style.header.isNotEmpty())
    {
        const auto hf = font (Weight::Bold, style.headerSize, style.headerSpacing);
        const juce::Rectangle<float> h = style.vertical ? juce::Rectangle<float> (inner.getX(), inner.getY(), inner.getWidth(), style.headerLength)
                                                        : juce::Rectangle<float> (inner.getX(), inner.getY(), style.headerLength, inner.getHeight());
        drawText (g, style.header, h.getCentreX(), h.getCentreY() + style.headerSize * 0.36f, hf, col::white);
    }
    for (int i = 0; i < labels.size(); ++i)
    {
        if (hidden[(size_t) i]) continue;
        const auto a = cellArea (i);
        const bool on = i == selected;
        auto c = on ? col::salmon : col::white;
        if (! on && disabled[(size_t) i]) c = c.withAlpha (kDisabledAlpha);
        const auto f = font (Weight::Bold, style.textSize, style.spacing);
        if (subs.size() > i && subs[i].isNotEmpty())
        {
            // two lines: the small one (10 px), 1 px apart, the pair centred
            const float total = 10.0f * 1.3f + 1.0f + style.textSize * 1.3f;
            const float y0 = a.getCentreY() - total * 0.5f;
            drawText (g, subs[i], a.getCentreX(), y0 + 10.0f * 1.02f, font (Weight::Bold, 10.0f, 1.8f),
                      on ? col::ink.withAlpha (0.7f) : col::white);
            drawText (g, labels[i], a.getCentreX(), y0 + 10.0f * 1.3f + 1.0f + style.textSize * 1.0f, f, c);
        }
        else
            drawText (g, labels[i], a.getCentreX(), a.getCentreY() + style.textSize * 0.36f, f, c);
    }
}

void Segments::mouseMove (const juce::MouseEvent& e)
{
    const int i = cellAt (e.position);
    if (i != hover) { hover = i; repaint(); }
}

void Segments::mouseExit (const juce::MouseEvent&)
{
    if (hover != -1) { hover = -1; repaint(); }
}

void Segments::mouseDown (const juce::MouseEvent& e)
{
    pressed = cellAt (e.position);
    repaint();
}

void Segments::mouseUp (const juce::MouseEvent& e)
{
    const int i = cellAt (e.position);
    const int was = pressed;
    pressed = -1;
    repaint();
    if (i >= 0 && i == was) pick (i);
}

//==============================================================================
FaceKnob::FaceKnob (const juce::String& n, Size s, bool bipolar, std::vector<Mark> marks, int stepCount)
    : name (n), size (s), scale (std::move (marks)), steps (stepCount)
{
    const bool big = size == Size::Big;
    r = big ? 46.0f : (size == Size::Mid ? 36.0f : 30.0f);
    ringW = big ? 6.0f : 5.0f;
    labelR = r + (big ? 24.0f : 21.0f) + (steps > 0 ? 7.0f : 0.0f);
    top = labelR + 10.0f;
    halfW = labelR + 24.0f;

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setMouseDragSensitivity (240);
    slider.getProperties().set ("bodyR", r);
    slider.getProperties().set ("ringW", ringW);
    slider.getProperties().set ("bipolar", bipolar);
    slider.setScrollWheelEnabled (true);
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);
    setInterceptsMouseClicks (false, true);
}

FaceKnob::~FaceKnob() = default;

void FaceKnob::setValueColour (juce::Colour c)
{
    const auto v = juce::var ((juce::int64) c.getARGB());
    if (slider.getProperties()["valueColour"] != v)
    {
        slider.getProperties().set ("valueColour", v);
        slider.repaint();
    }
}

void FaceKnob::placeAt (float cx, float cy)
{
    const bool big = size == Size::Big;
    const float bottom = r + (big ? 34.0f : 30.0f) + 17.0f + 6.0f;
    setBounds (juce::roundToInt (cx - halfW), juce::roundToInt (cy - top), juce::roundToInt (2.0f * halfW), juce::roundToInt (top + bottom));
}

juce::Point<float> FaceKnob::getKnobCentre() const
{
    return { (float) getX() + halfW, (float) getY() + top };
}

void FaceKnob::resized()
{
    const float ro = r + ringW * 0.5f + std::max (4.0f, r * 0.06f) + ringW;
    slider.setBounds (juce::Rectangle<float> (2.0f * ro, 2.0f * ro).withCentre ({ halfW, top }).getSmallestIntegerContainer());
}

void FaceKnob::paint (juce::Graphics& g)
{
    const bool big = size == Size::Big;
    const float cx = halfW, cy = top;
    const float tr = r + ringW * 0.5f + std::max (4.0f, r * 0.06f);
    if (steps > 1)
    {
        g.setColour (col::ink.withAlpha (0.45f));
        const float dr = tr + (big ? 8.0f : 7.0f);
        for (int i = 0; i < steps; ++i)
        {
            const auto p = polar (cx, cy, dr, -135.0f + 270.0f * (float) i / (float) (steps - 1));
            g.fillEllipse (p.x - 1.5f, p.y - 1.5f, 3.0f, 3.0f);
        }
    }
    const auto mf = font (Weight::SemiBold, big ? 11.0f : 10.0f, 0.0f);
    for (const auto& m : scale)
    {
        const auto p = polar (cx, cy, labelR, -135.0f + 270.0f * m.pos);
        drawText (g, m.text, p.x, p.y + 4.0f, mf, col::ink.withAlpha (0.75f));
    }
    const float ly = cy + r + (big ? 34.0f : 30.0f);
    drawText (g, name, cx, ly, font (Weight::Bold, big ? 13.0f : 12.0f, big ? 2.6f : 2.2f), col::ink);
    drawText (g, slider.getTextFromValue (slider.getValue()), cx, ly + 17.0f, font (Weight::SemiBold, 12.0f, 0.0f), col::ink.withAlpha (0.72f));
}

//==============================================================================
float CompVu::angleFor (float db) noexcept
{
    db = juce::jlimit (-30.0f, 4.0f, db);
    return -43.0f + 93.0f * (std::pow (10.0f, db / 20.0f) - 0.1f) / 1.3125f;
}

void CompVu::setNeedles (float db1, float db2, bool showSecond)
{
    if (std::abs (angleFor (db1) - angleFor (n1)) > 0.05f || (showSecond && std::abs (angleFor (db2) - angleFor (n2)) > 0.05f)
        || showSecond != second)
    {
        n1 = db1;
        n2 = db2;
        second = showSecond;
        repaint();
    }
}

void CompVu::setLabel (const juce::String& s)
{
    if (s != label) { label = s; repaint(); }
}

void CompVu::paint (juce::Graphics& g)
{
    const float cx = kRadius, cy = kRadius;
    g.setColour (col::white);
    g.fillEllipse (0.0f, 0.0f, 2.0f * kRadius, 2.0f * kRadius);
    const float px = cx, py = cy + 66.0f;
    g.setColour (col::yellow);
    strokeRound (g, arc (px, py, 108.4f, -43.0f, angleFor (0.0f)), 13.0f);
    g.setColour (col::salmon);
    strokeRound (g, arc (px, py, 108.4f, angleFor (0.0f), 50.0f), 13.0f);
    const std::pair<float, const char*> big[] = { { -20.0f, "20" }, { -10.0f, "10" }, { -5.0f, "5" }, { 0.0f, "0" }, { 3.0f, "+3" } };
    for (const auto& [db, text] : big)
    {
        const float a = angleFor (db);
        juce::Path t;
        t.startNewSubPath (polar (px, py, 86.0f, a));
        t.lineTo (polar (px, py, 95.0f, a));
        g.setColour (col::ink.withAlpha (0.4f));
        strokeRound (g, t, 1.8f);
        const auto tp = polar (px, py, 70.0f, a);
        drawText (g, text, tp.x, tp.y + 4.0f, font (Weight::SemiBold, 12.0f, 0.0f), col::ink.withAlpha (0.6f));
    }
    for (float db : { -7.0f, -3.0f, -2.0f, -1.0f, 1.0f, 2.0f })
    {
        const float a = angleFor (db);
        juce::Path t;
        t.startNewSubPath (polar (px, py, 90.4f, a));
        t.lineTo (polar (px, py, 95.4f, a));
        g.setColour (col::ink.withAlpha (0.22f));
        strokeRound (g, t, 1.2f);
    }
    drawText (g, label, cx, cy + 42.0f, font (Weight::Bold, 12.0f, 2.4f), col::ink.withAlpha (0.55f));

    auto needle = [&] (float db, juce::Colour c)
    {
        const float a = angleFor (db);
        juce::Path p;
        p.startNewSubPath (polar (px, py, 13.0f, a));
        p.lineTo (polar (px, py, 112.0f, a));
        g.setColour (c);
        strokeRound (g, p, 2.4f);
    };
    if (second) needle (n2, col::salmonDk);
    needle (n1, col::ink.withAlpha (0.85f));
    g.setColour (col::salmon);
    g.fillEllipse (px - 9.0f, py - 9.0f, 18.0f, 18.0f);
    g.setColour (col::white);
    g.fillEllipse (px - 3.4f, py - 3.4f, 6.8f, 6.8f);
}

//==============================================================================
OutlinePill::OutlinePill (const juce::String& label, float textSize, float sp, float b)
    : juce::Button (label), size (textSize), spacing (sp), border (b) {}

void OutlinePill::paintButton (juce::Graphics& g, bool over, bool down)
{
    const bool on = getToggleState();
    const auto b = getLocalBounds().toFloat();
    auto body = on ? col::white : col::salmon;
    if (over || down) body = on ? col::white.interpolatedWith (col::yellow, down ? 0.6f : 0.35f)
                                : col::salmon.interpolatedWith (col::salmonDk, down ? 0.8f : 0.5f);
    const float alpha = dimmed && ! on ? 0.55f : 1.0f;
    g.setColour (body);
    g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
    g.setColour (col::white.withAlpha (alpha));
    g.drawRoundedRectangle (b.reduced (border * 0.5f), (b.getHeight() - border) * 0.5f, border);
    drawText (g, getButtonText(), b.getCentreX(), b.getCentreY() + size * 0.36f, font (Weight::Bold, size, spacing),
              (on ? col::salmon : col::white).withMultipliedAlpha (alpha));
}

//==============================================================================
Chip::Chip (const juce::String& label, float textSize, float sp) : juce::Button (label), size (textSize), spacing (sp) {}

float Chip::idealWidth() const
{
    return textWidth (font (Weight::Bold, size, spacing), getButtonText()) + 18.0f;
}

void Chip::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto b = getLocalBounds().toFloat();
    auto body = dark ? col::ink : col::yellow;
    if (isEnabled() && (over || down)) body = dark ? col::ink.brighter (down ? 0.25f : 0.12f) : col::yellow.interpolatedWith (col::yellowLn, down ? 0.9f : 0.5f);
    g.setColour (body);
    g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
    drawText (g, getButtonText(), b.getCentreX(), b.getCentreY() + size * 0.36f, font (Weight::Bold, size, spacing),
              (dark ? col::white : col::ink).withAlpha (isEnabled() ? 1.0f : 0.45f));
}

//==============================================================================
ChipSlider::ChipSlider()
{
    setSliderStyle (juce::Slider::RotaryVerticalDrag);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setMouseDragSensitivity (200);
    setScrollWheelEnabled (true);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    onValueChange = [this] { repaint(); };
}

float ChipSlider::idealWidth()
{
    const auto t = format != nullptr ? format (getValue()) : getTextFromValue (getValue());
    return textWidth (font (Weight::Bold, 11.0f, 0.8f), t) + 18.0f;
}

void ChipSlider::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const bool hot = isMouseOverOrDragging();
    g.setColour (hot ? col::yellow.interpolatedWith (col::yellowLn, 0.5f) : col::yellow);
    g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
    const auto t = format != nullptr ? format (getValue()) : getTextFromValue (getValue());
    drawText (g, t, b.getCentreX(), b.getCentreY() + 11.0f * 0.36f, font (Weight::Bold, 11.0f, 0.8f), col::ink);
}

//==============================================================================
void ResetButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour (over || down ? col::yellow.interpolatedWith (col::yellowLn, down ? 0.9f : 0.5f) : col::yellow);
    g.fillEllipse (b);
    // the mockup's arrow: an open circle with a hook, in a 14 px box at the centre
    const float x0 = b.getCentreX() - 7.0f, y0 = b.getCentreY() - 7.0f;
    juce::Path ring;
    ring.addCentredArc (x0 + 7.0f, y0 + 7.0f, 4.5f, 4.5f, 0.0f, juce::degreesToRadians (-41.0f), juce::degreesToRadians (270.0f), true);
    juce::Path hook;
    hook.startNewSubPath (x0 + 2.2f, y0 + 1.6f);
    hook.lineTo (x0 + 2.4f, y0 + 4.4f);
    hook.lineTo (x0 + 5.2f, y0 + 4.1f);
    g.setColour (col::ink);
    const juce::PathStrokeType st (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.strokePath (ring, st);
    g.strokePath (hook, st);
}

} // namespace cc::ui
