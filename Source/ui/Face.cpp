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
    const float rad = style.radius;
    juce::Path clip;
    clip.addRoundedRectangle (inner, rad - kBorder);

    g.setColour (col::salmon);
    g.fillRoundedRectangle (outer, rad);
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
    g.drawRoundedRectangle (outer.reduced (kBorder * 0.5f), rad - kBorder * 0.5f, kBorder);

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
        auto c = on ? col::salmonDk : col::white;
        if (! on && disabled[(size_t) i]) c = c.withAlpha (kDisabledAlpha);
        const auto f = font (Weight::Bold, style.textSize, style.spacing);
        if (subs.size() > i && subs[i].isNotEmpty())
        {
            // two lines: the small one, 1 px apart, the pair centred (CSS line boxes: 1.302 em, baseline at 0.992 em)
            const float ss = style.subSize;
            const float total = ss * 1.302f + 1.0f + style.textSize * 1.302f;
            const float y0 = a.getCentreY() - total * 0.5f;
            drawText (g, subs[i], a.getCentreX(), y0 + ss * 0.992f, font (Weight::Bold, ss, style.subSpacing),
                      on ? col::salmonDk.withAlpha (0.85f) : col::white);
            drawText (g, labels[i], a.getCentreX(), y0 + ss * 1.302f + 1.0f + style.textSize * 0.992f, f, c);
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
FaceKnob::Spec FaceKnob::specOf (Kind k) noexcept
{
    switch (k)
    {
        case Kind::Big:   return { 88.0f, 102.0f, 8.0f, 120.0f, 12.0f, 3.0f };
        case Kind::Large: return { 56.0f, 68.0f, 7.0f, 90.0f, 12.0f, 3.0f };
        case Kind::Mid:   return { 44.0f, 55.0f, 6.0f, 76.0f, 11.0f, 2.8f };
        case Kind::Mid2:  return { 34.0f, 43.0f, 6.0f, 62.0f, 11.0f, 2.6f };
        case Kind::Small: return { 28.0f, 36.0f, 5.0f, 52.0f, 10.0f, 2.4f };
        case Kind::Row:   return { 14.0f, 19.0f, 4.0f, 0.0f, 0.0f, 2.2f };
    }
    return { 28.0f, 36.0f, 5.0f, 52.0f, 10.0f, 2.4f };
}

FaceKnob::FaceKnob (const juce::String& n, Kind k, bool bipolar, std::vector<Mark> marks, int dotCount, std::vector<float> dotAt, bool left)
    : name (n), kind (k), spec (specOf (k)), scale (std::move (marks)), dots (std::move (dotAt)), nameLeft (left)
{
    if (dots.empty() && dotCount > 1)
        for (int i = 0; i < dotCount; ++i) dots.push_back ((float) i / (float) (dotCount - 1));

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setMouseDragSensitivity (kind == Kind::Row ? 200 : 240);
    slider.getProperties().set ("bodyR", spec.body);
    slider.getProperties().set ("ringW", spec.ringW);
    slider.getProperties().set ("trackR", spec.track);
    slider.getProperties().set ("pointerW", spec.pointerW);
    slider.getProperties().set ("bipolar", bipolar);
    slider.setScrollWheelEnabled (true);
    slider.onValueChange = [this] { repaint(); };
    slider.onDragStart = [this] { repaint(); };
    slider.onDragEnd = [this] { repaint(); };
    addAndMakeVisible (slider);
    slider.addMouseListener (this, false);
    setInterceptsMouseClicks (false, true);
}

FaceKnob::~FaceKnob() { slider.removeMouseListener (this); }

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
    if (kind == Kind::Row)
    {
        // the knob, and its name beside it (70 px, as the mockup's label boxes)
        const float w = 24.0f + 3.0f + 70.0f;
        cxL = nameLeft ? w : 24.0f;
        cyL = 24.0f;
        setBounds (juce::roundToInt (cx - cxL), juce::roundToInt (cy - cyL), juce::roundToInt (w + 24.0f), 48);
        return;
    }
    const bool big = kind == Kind::Big;
    const float halfW = spec.labelR + 34.0f;
    // room above for the dots and for a scale label at the top of the turn (PEAK REDUCTION's 50)
    const float top = (big ? spec.labelR : std::max (spec.track + spec.ringW + 6.0f, spec.labelR + spec.labelSize)) + 12.0f;
    const float bottom = big ? 160.0f : spec.body + 52.0f;
    cxL = halfW;
    cyL = top;
    setBounds (juce::roundToInt (cx - halfW), juce::roundToInt (cy - top), juce::roundToInt (2.0f * halfW), juce::roundToInt (top + bottom));
}

juce::Point<float> FaceKnob::getKnobCentre() const
{
    return { (float) getX() + cxL, (float) getY() + cyL };
}

void FaceKnob::resized()
{
    const float ro = spec.track + spec.ringW * 0.5f + 1.0f;
    slider.setBounds (juce::Rectangle<float> (2.0f * ro, 2.0f * ro).withCentre ({ cxL, cyL }).getSmallestIntegerContainer());
}

void FaceKnob::paint (juce::Graphics& g)
{
    const float cx = cxL, cy = cyL;
    const auto value = slider.getTextFromValue (slider.getValue());
    if (kind == Kind::Row)
    {
        // the name beside the knob (11 px bold, 1.6 px spacing; its CSS box 7 px above the centre line)
        const bool touched = slider.isMouseOverOrDragging();
        const auto f = font (Weight::Bold, 11.0f, touched ? 0.4f : 1.6f);
        const auto t = touched ? value : name;
        const float base = cy - 7.0f + 11.0f * 0.992f;
        if (nameLeft) drawText (g, t, cx - 27.0f - 1.6f, base, f, col::ink, Anchor::End);
        else drawText (g, t, cx + 27.0f, base, f, col::ink, Anchor::Start);
        return;
    }
    const bool big = kind == Kind::Big;
    if (! dots.empty())
    {
        g.setColour (col::ink.withAlpha (0.45f));
        const float dr = spec.track + spec.ringW + 4.0f;
        for (float d : dots)
        {
            const auto p = polar (cx, cy, dr, -135.0f + 270.0f * d);
            g.fillEllipse (p.x - 1.4f, p.y - 1.4f, 2.8f, 2.8f);
        }
    }
    const auto mf = font (Weight::SemiBold, spec.labelSize, 0.0f);
    for (const auto& m : scale)
    {
        float a = -135.0f + 270.0f * m.pos;
        if (! big && std::abs (a) > 120.0f) a = std::copysign (124.0f, a);   // the ends tucked up, clear of the name
        const auto p = polar (cx, cy, spec.labelR, a);
        drawText (g, m.text, p.x, p.y + spec.labelSize * 0.36f, mf, col::ink.withAlpha (0.72f));
    }
    // CSS boxes: the name's top at cy + 122 (big) or under the knob, the value's 20 (big) or 15 px lower
    if (big)
    {
        drawText (g, name, cx, cy + 122.0f + 14.0f * 0.992f, font (Weight::Bold, 14.0f, 2.6f), col::ink);
        drawText (g, value, cx, cy + 142.0f + 12.0f * 0.992f, font (Weight::SemiBold, 12.0f, 0.0f), col::ink.withAlpha (0.72f));
    }
    else
    {
        const float ny = cy + spec.body + 22.0f;
        drawText (g, name, cx, ny + 11.0f * 0.992f, font (Weight::Bold, 11.0f, 2.0f), col::ink);
        drawText (g, value, cx, ny + 15.0f + 11.0f * 0.992f, font (Weight::SemiBold, 11.0f, 0.0f), col::ink.withAlpha (0.72f));
    }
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
    // the mockup's meter: a 230 px box, the face r = 110 at its centre, the whole scaled to the component
    g.addTransform (juce::AffineTransform::translation (115.0f - kRadius, 115.0f - kRadius).scaled ((float) getWidth() / 230.0f));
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
              (on ? col::salmonDk : col::white).withMultipliedAlpha (alpha));
}

} // namespace cc::ui
