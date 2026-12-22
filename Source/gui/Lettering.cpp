#include "Lettering.h"

namespace bru::ui::type
{
namespace
{
    constexpr float pi = juce::MathConstants<float>::pi;

    /** Builds one glyph's centrelines in a box 1 unit tall. */
    struct Glyph
    {
        juce::Path p;
        float w = 0.5f;

        void line (std::initializer_list<float> xy)
        {
            const float* v = xy.begin();
            const size_t n = xy.size() / 2;
            if (n < 2)
                return;
            p.startNewSubPath (v[0], v[1]);
            for (size_t i = 1; i < n; ++i)
                p.lineTo (v[2 * i], v[2 * i + 1]);
        }

        /** Arc from 'from' to 'to' (radians clockwise from 12 o'clock); joins the current path unless 'fresh'. */
        void arc (float cx, float cy, float rx, float ry, float from, float to, bool fresh)
        {
            p.addCentredArc (cx, cy, rx, ry, 0.0f, from, to, fresh);
        }

        void lineTo (float x, float y) { p.lineTo (x, y); }
        void ellipse (float x, float y, float ew, float eh) { p.addEllipse (x, y, ew, eh); }
        void dot (float x, float y) { p.addEllipse (x - 0.012f, y - 0.012f, 0.024f, 0.024f); }
    };

    Glyph glyph (juce::juce_wchar c)
    {
        Glyph g;
        switch (juce::CharacterFunctions::toUpperCase (c))
        {
            case 'A': g.w = 0.64f; g.line ({ 0, 1, 0.32f, 0, 0.64f, 1 }); g.line ({ 0.134f, 0.58f, 0.506f, 0.58f }); break;
            case 'B':
                g.w = 0.54f;
                g.line ({ 0, 0, 0, 1 });
                g.line ({ 0, 0, 0.27f, 0 });  g.arc (0.27f, 0.225f, 0.225f, 0.225f, 0, pi, false); g.lineTo (0, 0.45f);
                g.line ({ 0, 0.45f, 0.29f, 0.45f }); g.arc (0.29f, 0.725f, 0.25f, 0.275f, 0, pi, false); g.lineTo (0, 1);
                break;
            case 'C': g.w = 0.62f; g.arc (0.31f, 0.5f, 0.31f, 0.5f, 0.27f * pi, -1.27f * pi, true); break;
            case 'D':
                g.w = 0.6f;
                g.line ({ 0, 0, 0, 1 });
                g.line ({ 0, 0, 0.14f, 0 }); g.arc (0.14f, 0.5f, 0.46f, 0.5f, 0, pi, false); g.lineTo (0, 1);
                break;
            case 'E': g.w = 0.5f; g.line ({ 0.5f, 0, 0, 0, 0, 1, 0.5f, 1 }); g.line ({ 0, 0.47f, 0.4f, 0.47f }); break;
            case 'F': g.w = 0.48f; g.line ({ 0.48f, 0, 0, 0, 0, 1 }); g.line ({ 0, 0.47f, 0.38f, 0.47f }); break;
            case 'G':
                g.w = 0.64f;
                g.arc (0.32f, 0.5f, 0.32f, 0.5f, 0.27f * pi, -1.5f * pi, true);
                g.lineTo (0.36f, 0.5f);
                break;
            case 'H': g.w = 0.56f; g.line ({ 0, 0, 0, 1 }); g.line ({ 0.56f, 0, 0.56f, 1 }); g.line ({ 0, 0.5f, 0.56f, 0.5f }); break;
            case 'I': g.w = 0.0f; g.line ({ 0, 0, 0, 1 }); break;
            case 'J': g.w = 0.44f; g.line ({ 0.44f, 0, 0.44f, 0.72f }); g.arc (0.22f, 0.72f, 0.22f, 0.28f, 0.5f * pi, 1.4f * pi, false); break;
            case 'K': g.w = 0.54f; g.line ({ 0, 0, 0, 1 }); g.line ({ 0.54f, 0, 0, 0.56f }); g.line ({ 0.17f, 0.42f, 0.56f, 1 }); break;
            case 'L': g.w = 0.46f; g.line ({ 0, 0, 0, 1, 0.46f, 1 }); break;
            case 'M': g.w = 0.72f; g.line ({ 0, 1, 0, 0, 0.36f, 0.64f, 0.72f, 0, 0.72f, 1 }); break;
            case 'N': g.w = 0.58f; g.line ({ 0, 1, 0, 0, 0.58f, 1, 0.58f, 0 }); break;
            case 'O': g.w = 0.74f; g.ellipse (0, 0, 0.74f, 1); break;
            case 'P':
                g.w = 0.52f;
                g.line ({ 0, 1, 0, 0, 0.27f, 0 }); g.arc (0.27f, 0.25f, 0.25f, 0.25f, 0, pi, false); g.lineTo (0, 0.5f);
                break;
            case 'Q': g.w = 0.74f; g.ellipse (0, 0, 0.74f, 1); g.line ({ 0.44f, 0.7f, 0.76f, 1.04f }); break;
            case 'R':
                g.w = 0.54f;
                g.line ({ 0, 1, 0, 0, 0.27f, 0 }); g.arc (0.27f, 0.25f, 0.25f, 0.25f, 0, pi, false); g.lineTo (0, 0.5f);
                g.line ({ 0.24f, 0.5f, 0.54f, 1 });
                break;
            case 'S':
                g.w = 0.52f;
                g.arc (0.26f, 0.25f, 0.26f, 0.25f, 0.36f * pi, -pi, true);
                g.arc (0.26f, 0.75f, 0.26f, 0.25f, 0, 1.36f * pi, false);
                break;
            case 'T': g.w = 0.56f; g.line ({ 0, 0, 0.56f, 0 }); g.line ({ 0.28f, 0, 0.28f, 1 }); break;
            case 'U':
                g.w = 0.58f;
                g.line ({ 0, 0, 0, 0.68f }); g.arc (0.29f, 0.68f, 0.29f, 0.32f, 1.5f * pi, 0.5f * pi, false); g.lineTo (0.58f, 0);
                break;
            case 'V': g.w = 0.6f; g.line ({ 0, 0, 0.3f, 1, 0.6f, 0 }); break;
            case 'W': g.w = 0.92f; g.line ({ 0, 0, 0.23f, 1, 0.46f, 0.3f, 0.69f, 1, 0.92f, 0 }); break;
            case 'X': g.w = 0.56f; g.line ({ 0, 0, 0.56f, 1 }); g.line ({ 0.56f, 0, 0, 1 }); break;
            case 'Y': g.w = 0.58f; g.line ({ 0, 0, 0.29f, 0.5f, 0.58f, 0 }); g.line ({ 0.29f, 0.5f, 0.29f, 1 }); break;
            case 'Z': g.w = 0.52f; g.line ({ 0, 0, 0.52f, 0, 0, 1, 0.52f, 1 }); break;

            case '0': g.w = 0.5f; g.ellipse (0, 0, 0.5f, 1); break;
            case '1': g.w = 0.26f; g.line ({ 0, 0.18f, 0.24f, 0, 0.24f, 1 }); break;
            case '2':
                g.w = 0.5f;
                g.arc (0.25f, 0.26f, 0.25f, 0.26f, -0.4f * pi, 0.62f * pi, true);
                g.lineTo (0, 1); g.lineTo (0.5f, 1);
                break;
            case '3':
                g.w = 0.5f;
                g.arc (0.24f, 0.25f, 0.24f, 0.25f, -0.4f * pi, pi, true);
                g.arc (0.25f, 0.74f, 0.25f, 0.26f, 0, 1.4f * pi, false);
                break;
            case '4': g.w = 0.54f; g.line ({ 0.4f, 1, 0.4f, 0, 0, 0.7f, 0.54f, 0.7f }); break;
            case '5':
                g.w = 0.5f;
                g.line ({ 0.46f, 0, 0.06f, 0, 0.03f, 0.46f });
                g.arc (0.24f, 0.7f, 0.26f, 0.3f, -0.25f * pi, 1.35f * pi, false);
                break;
            case '6': g.w = 0.5f; g.ellipse (0, 0.42f, 0.5f, 0.58f); g.arc (0.5f, 0.71f, 0.5f, 0.71f, 1.5f * pi, 1.93f * pi, true); break;
            case '7': g.w = 0.5f; g.line ({ 0, 0, 0.5f, 0, 0.16f, 1 }); break;
            case '8': g.w = 0.5f; g.ellipse (0.03f, 0, 0.44f, 0.46f); g.ellipse (0, 0.46f, 0.5f, 0.54f); break;
            case '9': g.w = 0.5f; g.ellipse (0, 0, 0.5f, 0.58f); g.arc (0, 0.29f, 0.5f, 0.71f, 0.5f * pi, 0.93f * pi, true); break;

            case '.': g.w = 0.0f; g.dot (0, 0.985f); break;
            case 0x00b7: g.w = 0.0f; g.dot (0, 0.5f); break;   // middle dot
            case '-': g.w = 0.34f; g.line ({ 0, 0.5f, 0.34f, 0.5f }); break;
            case '+': g.w = 0.5f; g.line ({ 0, 0.5f, 0.5f, 0.5f }); g.line ({ 0.25f, 0.25f, 0.25f, 0.75f }); break;
            case '/': g.w = 0.4f; g.line ({ 0, 1, 0.4f, 0 }); break;
            case '<': g.w = 0.4f; g.line ({ 0.4f, 0.15f, 0, 0.5f, 0.4f, 0.85f }); break;
            case '>': g.w = 0.4f; g.line ({ 0, 0.15f, 0.4f, 0.5f, 0, 0.85f }); break;
            default:  g.w = 0.38f; break;   // space and anything we do not draw
        }
        return g;
    }
} // namespace

float centrelines (juce::Path& out, const juce::String& text, float tracking)
{
    float x = 0.0f;
    bool first = true;
    for (auto c : text)
    {
        if (! first)
            x += tracking;
        first = false;
        const auto g = glyph (c);
        out.addPath (g.p, juce::AffineTransform::translation (x, 0.0f));
        x += g.w;
    }
    return x;
}

float width (const juce::String& text, float cap, float tracking)
{
    juce::Path p;
    return centrelines (p, text, tracking) * cap;
}

juce::Path lettering (const juce::String& text, juce::Point<float> anchor, float cap, float weight, float tracking,
                      Align align, float slant)
{
    juce::Path centre;
    const float w = centrelines (centre, text, tracking) * cap;
    float x = anchor.x;
    if (align == Align::centre) x -= 0.5f * w;
    if (align == Align::right)  x -= w;

    // Lean about the baseline, so a slanted line still starts and ends where a straight one would.
    const auto place = juce::AffineTransform::shear (-slant, 0.0f).translated (slant, 0.0f)
                           .scaled (cap).translated (x, anchor.y);
    juce::Path outline;
    juce::PathStrokeType (weight * cap, juce::PathStrokeType::curved, juce::PathStrokeType::butt)
        .createStrokedPath (outline, centre, place, 6.0f);
    return outline;
}

juce::Path sparkle (juce::Point<float> c, float r)
{
    // Concave sides: each point is a pair of quadratic curves pulled in towards the centre.
    juce::Path p;
    const float k = 0.12f * r;
    p.startNewSubPath (c.x, c.y - r);
    p.quadraticTo (c.x + k, c.y - k, c.x + 0.62f * r, c.y);
    p.quadraticTo (c.x + k, c.y + k, c.x, c.y + r);
    p.quadraticTo (c.x - k, c.y + k, c.x - 0.62f * r, c.y);
    p.quadraticTo (c.x - k, c.y - k, c.x, c.y - r);
    p.closeSubPath();
    return p;
}
} // namespace bru::ui::type

