#include "PedalArt.h"
#include <vector>

namespace bru::ui::art
{
namespace
{
    constexpr float pi = juce::MathConstants<float>::pi;
    constexpr float twoPi = juce::MathConstants<float>::twoPi;

    juce::Path disc (juce::Point<float> c, float r)
    {
        juce::Path p;
        p.addEllipse (circle (c, r));
        return p;
    }

    /** Box blur of one direction of a w x h field, with the edges held. */
    void boxBlur (std::vector<float>& data, int w, int h, int radius, bool horizontal)
    {
        if (radius <= 0 || w <= 0 || h <= 0)
            return;

        const int n = horizontal ? w : h, lines = horizontal ? h : w;
        const int step = horizontal ? 1 : w;
        const float norm = 1.0f / (float) (2 * radius + 1);
        std::vector<float> line ((size_t) n);

        for (int l = 0; l < lines; ++l)
        {
            float* p = data.data() + (horizontal ? (size_t) l * (size_t) w : (size_t) l);
            auto at = [p, step, n] (int i) { return p[(size_t) (juce::jlimit (0, n - 1, i) * step)]; };

            float sum = 0.0f;
            for (int i = -radius; i <= radius; ++i)
                sum += at (i);
            for (int i = 0; i < n; ++i)
            {
                line[(size_t) i] = sum * norm;
                sum += at (i + radius + 1) - at (i - radius);
            }
            for (int i = 0; i < n; ++i)
                p[(size_t) (i * step)] = line[(size_t) i];
        }
    }

    void normalise (std::vector<float>& data)
    {
        if (data.empty())
            return;
        double mean = 0.0, sq = 0.0;
        for (auto v : data)
            mean += v;
        mean /= (double) data.size();
        for (auto v : data)
            sq += ((double) v - mean) * ((double) v - mean);
        const auto sd = (float) std::sqrt (sq / (double) data.size());
        const auto m = (float) mean;
        const float k = sd > 1.0e-9f ? 1.0f / sd : 0.0f;
        for (auto& v : data)
            v = (v - m) * k;
    }

    std::vector<float> noiseField (int w, int h, juce::Random& rng)
    {
        std::vector<float> f ((size_t) w * (size_t) h);
        for (auto& v : f)
            v = rng.nextFloat() - 0.5f;
        return f;
    }

    juce::uint8 to8 (float v) noexcept { return (juce::uint8) juce::jlimit (0, 255, juce::roundToInt (v)); }

    /** Gradient across a cylinder lying in the plane, axis along 'dir': lit on the edge that
        faces the light, a bright specular band, dark on the far edge. */
    juce::ColourGradient cylinderShade (juce::Point<float> mid, juce::Point<float> dir, float halfWidth,
                                        juce::Colour base, float shine)
    {
        const juce::Point<float> n (-dir.y, dir.x);
        // Which edge faces the light?
        const bool plusLit = n.x * lightX + n.y * lightY > 0.0f;
        const auto lit = plusLit ? n : -n;
        const auto a = mid + lit * halfWidth, b = mid - lit * halfWidth;
        juce::ColourGradient cg (base.brighter (0.25f), a.x, a.y, base.darker (0.9f), b.x, b.y, false);
        cg.addColour (0.18, base.interpolatedWith (juce::Colours::white, shine));
        cg.addColour (0.32, base.brighter (0.1f));
        cg.addColour (0.70, base.darker (0.35f));
        return cg;
    }

    /** A rectangle in a plug's own frame (u along the axis from 'origin', v across). */
    juce::Path segment (juce::Point<float> origin, juce::Point<float> dir, float u0, float u1, float w0, float w1, float round = 0.0f)
    {
        juce::Path p;
        if (round > 0.0f)
        {
            p.addRoundedRectangle (u0, -0.5f * w0, u1 - u0, w0, round);
        }
        else
        {
            p.startNewSubPath (u0, -0.5f * w0);
            p.lineTo (u1, -0.5f * w1);
            p.lineTo (u1, 0.5f * w1);
            p.lineTo (u0, 0.5f * w0);
            p.closeSubPath();
        }
        p.applyTransform (juce::AffineTransform::rotation (std::atan2 (dir.y, dir.x)).translated (origin));
        return p;
    }

    /** Lines across a plug segment (grip ridges, collar grooves). */
    void ridges (juce::Graphics& g, juce::Point<float> origin, juce::Point<float> dir, float u0, float u1, float width,
                 int count, juce::Colour dark, juce::Colour light, float thickness)
    {
        const juce::Point<float> n (-dir.y, dir.x);
        for (int i = 0; i < count; ++i)
        {
            const float u = u0 + (u1 - u0) * ((float) i + 0.5f) / (float) count;
            const auto m = origin + dir * u;
            const auto a = m + n * (0.5f * width * 0.92f), b = m - n * (0.5f * width * 0.92f);
            g.setColour (dark);
            g.drawLine ({ a, b }, thickness);
            g.setColour (light);
            const auto off = dir * (-thickness * 0.8f);
            g.drawLine ({ a + off, b + off }, thickness * 0.5f);
        }
    }

    void hexFacets (juce::Graphics& g, juce::Point<float> c, float r, float rotation, juce::Colour dark, juce::Colour bright)
    {
        const float ri = r * 0.8f;
        for (int i = 0; i < 6; ++i)
        {
            const float a0 = rotation + (float) i * twoPi / 6.0f, a1 = a0 + twoPi / 6.0f;
            const float am = 0.5f * (a0 + a1);
            juce::Path facet;
            facet.startNewSubPath (polar (c, a0, r));
            facet.lineTo (polar (c, a1, r));
            facet.lineTo (polar (c, a1, ri));
            facet.lineTo (polar (c, a0, ri));
            facet.closeSubPath();
            const float f = facing (std::sin (am), -std::cos (am));
            g.setColour (dark.interpolatedWith (bright, std::pow (f, 1.6f)));
            g.fillPath (facet);
        }
        juce::Path top;
        top.addPolygon (c, 6, ri, rotation);
        juce::ColourGradient tg (bright.darker (0.05f), c.x - ri, c.y - ri, dark.brighter (0.4f), c.x + ri, c.y + ri, false);
        tg.addColour (0.45, bright.darker (0.35f));
        g.setGradientFill (tg);
        g.fillPath (top);
        juce::Path outline;
        outline.addPolygon (c, 6, r, rotation);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.strokePath (outline, juce::PathStrokeType (0.6f));
    }
} // namespace

//==============================================================================
void shadow (juce::Graphics& g, const juce::Path& p, juce::Point<float> offset, float blur, float alpha)
{
    if (alpha <= 0.0f || p.isEmpty())
        return;
    juce::Path s (p);
    s.applyTransform (juce::AffineTransform::translation (offset.x, offset.y));
    juce::DropShadow (juce::Colours::black.withAlpha (juce::jlimit (0.0f, 1.0f, alpha)),
                      juce::jmax (1, juce::roundToInt (blur)), {}).drawForPath (g, s);
}

//==============================================================================
juce::Colour lacquer (float t) noexcept
{
    struct Stop { float t, r, g, b; };
    static constexpr Stop stops[] = {
        { 0.00f, 112.0f,  46.0f, 158.0f },   // violet
        { 0.40f,  84.0f,  36.0f, 140.0f },   // plum
        { 0.75f,  50.0f,  38.0f, 128.0f },
        { 1.00f,  30.0f,  44.0f, 124.0f },   // indigo
    };
    t = juce::jlimit (0.0f, 1.0f, t);
    for (size_t i = 1; i < std::size (stops); ++i)
        if (t <= stops[i].t)
        {
            const auto& a = stops[i - 1];
            const auto& b = stops[i];
            const float k = (t - a.t) / (b.t - a.t);
            return juce::Colour (to8 (a.r + (b.r - a.r) * k), to8 (a.g + (b.g - a.g) * k), to8 (a.b + (b.b - a.b) * k));
        }
    return juce::Colour (30, 44, 124);
}

juce::Image flakePaint (int w, int h, float ppu, juce::int64 seed, juce::Point<float> highlight)
{
    w = juce::jmax (1, w);
    h = juce::jmax (1, h);
    juce::Random rng (seed);

    // A jittered grid of flakes; every pixel belongs to the nearest flake centre, which gives
    // irregular platelets with crisp edges, like real flake under lacquer.
    const float cell = juce::jmax (1.5f, 1.3f * ppu);
    const int gw = (int) std::ceil ((float) w / cell) + 2, gh = (int) std::ceil ((float) h / cell) + 2;
    struct Flake { float x, y, lum, spark, tint; };
    std::vector<Flake> flakes ((size_t) gw * (size_t) gh);
    for (int j = 0; j < gh; ++j)
        for (int i = 0; i < gw; ++i)
        {
            auto& f = flakes[(size_t) j * (size_t) gw + (size_t) i];
            f.x = ((float) i - 1.0f + 0.1f + 0.8f * rng.nextFloat()) * cell;
            f.y = ((float) j - 1.0f + 0.1f + 0.8f * rng.nextFloat()) * cell;
            f.lum = rng.nextFloat();
            f.spark = std::pow (rng.nextFloat(), 11.0f);
            f.tint = rng.nextFloat() * 2.0f - 1.0f;
        }

    // A slow swirl in the lacquer's depth, so the colour is not too perfect.
    auto swirl = noiseField (juce::jmax (1, w / 4), juce::jmax (1, h / 4), rng);
    const int sw = juce::jmax (1, w / 4), sh = juce::jmax (1, h / 4);
    boxBlur (swirl, sw, sh, juce::jmax (1, juce::roundToInt (6.0f * ppu / 4.0f)), true);
    boxBlur (swirl, sw, sh, juce::jmax (1, juce::roundToInt (6.0f * ppu / 4.0f)), false);
    boxBlur (swirl, sw, sh, juce::jmax (1, juce::roundToInt (10.0f * ppu / 4.0f)), true);
    boxBlur (swirl, sw, sh, juce::jmax (1, juce::roundToInt (10.0f * ppu / 4.0f)), false);
    normalise (swirl);

    const float hx = highlight.x * (float) w, hy = highlight.y * (float) h;
    const float spread = 0.34f * (float) juce::jmax (w, h);

    juce::Image img (juce::Image::RGB, w, h, false);
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
    {
        const int cy = (int) ((float) y / cell) + 1;
        for (int x = 0; x < w; ++x)
        {
            const int cx = (int) ((float) x / cell) + 1;
            float d1 = 1.0e9f, d2 = 1.0e9f;
            const Flake* near = nullptr;
            for (int j = cy - 1; j <= cy + 1; ++j)
                for (int i = cx - 1; i <= cx + 1; ++i)
                {
                    if (i < 0 || j < 0 || i >= gw || j >= gh)
                        continue;
                    const auto& f = flakes[(size_t) j * (size_t) gw + (size_t) i];
                    const float dx = f.x - (float) x, dy = f.y - (float) y, d = dx * dx + dy * dy;
                    if (d < d1) { d2 = d1; d1 = d; near = &f; }
                    else if (d < d2) d2 = d;
                }

            const float edge = juce::jlimit (0.0f, 1.0f, (std::sqrt (d2) - std::sqrt (d1)) / (0.35f * cell));
            const float ddx = ((float) x - hx) / spread, ddy = ((float) y - hy) / spread;
            const float hl = std::exp (-(ddx * ddx + ddy * ddy));

            const float t = juce::jlimit (0.0f, 1.0f, 0.88f * (float) y / (float) h + 0.12f * (float) x / (float) w);
            const auto base = lacquer (t);
            const float sv = swirl[(size_t) juce::jmin (sh - 1, y / 4) * (size_t) sw + (size_t) juce::jmin (sw - 1, x / 4)];

            const float lum = (0.44f + 0.30f * near->lum + 0.05f * sv) * (0.8f + 0.2f * edge) + 0.32f * hl;
            const float spark = near->spark * (0.35f + 2.6f * hl) * edge;
            const float r = (float) base.getRed()   * (lum + 0.10f * near->tint) + 255.0f * spark * 0.9f;
            const float gr = (float) base.getGreen() * lum + 255.0f * spark * 0.75f;
            const float b = (float) base.getBlue()  * (lum - 0.06f * near->tint) + 255.0f * spark;
            bd.setPixelColour (x, y, juce::Colour (to8 (r), to8 (gr), to8 (b)));
        }
    }
    return img;
}

juce::Image boardCarpet (int w, int h, float ppu, juce::int64 seed)
{
    w = juce::jmax (1, w);
    h = juce::jmax (1, h);
    juce::Random rng (seed);
    auto px = [ppu] (float units) { return juce::jmax (1, juce::roundToInt (units * ppu)); };

    auto fibres = noiseField (w, h, rng);
    boxBlur (fibres, w, h, px (0.7f), true);
    boxBlur (fibres, w, h, px (0.7f), false);
    normalise (fibres);
    auto loops = noiseField (w, h, rng);
    boxBlur (loops, w, h, px (2.2f), true);
    boxBlur (loops, w, h, px (2.2f), false);
    normalise (loops);

    juce::Image img (juce::Image::RGB, w, h, false);
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t i = (size_t) y * (size_t) w + (size_t) x;
            float v = 2.6f * fibres[i] + 3.2f * loops[i];
            if (rng.nextFloat() < 0.0025f)
                v += 14.0f;   // a stray light fibre
            bd.setPixelColour (x, y, juce::Colour (to8 (23.0f + v), to8 (24.0f + v), to8 (28.0f + v * 1.05f)));
        }
    return img;
}

//==============================================================================
void enclosureShadow (juce::Graphics& g, juce::Rectangle<float> body, float corner)
{
    juce::Path outline;
    outline.addRoundedRectangle (body, corner);
    shadow (g, outline, { 10.0f, 18.0f }, 34.0f, 0.75f);
    shadow (g, outline, { 3.0f, 5.0f }, 9.0f, 0.8f);
}

juce::Path enclosure (juce::Graphics& g, juce::Rectangle<float> body, float corner, const juce::Image& paint)
{
    juce::Path outline;
    outline.addRoundedRectangle (body, corner);

    // The rounded die-cast edge, painted like the top: it turns towards the light on the top
    // left and away from it on the bottom right.
    {
        juce::ColourGradient edge (lacquer (0.0f).brighter (0.55f), body.getX(), body.getY(),
                                   lacquer (1.0f).darker (0.75f), body.getRight(), body.getBottom(), false);
        edge.addColour (0.35, lacquer (0.3f).brighter (0.1f));
        edge.addColour (0.65, lacquer (0.75f).darker (0.3f));
        g.setGradientFill (edge);
        g.fillPath (outline);
    }

    const float rim = 10.0f;
    const auto face = body.reduced (rim);
    const float faceCorner = juce::jmax (3.0f, corner - rim * 0.75f);
    juce::Path top;
    top.addRoundedRectangle (face, faceCorner);

    // The lacquer on the curve catches the lamp in a bright line, and goes deep on the far side.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (outline);
        juce::Path mid;
        mid.addRoundedRectangle (body.reduced (rim * 0.42f), corner - rim * 0.3f);
        juce::ColourGradient spec (juce::Colours::white.withAlpha (0.6f), body.getX(), body.getY(),
                                   juce::Colours::white.withAlpha (0.0f), body.getCentreX() + body.getWidth() * 0.15f, body.getCentreY(), false);
        spec.addColour (0.25, juce::Colour (0xffe8d8ff).withAlpha (0.35f));
        g.setGradientFill (spec);
        g.strokePath (mid, juce::PathStrokeType (rim * 0.28f));
        juce::ColourGradient deep (juce::Colours::black.withAlpha (0.0f), body.getCentreX(), body.getCentreY(),
                                   juce::Colours::black.withAlpha (0.5f), body.getRight(), body.getBottom(), false);
        g.setGradientFill (deep);
        g.strokePath (mid, juce::PathStrokeType (rim * 0.75f));
    }
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.strokePath (outline, juce::PathStrokeType (1.0f));

    // The flat top.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (top);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (paint, face);

        // Light falling off towards the bottom right.
        juce::ColourGradient fall (juce::Colours::white.withAlpha (0.06f), face.getX(), face.getY(),
                                   juce::Colours::black.withAlpha (0.24f), face.getRight(), face.getBottom(), false);
        fall.addColour (0.45, juce::Colours::transparentBlack);
        g.setGradientFill (fall);
        g.fillRect (face);
    }

    // Where the flat top breaks into the rounded edge.
    g.setColour (juce::Colours::black.withAlpha (0.3f));
    g.strokePath (top, juce::PathStrokeType (1.0f), juce::AffineTransform::translation (0.5f, 0.7f));
    g.setColour (juce::Colour (0xfff0e4ff).withAlpha (0.3f));
    g.strokePath (top, juce::PathStrokeType (0.8f), juce::AffineTransform::translation (-0.5f, -0.7f));
    return top;
}

void clearCoat (juce::Graphics& g, juce::Rectangle<float> face)
{
    // The lamp's broad reflection in the gloss.
    {
        const auto c = face.getRelativePoint (0.3f, 0.2f);
        juce::ColourGradient lamp (juce::Colours::white.withAlpha (0.10f), c.x, c.y,
                                   juce::Colours::white.withAlpha (0.0f), c.x + face.getWidth() * 0.75f, c.y, true);
        lamp.addColour (0.4, juce::Colours::white.withAlpha (0.04f));
        g.setGradientFill (lamp);
        g.fillRect (face);
    }

    // A window's reflection: a soft-edged slanted pane across the top left corner.
    {
        juce::Path pane;
        const float x0 = face.getX() - 0.1f * face.getWidth(), y0 = face.getY() - 0.05f * face.getHeight();
        pane.startNewSubPath (x0 + 0.18f * face.getWidth(), y0);
        pane.lineTo (x0 + 0.52f * face.getWidth(), y0);
        pane.lineTo (x0 + 0.24f * face.getWidth(), y0 + 0.42f * face.getHeight());
        pane.lineTo (x0 - 0.1f * face.getWidth(), y0 + 0.42f * face.getHeight());
        pane.closeSubPath();
        juce::DropShadow (juce::Colours::white.withAlpha (0.075f), juce::roundToInt (0.07f * face.getWidth()), {}).drawForPath (g, pane);

        // The window's mullion: a darker bar through it.
        juce::Path bar;
        bar.startNewSubPath (x0 + 0.33f * face.getWidth(), y0);
        bar.lineTo (x0 + 0.37f * face.getWidth(), y0);
        bar.lineTo (x0 + 0.09f * face.getWidth(), y0 + 0.42f * face.getHeight());
        bar.lineTo (x0 + 0.05f * face.getWidth(), y0 + 0.42f * face.getHeight());
        bar.closeSubPath();
        juce::DropShadow (juce::Colours::black.withAlpha (0.06f), juce::roundToInt (0.02f * face.getWidth()), {}).drawForPath (g, bar);
    }
}

//==============================================================================
void knobShadow (juce::Graphics& g, juce::Point<float> c, float r)
{
    shadow (g, disc (c, r), { 0.16f * r, 0.27f * r }, 0.42f * r, 0.62f);
    shadow (g, disc (c, r * 0.98f), { 0.04f * r, 0.07f * r }, 0.1f * r, 0.55f);
}

void knob (juce::Graphics& g, juce::Point<float> c, float r, float angle, bool hover)
{
    const auto hi = juce::Colour (0xfffffaf0), cream = juce::Colour (0xffefe4c8);
    const auto lo = juce::Colour (0xffb8a782), deep = juce::Colour (0xff6f6146);
    const auto pointer = juce::Colour (0xff24152c);

    // The skirt: a flat ring at the base with a rolled edge.
    {
        juce::ColourGradient sk (hi, c.x - 0.8f * r, c.y - 0.9f * r, lo, c.x + 0.8f * r, c.y + 0.9f * r, false);
        sk.addColour (0.5, cream.darker (0.04f));
        g.setGradientFill (sk);
        g.fillEllipse (circle (c, r));
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawEllipse (circle (c, r - 0.9f).translated (-0.25f, -0.35f), 0.7f);
        g.setColour (deep.withAlpha (0.85f));
        g.drawEllipse (circle (c, r), 0.8f);
    }

    // The fluted body: a cone from the skirt up to the cap, cut with rounded grooves. Each wall
    // of a groove faces a little sideways, so the flutes read as alternating light and shade.
    constexpr int flutes = 22;
    const float rBase = 0.82f * r, rCap = 0.6f * r;
    {
        juce::ColourGradient cone (hi, c.x - rBase, c.y - rBase, deep, c.x + rBase, c.y + rBase, false);
        cone.addColour (0.45, cream);
        g.setGradientFill (cone);
        g.fillEllipse (circle (c, rBase));
    }
    const float pitch = twoPi / (float) flutes;
    for (int i = 0; i < flutes; ++i)
    {
        for (int half = 0; half < 2; ++half)
        {
            const float a0 = (float) i * pitch + (float) half * 0.5f * pitch, a1 = a0 + 0.5f * pitch;
            const float am = 0.5f * (a0 + a1), side = half == 0 ? -1.0f : 1.0f;
            // Outward along the cone, tipped sideways by the groove wall.
            const float nx = 0.55f * std::sin (am) + side * 0.8f * std::cos (am);
            const float ny = -0.55f * std::cos (am) + side * 0.8f * std::sin (am);
            const float f = std::pow (facing (nx, ny), 1.4f);
            juce::Path wall;
            wall.startNewSubPath (polar (c, a0, rCap));
            wall.lineTo (polar (c, a0, rBase));
            wall.lineTo (polar (c, a1, rBase));
            wall.lineTo (polar (c, a1, rCap));
            wall.closeSubPath();
            g.setColour (deep.interpolatedWith (hi, 0.15f + 0.85f * f).withAlpha (0.9f));
            g.fillPath (wall);
        }
        // Groove bottom and ridge lines keep the flutes crisp.
        const float ag = (float) i * pitch + 0.5f * pitch, ar = (float) i * pitch;
        g.setColour (deep.withAlpha (0.45f));
        g.drawLine ({ polar (c, ag, rCap), polar (c, ag, rBase) }, 0.5f);
        g.setColour (hi.withAlpha (0.35f * facing (std::sin (ar), -std::cos (ar)) + 0.1f));
        g.drawLine ({ polar (c, ar, rCap), polar (c, ar, rBase) }, 0.45f);
    }
    g.setColour (deep.withAlpha (0.6f));
    g.drawEllipse (circle (c, rBase), 0.6f);

    // The cap: very slightly domed, satin.
    {
        juce::ColourGradient cap (hi, c.x - 0.7f * rCap, c.y - 0.8f * rCap, lo.darker (0.05f), c.x + rCap, c.y + rCap, false);
        cap.addColour (0.5, cream);
        g.setGradientFill (cap);
        g.fillEllipse (circle (c, rCap));
        juce::ColourGradient sheen (juce::Colours::white.withAlpha (hover ? 0.55f : 0.42f), c.x - 0.35f * rCap, c.y - 0.42f * rCap,
                                    juce::Colours::white.withAlpha (0.0f), c.x - 0.35f * rCap + 0.7f * rCap, c.y - 0.42f * rCap + 0.6f * rCap, true);
        g.setGradientFill (sheen);
        g.fillEllipse (circle (c, rCap));
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawEllipse (circle (c, rCap).translated (-0.3f, -0.4f), 0.7f);
        g.setColour (deep.withAlpha (0.75f));
        g.drawEllipse (circle (c, rCap).translated (0.3f, 0.45f), 0.7f);
    }

    // The pointer: a dark line engraved across the cap, and a short one on the skirt.
    {
        const auto a = polar (c, angle, 0.14f * rCap), b = polar (c, angle, 0.93f * rCap);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.drawLine ({ a.translated (-0.3f, -0.4f), b.translated (-0.3f, -0.4f) }, 0.12f * r);
        g.setColour (pointer);
        g.drawLine ({ a, b }, 0.1f * r);
        const auto s0 = polar (c, angle, 0.86f * r), s1 = polar (c, angle, 0.99f * r);
        g.drawLine ({ s0, s1 }, 0.08f * r);
    }
}

void toggle (juce::Graphics& g, juce::Point<float> c, float s, bool right, bool hover)
{
    const auto chromeDark = juce::Colour (0xff3d3f44), chromeBright = juce::Colour (0xfffbfbfd);

    // Hex nut on a thin washer
    shadow (g, disc (c, 1.08f * s), { 0.1f * s, 0.17f * s }, 0.25f * s, 0.65f);
    {
        juce::ColourGradient wg (juce::Colour (0xffe8e8ec), c.x - s, c.y - s, juce::Colour (0xff4a4c50), c.x + s, c.y + s, false);
        g.setGradientFill (wg);
        g.fillEllipse (circle (c, 1.08f * s));
    }
    hexFacets (g, c, s, 0.0f, chromeDark, chromeBright);

    // Threaded bushing
    const float rb = 0.6f * s;
    {
        juce::ColourGradient bg (juce::Colour (0xffe6e7ea), c.x - rb, c.y - rb, juce::Colour (0xff35373b), c.x + rb, c.y + rb, false);
        g.setGradientFill (bg);
        g.fillEllipse (circle (c, rb));
        for (int i = 0; i < 4; ++i)
        {
            const float rr = rb * (0.96f - 0.09f * (float) i);
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.drawEllipse (circle (c, rr).translated (0.2f, 0.3f), 0.6f);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.drawEllipse (circle (c, rr).translated (-0.2f, -0.3f), 0.45f);
        }
        g.setColour (juce::Colours::black.withAlpha (0.75f));
        g.fillEllipse (circle (c, 0.3f * s));
    }

    // The bat: a tapered chrome lever with a ball end, leaning out of the bushing towards the
    // side it is thrown to. It stands off the panel, so its shadow lands further away.
    const juce::Point<float> dir (right ? 1.0f : -1.0f, 0.0f);
    const float len = 1.75f * s, w0 = 0.44f * s, w1 = 0.3f * s, rBall = 0.28f * s;
    const auto tip = c + dir * len;
    juce::Path bat = segment (c - dir * (0.08f * s), dir, 0.0f, len + 0.08f * s, w0, w1);
    juce::Path ball = disc (tip, rBall);
    {
        juce::Path both (bat);
        both.addPath (ball);
        shadow (g, both, { 0.45f * s, 0.75f * s }, 0.3f * s, 0.55f);
    }
    g.setGradientFill (cylinderShade (c + dir * (0.5f * len), dir, 0.5f * w0, juce::Colour (0xffb8bac0), hover ? 0.95f : 0.85f));
    g.fillPath (bat);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.strokePath (bat, juce::PathStrokeType (0.5f));
    {
        juce::ColourGradient bg (juce::Colours::white, tip.x - 0.4f * rBall, tip.y - 0.5f * rBall,
                                 juce::Colour (0xff303236), tip.x + 0.9f * rBall, tip.y + 1.0f * rBall, true);
        bg.addColour (0.4, juce::Colour (0xffc9cbd0));
        g.setGradientFill (bg);
        g.fillEllipse (circle (tip, rBall));
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (circle (tip, rBall), 0.5f);
    }
}

//==============================================================================
void footswitch (juce::Graphics& g, juce::Point<float> c, float R, bool down, bool hover)
{
    const auto chromeDark = juce::Colour (0xff3d3f44), chromeBright = juce::Colour (0xfffbfbfd);

    // Flat washer
    shadow (g, disc (c, R), { 0.1f * R, 0.17f * R }, 0.3f * R, 0.7f);
    {
        juce::ColourGradient wg (juce::Colour (0xffeeeef0), c.x - R, c.y - R, juce::Colour (0xff4a4c50), c.x + R, c.y + R, false);
        wg.addColour (0.5, juce::Colour (0xff9fa1a6));
        g.setGradientFill (wg);
        g.fillEllipse (circle (c, R));
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (circle (c, R), 0.7f);
    }

    // Big hex nut
    juce::Path nut;
    nut.addPolygon (c, 6, R * 0.9f, 0.2f);
    shadow (g, nut, { 0.06f * R, 0.1f * R }, 0.14f * R, 0.55f);
    hexFacets (g, c, R * 0.9f, 0.2f, chromeDark, chromeBright);

    // Threaded bushing: fine rings
    const float rb = R * 0.56f;
    {
        juce::ColourGradient bg (juce::Colour (0xffe6e7ea), c.x - rb, c.y - rb, juce::Colour (0xff35373b), c.x + rb, c.y + rb, false);
        g.setGradientFill (bg);
        g.fillEllipse (circle (c, rb));
        for (int i = 0; i < 6; ++i)
        {
            const float rr = rb * (0.98f - 0.065f * (float) i);
            g.setColour (juce::Colours::black.withAlpha (0.28f));
            g.drawEllipse (circle (c, rr).translated (0.25f, 0.35f), 0.7f);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.drawEllipse (circle (c, rr).translated (-0.25f, -0.35f), 0.5f);
        }
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (circle (c, rb), 0.7f);
    }

    // Actuator: a polished dome that sinks a little when pressed
    const float ra = R * (down ? 0.33f : 0.37f);
    const auto ac = c.translated (down ? 0.3f : 0.0f, down ? 0.5f : 0.0f);
    shadow (g, disc (ac, ra), { 0.05f * R, 0.09f * R }, 0.1f * R, down ? 0.3f : 0.6f);
    {
        juce::ColourGradient dome (juce::Colours::white, ac.x - 0.45f * ra, ac.y - 0.55f * ra,
                                   juce::Colour (0xff2a2c30), ac.x + 0.9f * ra, ac.y + 1.0f * ra, true);
        dome.addColour (0.35, juce::Colour (0xffc9cbd0));
        dome.addColour (0.7, juce::Colour (0xff6e7177));
        g.setGradientFill (dome);
        g.fillEllipse (circle (ac, ra));
        if (down)
        {
            g.setColour (juce::Colours::black.withAlpha (0.2f));
            g.fillEllipse (circle (ac, ra));
        }
        g.setColour (juce::Colours::white.withAlpha (hover ? 0.95f : 0.85f));
        g.fillEllipse (ac.x - 0.55f * ra, ac.y - 0.62f * ra, 0.45f * ra, 0.3f * ra);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawEllipse (circle (ac, ra), 0.7f);
    }
}

//==============================================================================
void led (juce::Graphics& g, juce::Point<float> c, float rb, float lit)
{
    lit = juce::jlimit (0.0f, 1.0f, lit);
    shadow (g, disc (c, rb), { 0.1f * rb, 0.18f * rb }, 0.3f * rb, 0.6f);

    // Chrome bezel
    {
        juce::ColourGradient bz (juce::Colour (0xfff4f4f6), c.x - rb, c.y - rb, juce::Colour (0xff3a3c40), c.x + rb, c.y + rb, false);
        bz.addColour (0.5, juce::Colour (0xffa5a7ac));
        g.setGradientFill (bz);
        g.fillEllipse (circle (c, rb));
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawEllipse (circle (c, rb), 0.6f);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.drawEllipse (circle (c, rb * 0.7f), 0.8f);
    }

    // Lens: amber, the colour a bruise turns when it is on the mend.
    const float rl = rb * 0.64f;
    const auto off = juce::Colour (0xff4a3108), on = juce::Colour (0xffffb21e);
    {
        juce::ColourGradient lens (off.interpolatedWith (juce::Colour (0xfffff2c8), lit * 0.95f), c.x - 0.15f * rl, c.y - 0.2f * rl,
                                   off.darker (0.6f).interpolatedWith (on.darker (0.2f), lit), c.x + rl, c.y + rl, true);
        lens.addColour (0.45, off.interpolatedWith (on, lit));
        g.setGradientFill (lens);
        g.fillEllipse (circle (c, rl));
    }
    g.setColour (juce::Colours::white.withAlpha (0.65f));
    g.fillEllipse (c.x - 0.62f * rl, c.y - 0.7f * rl, 0.5f * rl, 0.34f * rl);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.drawEllipse (circle (c, rl), 0.6f);
}

void ledGlow (juce::Graphics& g, juce::Point<float> c, float rb, float lit)
{
    lit = juce::jlimit (0.0f, 1.0f, lit);
    if (lit <= 0.001f)
        return;
    const float r = rb * 6.5f;
    juce::ColourGradient glow (juce::Colour (0xffffc040).withAlpha (0.42f * lit), c.x, c.y,
                               juce::Colour (0xffffa020).withAlpha (0.0f), c.x + r, c.y, true);
    glow.addColour (0.18, juce::Colour (0xffffb83a).withAlpha (0.3f * lit));
    glow.addColour (0.45, juce::Colour (0xffff9a20).withAlpha (0.08f * lit));
    g.setGradientFill (glow);
    g.fillEllipse (circle (c, r));
}

//==============================================================================
void jackNut (juce::Graphics& g, juce::Point<float> at, juce::Point<float> dir, float size)
{
    auto nut = segment (at, dir, -0.06f * size, 0.16f * size, 0.95f * size, 0.95f * size);
    shadow (g, nut, { 2.0f, 3.5f }, 3.0f, 0.6f);
    const auto mid = at + dir * (0.05f * size);
    g.setGradientFill (cylinderShade (mid, { -dir.y, dir.x }, 0.11f * size, juce::Colour (0xffb9bbc0), 0.7f));
    g.fillPath (nut);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.strokePath (nut, juce::PathStrokeType (0.6f));
}

juce::Point<float> jackPlug (juce::Graphics& g, juce::Point<float> into, juce::Point<float> dir, float s)
{
    // In the plug's own frame: u along 'dir' from the jack opening, v across.
    const float uSleeve = 0.32f * s, uCollar = uSleeve + 0.42f * s, uBody = uCollar + 1.3f * s, uBoot = uBody + 0.75f * s;
    const float wSleeve = 0.4f * s, wCollar = 0.62f * s, wBody = 0.74f * s, wBootEnd = 0.36f * s;

    auto sleeve = segment (into, dir, 0.0f, uSleeve, wSleeve, wSleeve);
    auto collar = segment (into, dir, uSleeve, uCollar, wCollar, wCollar, 0.06f * s);
    auto body = segment (into, dir, uCollar, uBody, wBody, wBody, 0.12f * s);
    auto boot = segment (into, dir, uBody - 0.05f * s, uBoot, wBody * 0.86f, wBootEnd);

    juce::Path all;
    all.addPath (sleeve); all.addPath (collar); all.addPath (body); all.addPath (boot);
    shadow (g, all, { 5.0f, 9.0f }, 7.0f, 0.65f);

    auto mid = [&] (float u) { return into + dir * u; };
    const auto nickel = juce::Colour (0xffc2c4c9), rubber = juce::Colour (0xff1e1e21);

    g.setGradientFill (cylinderShade (mid (0.5f * uSleeve), dir, 0.5f * wSleeve, nickel, 0.75f));
    g.fillPath (sleeve);
    g.setGradientFill (cylinderShade (mid (0.5f * (uSleeve + uCollar)), dir, 0.5f * wCollar, nickel.darker (0.1f), 0.8f));
    g.fillPath (collar);
    ridges (g, into, dir, uSleeve + 0.06f * s, uCollar - 0.06f * s, wCollar, 3,
            juce::Colours::black.withAlpha (0.35f), juce::Colours::white.withAlpha (0.3f), 0.7f);

    g.setGradientFill (cylinderShade (mid (0.5f * (uCollar + uBody)), dir, 0.5f * wBody, rubber, 0.28f));
    g.fillPath (body);
    ridges (g, into, dir, uCollar + 0.25f * s, uBody - 0.15f * s, wBody, 9,
            juce::Colours::black.withAlpha (0.55f), juce::Colours::white.withAlpha (0.07f), 1.1f);

    g.setGradientFill (cylinderShade (mid (0.5f * (uBody + uBoot)), dir, 0.5f * wBody * 0.86f, rubber.brighter (0.05f), 0.22f));
    g.fillPath (boot);
    ridges (g, into, dir, uBody + 0.1f * s, uBoot - 0.05f * s, wBody * 0.62f, 6,
            juce::Colours::black.withAlpha (0.5f), juce::Colours::white.withAlpha (0.05f), 0.9f);

    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.strokePath (all, juce::PathStrokeType (0.6f));
    return mid (uBoot);
}

juce::Point<float> dcPlug (juce::Graphics& g, juce::Point<float> into, juce::Point<float> dir, float s)
{
    const float uSleeve = 0.22f * s, uBody = uSleeve + 1.05f * s, uBoot = uBody + 0.45f * s;
    const float wSleeve = 0.34f * s, wBody = 0.5f * s, wBootEnd = 0.26f * s;
    auto sleeve = segment (into, dir, 0.0f, uSleeve, wSleeve, wSleeve);
    auto body = segment (into, dir, uSleeve, uBody, wBody, wBody, 0.1f * s);
    auto boot = segment (into, dir, uBody - 0.04f * s, uBoot, wBody * 0.85f, wBootEnd);
    juce::Path all;
    all.addPath (sleeve); all.addPath (body); all.addPath (boot);
    shadow (g, all, { 4.0f, 7.0f }, 6.0f, 0.6f);

    auto mid = [&] (float u) { return into + dir * u; };
    g.setGradientFill (cylinderShade (mid (0.5f * uSleeve), dir, 0.5f * wSleeve, juce::Colour (0xffb8babf), 0.7f));
    g.fillPath (sleeve);
    g.setGradientFill (cylinderShade (mid (0.5f * (uSleeve + uBody)), dir, 0.5f * wBody, juce::Colour (0xff1b1b1e), 0.3f));
    g.fillPath (body);
    g.setGradientFill (cylinderShade (mid (0.5f * (uBody + uBoot)), dir, 0.4f * wBody, juce::Colour (0xff1e1e21), 0.2f));
    g.fillPath (boot);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.strokePath (all, juce::PathStrokeType (0.6f));
    return mid (uBoot);
}

void cable (juce::Graphics& g, const juce::Path& path, float t)
{
    juce::Path outline;
    juce::PathStrokeType (t, juce::PathStrokeType::curved, juce::PathStrokeType::butt).createStrokedPath (outline, path);
    shadow (g, outline, { 6.0f, 11.0f }, 9.0f, 0.6f);
    g.setColour (juce::Colour (0xff09090a));
    g.strokePath (path, juce::PathStrokeType (t, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    g.setColour (juce::Colour (0xff1c1c1f));
    g.strokePath (path, juce::PathStrokeType (t * 0.72f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    g.setColour (juce::Colours::white.withAlpha (0.13f));
    g.strokePath (path, juce::PathStrokeType (t * 0.22f, juce::PathStrokeType::curved, juce::PathStrokeType::butt),
                  juce::AffineTransform::translation (lightX * t * 0.22f, lightY * t * 0.22f));
}

//==============================================================================
void trimKnob (juce::Graphics& g, juce::Point<float> c, float r, float angle, bool hover)
{
    shadow (g, disc (c, r), { 0.12f * r, 0.2f * r }, 0.3f * r, 0.6f);
    juce::ColourGradient body (juce::Colour (0xff4a4a4e), c.x - r, c.y - r, juce::Colour (0xff060607), c.x + r, c.y + r, false);
    g.setGradientFill (body);
    g.fillEllipse (circle (c, r));
    constexpr int teeth = 24;
    for (int i = 0; i < teeth; ++i)
    {
        const float a = (float) i * twoPi / (float) teeth;
        const float f = std::pow (facing (std::sin (a), -std::cos (a)), 3.0f);
        g.setColour (juce::Colour (0xff0b0b0c).interpolatedWith (juce::Colour (0xff7d7d82), f * 0.8f));
        g.drawLine ({ polar (c, a, r * 0.84f), polar (c, a, r * 0.99f) }, juce::jmax (0.6f, r * 0.09f));
    }
    juce::ColourGradient cap (juce::Colour (0xff303033), c.x - r * 0.6f, c.y - r * 0.6f, juce::Colour (0xff0e0e0f), c.x + r * 0.6f, c.y + r * 0.6f, false);
    g.setGradientFill (cap);
    g.fillEllipse (circle (c, r * 0.74f));
    g.setColour (juce::Colours::white.withAlpha (hover ? 0.22f : 0.12f));
    g.drawEllipse (circle (c, r * 0.74f).translated (-0.3f, -0.4f), 0.7f);
    g.setColour (juce::Colour (0xffc9b0ff));
    g.drawLine ({ polar (c, angle, r * 0.2f), polar (c, angle, r * 0.8f) }, juce::jmax (1.0f, r * 0.13f));
}
} // namespace bru::ui::art
