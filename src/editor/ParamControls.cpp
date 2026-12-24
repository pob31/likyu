/*
    This file is part of Likyu — https://github.com/pob31/likyu

    Copyright (C) 2026 Pierre-Olivier Boulant

    Likyu is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, either version 3 of the License, or (at your option) any later
    version. Likyu is distributed in the hope that it will be useful, but
    WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
    or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
    (LICENSE, at the repository root) for more details.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "ParamControls.h"

#include "Accessibility.h"
#include "Palette.h"
#include "QGestures.h"

#include <core/ValueText.h>
#include <dsp/Math.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace likyu::editor
{
    namespace
    {
        constexpr float labelHeight = 13.0f;
        constexpr float textHeight = 15.0f;
        constexpr float labelFont = 11.0f;

        /** The dial's arc: 315 degrees, open at the bottom, as WFS-DIY's. */
        constexpr float arcRange = 315.0f * juce::MathConstants<float>::pi / 180.0f;
        constexpr float arcStart = -0.5f * arcRange;

        /** How far a wheel's step and a fine drag go. */
        constexpr double wheelStep = 0.1;
        constexpr double fineFactor = 0.1;

        juce::Font fontOf (float height)
        {
            return juce::Font (juce::FontOptions (height));
        }

        /** Its value 0 is inside its range and not at an end: the arc grows from there. */
        bool isBipolar (const dsp::ParamSpec& spec) noexcept
        {
            return spec.skew == dsp::ParamSkew::linear && spec.minimum < 0.0 && spec.maximum > 0.0;
        }
    }

    //==========================================================================
    ParamControl::ParamControl (Host& hostIn, int indexIn, juce::String labelIn, juce::Colour accentIn)
        : host (hostIn), index (indexIn), label (std::move (labelIn)), accent (accentIn)
    {
        // "Band 3 Gain": for a screen reader, which does not see the column.
        setTitle (juce::String (spec().name));
    }

    const dsp::ParamSpec& ParamControl::spec() const
    {
        // TEMPORARY: past the table, the transient shaper's constants (EditorHost.h).
        if (index >= dsp::numParams)
            return dsp::temporaryTransientSpecs()[static_cast<std::size_t> (index - dsp::numParams)];

        return dsp::parameterTable()[static_cast<std::size_t> (index)];
    }

    double ParamControl::value() const
    {
        return host.valueOf (index);
    }

    double ParamControl::normalised() const
    {
        return dsp::toNormalised (spec(), value());
    }

    void ParamControl::setOnce (double newValue)
    {
        host.beginGesture (index);
        host.setValue (index, newValue);
        host.endGesture (index);
        refresh();
    }

    void ParamControl::setDimmed (bool shouldBeDimmed)
    {
        if (dimmed != shouldBeDimmed)
        {
            dimmed = shouldBeDimmed;
            setAlpha (dimmed ? 0.4f : 1.0f);
        }
    }

    //==========================================================================
    ContinuousControl::ContinuousControl (Host& hostIn, int indexIn, juce::String labelIn, juce::Colour accentIn)
        : ParamControl (hostIn, indexIn, std::move (labelIn), accentIn)
    {
        text.setFont (fontOf (labelFont + 1.0f));
        text.setJustificationType (juce::Justification::centred);
        text.setColour (juce::Label::textColourId, palette::textPrimary);
        text.setColour (juce::Label::backgroundWhenEditingColourId, palette::plot);
        text.setColour (juce::Label::textWhenEditingColourId, palette::textPrimary);
        text.setColour (juce::Label::outlineWhenEditingColourId, accent);
        text.setMinimumHorizontalScale (0.7f);
        text.setEditable (true, false, false);

        text.onTextChange = [this] { typed (text.getText()); };

        // The control says its value itself.
        text.setAccessible (false);
        addAndMakeVisible (text);
    }

    ContinuousControl::~ContinuousControl()
    {
        endDrag();
    }

    void ContinuousControl::refresh()
    {
        const auto now = normalised();

        if (! read || ! dsp::exactlyEqual (now, shown))
        {
            shown = now;
            read = true;
            textChanged();
            repaint();
        }

        // Held back while it was being typed over, and the typing cancelled or left as it was.
        if (textDue)
            textChanged();
    }

    juce::String ContinuousControl::shownText() const
    {
        return core::valueText (spec(), value());
    }

    void ContinuousControl::textChanged()
    {
        textDue = true;

        if (! text.isBeingEdited())
            writeText();
    }

    void ContinuousControl::writeText()
    {
        textDue = false;
        text.setText (shownText(), juce::dontSendNotification);

        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }

    /*  With or without its unit, and with the ± that a span shows; clamped to
        the range by the reader. The text is then the value's again, whether
        the value moved, stayed or could not be read. */
    void ContinuousControl::typed (const juce::String& newText)
    {
        if (const auto wanted = core::valueFromText (spec(), newText.removeCharacters (juce::String::fromUTF8 ("\xc2\xb1"))))
            commit (*wanted);

        writeText();
    }

    namespace
    {
        /** A continuous control as a screen reader takes it: a slider in the parameter's units. */
        class SliderValue final : public juce::AccessibilityValueInterface
        {
        public:
            SliderValue (ContinuousControl& controlIn, Host& hostIn, const dsp::ParamSpec& specIn)
                : control (controlIn), host (hostIn), spec (specIn)
            {
            }

            bool isReadOnly() const override                            { return false; }
            double getCurrentValue() const override                     { return host.valueOf (control.parameterIndex()); }
            juce::String getCurrentValueAsString() const override       { return control.shownText(); }
            void setValueAsString (const juce::String& newText) override { control.typed (newText); }

            void setValue (double newValue) override
            {
                const auto index = control.parameterIndex();
                host.beginGesture (index);
                host.setValue (index, std::clamp (newValue, spec.minimum, spec.maximum));
                host.endGesture (index);
                control.refresh();
            }

            AccessibleValueRange getRange() const override
            {
                return { { spec.minimum, spec.maximum }, 0.01 * (spec.maximum - spec.minimum) };
            }

        private:
            ContinuousControl& control;
            Host& host;
            const dsp::ParamSpec& spec;
        };
    }

    std::unique_ptr<juce::AccessibilityHandler> ContinuousControl::createAccessibilityHandler()
    {
        return std::make_unique<juce::AccessibilityHandler> (
            *this, juce::AccessibilityRole::slider, juce::AccessibilityActions {},
            juce::AccessibilityHandler::Interfaces { std::make_unique<SliderValue> (*this, host, spec()) });
    }

    void ContinuousControl::beginDrag()
    {
        if (! dragging)
        {
            dragging = true;
            host.beginGesture (index);
        }
    }

    void ContinuousControl::dragTo (double normalisedValue)
    {
        host.setValue (index, dsp::fromNormalised (spec(), std::clamp (normalisedValue, 0.0, 1.0)));
        refresh();
    }

    void ContinuousControl::endDrag()
    {
        if (dragging)
        {
            dragging = false;
            host.endGesture (index);
        }
    }

    //==========================================================================
    ContinuousControl::PointerKey ContinuousControl::keyOf (const juce::MouseEvent& e) noexcept
    {
        return { e.source.isTouch(), e.source.getIndex() };
    }

    void ContinuousControl::mouseDown (const juce::MouseEvent& e)
    {
        // A pointer whose release never came is let go at the next lone press, as on the curve.
        if (juce::Desktop::getInstance().getNumDraggingMouseSources() <= 1)
            endDrag();

        pointerDown (keyOf (e), e.position, e.mods);
    }

    void ContinuousControl::mouseDrag (const juce::MouseEvent& e)
    {
        pointerMoved (keyOf (e), e.position, e.mods);
    }

    void ContinuousControl::mouseUp (const juce::MouseEvent& e)
    {
        pointerUp (keyOf (e));
    }

    /*  Two fingers on one dial: the angle from the one to the other is not a
        turn, and read as one it threw the value across its range. */
    void ContinuousControl::pointerDown (PointerKey key, juce::Point<float> at, juce::ModifierKeys mods)
    {
        if (dragging && holder != key)
            return;

        holder = key;
        pressed (at, mods);
    }

    void ContinuousControl::pointerMoved (PointerKey key, juce::Point<float> at, juce::ModifierKeys mods)
    {
        if (dragging && holder == key)
            moved (at, mods);
    }

    void ContinuousControl::pointerUp (PointerKey key)
    {
        if (holder == key)
            endDrag();
    }

    void ContinuousControl::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (dragging && holder != keyOf (e))
            return;

        endDrag();
        setOnce (spec().defaultValue);
    }

    void ContinuousControl::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        const auto turn = wheelTurn (wheel.deltaX, wheel.deltaY, e.mods.isShiftDown());

        if (! (std::abs (turn) > 0.0) || dragging)
            return;

        const auto step = turn * wheelStep * (e.mods.isShiftDown() ? fineFactor : 1.0);
        setOnce (dsp::fromNormalised (spec(), std::clamp (normalised() + step, 0.0, 1.0)));
    }

    //==========================================================================
    juce::Rectangle<float> ParamDial::dialArea() const
    {
        return getLocalBounds().toFloat().withTrimmedTop (labelHeight).withTrimmedBottom (textHeight).reduced (1.0f);
    }

    void ParamDial::setShowsWidth (bool shouldShowWidth)
    {
        showsWidth = shouldShowWidth;
        repaint();
    }

    void ParamDial::resized()
    {
        text.setBounds (getLocalBounds().removeFromBottom (static_cast<int> (textHeight)));
    }

    void ParamDial::paint (juce::Graphics& g)
    {
        g.setColour (palette::textSecondary);
        g.setFont (fontOf (labelFont));
        g.drawText (label, getLocalBounds().toFloat().removeFromTop (labelHeight), juce::Justification::centred, false);

        const auto area = dialArea();
        const auto radius = 0.5f * std::min (area.getWidth(), area.getHeight());

        if (radius < 4.0f)
            return;

        const auto centre = area.getCentre();
        const auto track = 0.8f * radius;
        const auto width = std::max (2.5f, 0.15f * radius);
        const auto stroke = juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        const auto angleOf = [] (double n) { return arcStart + arcRange * static_cast<float> (n); };

        juce::Path whole;
        whole.addCentredArc (centre.x, centre.y, track, track, 0.0f, arcStart, arcStart + arcRange, true);
        g.setColour (palette::controlTrack);
        g.strokePath (whole, stroke);

        const auto now = angleOf (shown);

        if (showsWidth)
        {
            /*  A Q: the lit arc is the band's width, centred on the dot. A
                fifth of the track either side at the lowest Q, a fiftieth
                at the highest, and never past the track's ends. */
            const auto half = arcRange * static_cast<float> (0.2 - 0.18 * shown);

            juce::Path active;
            active.addCentredArc (centre.x, centre.y, track, track, 0.0f,
                                  std::max (arcStart, now - half), std::min (arcStart + arcRange, now + half), true);
            g.setColour (accent);
            g.strokePath (active, stroke);
        }
        else if (const auto from = isBipolar (spec()) ? dsp::toNormalised (spec(), 0.0) : 0.0;
                 std::abs (shown - from) > 1.0e-4)
        {
            // From the range's start, or from 0 where 0 is inside the range.
            juce::Path active;
            active.addCentredArc (centre.x, centre.y, track, track, 0.0f,
                                  std::min (angleOf (from), now), std::max (angleOf (from), now), true);
            g.setColour (accent);
            g.strokePath (active, stroke);
        }

        const auto dot = 0.8f * width;
        g.setColour (palette::textPrimary);
        g.fillEllipse (centre.x + track * std::sin (now) - dot, centre.y - track * std::cos (now) - dot, 2.0f * dot, 2.0f * dot);
    }

    void ParamDial::pressed (juce::Point<float> at, juce::ModifierKeys)
    {
        const auto fromCentre = at - dialArea().getCentre();

        beginDrag();
        fromNormalised = shown;
        lastAngle = std::atan2 (fromCentre.y, fromCentre.x);
        turned = 0.0;
    }

    void ParamDial::moved (juce::Point<float> at, juce::ModifierKeys mods)
    {
        // Round the centre, as WFS-DIY's dial: the angle travelled is the value's travel.
        const auto fromCentre = at - dialArea().getCentre();
        const auto angle = std::atan2 (fromCentre.y, fromCentre.x);
        auto delta = angle - lastAngle;

        if (delta > juce::MathConstants<float>::pi)
            delta -= juce::MathConstants<float>::twoPi;
        else if (delta < -juce::MathConstants<float>::pi)
            delta += juce::MathConstants<float>::twoPi;

        lastAngle = angle;
        turned += static_cast<double> (delta / arcRange) * (mods.isShiftDown() ? fineFactor : 1.0);
        dragTo (fromNormalised + turned);
    }

    //==========================================================================
    double ParamSpanDial::limit() const
    {
        return std::max (std::abs (spec().minimum), std::abs (spec().maximum));
    }

    void ParamSpanDial::setMagnitude (double magnitude)
    {
        host.beginGesture (index);
        host.setValue (index, sign * std::clamp (magnitude, 0.0, limit()));
        host.endGesture (index);
        refresh();
    }

    void ParamSpanDial::refresh()
    {
        const auto v = value();

        if (v > 0.0)
            sign = 1.0;
        else if (v < 0.0)
            sign = -1.0;

        const auto magnitude = std::abs (v);

        if (! dsp::exactlyEqual (magnitude, shownMagnitude))
        {
            shownMagnitude = magnitude;
            repaint();
        }

        // Its text, which is the magnitude's, with the value's.
        ContinuousControl::refresh();
    }

    juce::String ParamSpanDial::shownText() const
    {
        return juce::String::fromUTF8 ("\xc2\xb1") + core::valueText (spec(), std::abs (value())).trimCharactersAtStart ("+");
    }

    juce::Rectangle<float> ParamSpanDial::dialArea() const
    {
        return getLocalBounds().toFloat().withTrimmedTop (labelHeight).withTrimmedBottom (textHeight).reduced (1.0f);
    }

    void ParamSpanDial::resized()
    {
        text.setBounds (getLocalBounds().removeFromBottom (static_cast<int> (textHeight)));
    }

    /*  The arc is the other dials' 315 degrees; its top is no magnitude and
        each end the largest, so the lit part grows from the top both ways. */
    juce::Point<float> ParamSpanDial::dotAt (bool left) const
    {
        const auto area = dialArea();
        const auto track = 0.8f * 0.5f * std::min (area.getWidth(), area.getHeight());
        const auto half = 0.5f * arcRange * static_cast<float> (std::max (0.0, shownMagnitude) / limit());
        const auto angle = left ? -half : half;
        return { area.getCentreX() + track * std::sin (angle), area.getCentreY() - track * std::cos (angle) };
    }

    void ParamSpanDial::paint (juce::Graphics& g)
    {
        g.setColour (palette::textSecondary);
        g.setFont (fontOf (labelFont));
        g.drawText (label, getLocalBounds().toFloat().removeFromTop (labelHeight), juce::Justification::centred, false);

        const auto area = dialArea();
        const auto radius = 0.5f * std::min (area.getWidth(), area.getHeight());

        if (radius < 4.0f)
            return;

        const auto centre = area.getCentre();
        const auto track = 0.8f * radius;
        const auto width = std::max (2.5f, 0.15f * radius);
        const auto stroke = juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        juce::Path whole;
        whole.addCentredArc (centre.x, centre.y, track, track, 0.0f, arcStart, arcStart + arcRange, true);
        g.setColour (palette::controlTrack);
        g.strokePath (whole, stroke);

        const auto half = 0.5f * arcRange * static_cast<float> (std::max (0.0, shownMagnitude) / limit());

        if (half > 1.0e-3f)
        {
            juce::Path active;
            active.addCentredArc (centre.x, centre.y, track, track, 0.0f, -half, half, true);
            g.setColour (accent);
            g.strokePath (active, stroke);
        }

        // The top, where the magnitude is 0: a tick, so that the dial reads as two-sided.
        g.setColour (palette::textSecondary);
        g.fillRect (centre.x - 0.5f, centre.y - track - 0.5f * width - 2.0f, 1.0f, 3.0f);

        const auto dot = 0.8f * width;
        g.setColour (palette::textPrimary);

        for (const auto left : { true, false })
        {
            const auto at = dotAt (left);
            g.fillEllipse (at.x - dot, at.y - dot, 2.0f * dot, 2.0f * dot);
        }
    }

    void ParamSpanDial::pressed (juce::Point<float> at, juce::ModifierKeys)
    {
        const auto fromCentre = at - dialArea().getCentre();

        // The dot nearer the press is the one turned; left of the top, the left one.
        leftDot = at.getDistanceFrom (dotAt (true)) < at.getDistanceFrom (dotAt (false))
                  || (dsp::exactlyEqual (dotAt (true).x, dotAt (false).x) && fromCentre.x < 0.0f);

        beginDrag();
        fromMagnitude = std::max (0.0, shownMagnitude);
        lastAngle = std::atan2 (fromCentre.y, fromCentre.x);
        turned = 0.0;
    }

    void ParamSpanDial::moved (juce::Point<float> at, juce::ModifierKeys mods)
    {
        const auto fromCentre = at - dialArea().getCentre();
        const auto angle = std::atan2 (fromCentre.y, fromCentre.x);
        auto delta = angle - lastAngle;

        if (delta > juce::MathConstants<float>::pi)
            delta -= juce::MathConstants<float>::twoPi;
        else if (delta < -juce::MathConstants<float>::pi)
            delta += juce::MathConstants<float>::twoPi;

        lastAngle = angle;

        // Either dot away from the top widens: the left one turned anticlockwise, the right one clockwise.
        const auto outwards = leftDot ? -delta : delta;
        turned += static_cast<double> (outwards / (0.5f * arcRange)) * (mods.isShiftDown() ? fineFactor : 1.0);

        host.setValue (index, sign * std::clamp (fromMagnitude + turned * limit(), 0.0, limit()));
        refresh();
    }

    void ParamSpanDial::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (dragging && ! isHeldBy (keyOf (e)))
            return;

        endDrag();
        setMagnitude (std::abs (spec().defaultValue));
    }

    void ParamSpanDial::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        const auto turn = wheelTurn (wheel.deltaX, wheel.deltaY, e.mods.isShiftDown());

        if (! (std::abs (turn) > 0.0) || dragging)
            return;

        const auto step = turn * wheelStep * (e.mods.isShiftDown() ? fineFactor : 1.0);
        setMagnitude (std::max (0.0, shownMagnitude) + step * limit());
    }

    //==========================================================================
    namespace
    {
        constexpr float besideTextWidth = 62.0f;
        constexpr float besideBarHeight = 16.0f;
    }

    void ParamBar::setTextBeside (bool beside)
    {
        textBeside = beside;
        resized();
    }

    void ParamBar::setSpread (double newSpread)
    {
        const auto clamped = std::clamp (newSpread, 0.0, 1.0);

        if (! dsp::exactlyEqual (clamped, spread))
        {
            spread = clamped;
            repaint();
        }
    }

    void ParamBar::setMarker (bool shouldBeMarker)
    {
        marker = shouldBeMarker;
        repaint();
    }

    juce::Rectangle<float> ParamBar::barArea() const
    {
        const auto area = getLocalBounds().toFloat();

        if (textBeside)
            return area.withTrimmedRight (besideTextWidth).withSizeKeepingCentre (area.getWidth() - besideTextWidth, besideBarHeight)
                       .withX (area.getX());

        return area.withTrimmedBottom (textHeight + 4.0f);
    }

    void ParamBar::resized()
    {
        text.setJustificationType (juce::Justification::centredRight);

        if (textBeside)
            text.setBounds (getLocalBounds().removeFromRight (static_cast<int> (besideTextWidth)));
        else
            text.setBounds (getLocalBounds().removeFromBottom (static_cast<int> (textHeight)));
    }

    void ParamBar::paint (juce::Graphics& g)
    {
        const auto area = barArea();

        const auto at = area.getX() + area.getWidth() * static_cast<float> (shown);

        g.setColour (palette::controlTrack);
        g.fillRect (area);

        /*  The thumb: a white line between two black ones, so that it reads
            on any band's colour (white alone was lost on the yellow). */
        const auto thumb = [&g, &area] (float centre)
        {
            const auto x = std::clamp (centre - 1.0f, area.getX() + 1.0f, area.getRight() - 3.0f);

            g.setColour (juce::Colours::black);
            g.fillRect (x - 1.0f, area.getY(), 4.0f, area.getHeight());
            g.setColour (palette::textPrimary);
            g.fillRect (x, area.getY(), 2.0f, area.getHeight());
        };

        if (marker)
        {
            /*  The same amount of colour wherever the value is: the bar
                tinted from end to end, and the full colour round the value,
                fading out either side. A fill from the left gave a band at
                14 kHz a bar of colour and a band at 30 Hz almost none. */
            const auto reach = area.getWidth() * static_cast<float> (0.04 + 0.36 * spread);

            g.setColour (accent.withMultipliedAlpha (0.25f));
            g.fillRect (area);

            if (reach > 2.0f)
            {
                juce::ColourGradient glow (accent.withAlpha (0.0f), at - reach, 0.0f,
                                           accent.withAlpha (0.0f), at + reach, 0.0f, false);
                // The full colour over the inner half either side of the thumb,
                // fading over the outer half to the track's own tint.
                glow.addColour (0.25, accent);
                glow.addColour (0.75, accent);

                const juce::Graphics::ScopedSaveState state (g);
                g.reduceClipRegion (area.getSmallestIntegerContainer());
                g.setGradientFill (glow);
                g.fillRect (at - reach, area.getY(), 2.0f * reach, area.getHeight());
            }

            thumb (at);
            return;
        }

        // Filled from the range's start, or from 0 where 0 is inside the range.
        const auto origin = isBipolar (spec()) ? static_cast<float> (dsp::toNormalised (spec(), 0.0)) : 0.0f;
        const auto from = area.getX() + area.getWidth() * origin;

        g.setColour (accent);
        g.fillRect (std::min (from, at), area.getY(), std::abs (at - from), area.getHeight());

        thumb (at);
    }

    void ParamBar::pressed (juce::Point<float> at, juce::ModifierKeys mods)
    {
        const auto area = barArea();

        if (! (area.getWidth() > 0.0f))
            return;

        beginDrag();
        fine = mods.isShiftDown();
        pressX = at.x;

        // A press jumps to the pointer, as WFS-DIY's slider; with Shift it moves from where it is.
        if (! fine)
            dragTo (static_cast<double> ((at.x - area.getX()) / area.getWidth()));

        fromNormalised = shown;
    }

    void ParamBar::moved (juce::Point<float> at, juce::ModifierKeys mods)
    {
        const auto area = barArea();

        if (! (area.getWidth() > 0.0f))
            return;

        if (mods.isShiftDown() != fine)
        {
            fine = mods.isShiftDown();
            pressX = at.x;
            fromNormalised = shown;
        }

        const auto travel = static_cast<double> ((at.x - pressX) / area.getWidth());
        dragTo (fromNormalised + travel * (fine ? fineFactor : 1.0));
    }

    //==========================================================================
    ParamChoice::ParamChoice (Host& hostIn, int indexIn, juce::String labelIn, juce::Colour accentIn, bool showLabelIn)
        : ParamControl (hostIn, indexIn, std::move (labelIn), accentIn),
          showLabel (showLabelIn)
    {
        auto id = 1;

        for (const auto& choice : spec().choices)
            box.addItem (juce::String (choice), id++);

        box.setColour (juce::ComboBox::backgroundColourId, palette::controlBackground);
        box.setColour (juce::ComboBox::outlineColourId, palette::controlBorder);
        box.setColour (juce::ComboBox::textColourId, palette::textPrimary);
        box.setColour (juce::ComboBox::arrowColourId, palette::textSecondary);

        // The box is what a screen reader meets, by the parameter's name.
        box.setTitle (getTitle());
        setTitle ({});

        box.onChange = [this] { setOnce (static_cast<double> (box.getSelectedItemIndex())); };
        addAndMakeVisible (box);
    }

    /*  The box follows the parameter only when the PARAMETER has moved, never
        merely because the box differs from it. A pick in the menu is put in
        the box at once, but JUCE tells onChange of it later, through the
        message queue; a refresh in between that put the parameter's old value
        back in the box made onChange write that old value, and the pick was
        lost. With audio running the queue is busier and the gap longer: it
        took several tries to change a mode (the author, 2026-11-21). */
    void ParamChoice::refresh()
    {
        // A menu the user has open is theirs until they have chosen (Go.dot's MenuHold).
        if (box.isPopupActive())
            return;

        const auto now = static_cast<int> (std::lround (value()));

        if (now == lastValue)
            return;

        lastValue = now;

        if (box.getSelectedItemIndex() != now)
            box.setSelectedItemIndex (now, juce::dontSendNotification);
    }

    void ParamChoice::paint (juce::Graphics& g)
    {
        if (! showLabel)
            return;

        g.setColour (palette::textSecondary);
        g.setFont (fontOf (labelFont));
        g.drawText (label, getLocalBounds().toFloat().removeFromTop (labelHeight), juce::Justification::centred, false);
    }

    void ParamChoice::resized()
    {
        auto area = getLocalBounds();

        if (showLabel)
            area.removeFromTop (static_cast<int> (labelHeight) + 3);

        box.setBounds (area.withHeight (std::min (area.getHeight(), 24)));
    }

    //==========================================================================
    ParamToggle::ParamToggle (Host& hostIn, int indexIn, juce::String labelIn, juce::Colour accentIn, bool showLabelIn)
        : ParamControl (hostIn, indexIn, std::move (labelIn), accentIn),
          showLabel (showLabelIn)
    {
    }

    juce::Rectangle<float> ParamToggle::square() const
    {
        const auto area = getLocalBounds().toFloat();
        const auto side = std::min (18.0f, std::min (area.getWidth(), area.getHeight()));

        if (! showLabel)
            return area.withSizeKeepingCentre (side, side);

        // Under its name, like a dial under its own.
        return juce::Rectangle<float> (side, side).withCentre ({ area.getCentreX(), labelHeight + 3.0f + 12.0f });
    }

    void ParamToggle::refresh()
    {
        const auto now = value() >= 0.5;

        if (read && now == on)
            return;

        on = now;
        read = true;
        repaint();

        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }

    std::unique_ptr<juce::AccessibilityHandler> ParamToggle::createAccessibilityHandler()
    {
        return makeToggleHandler (*this, [this] { return on; }, [this] { setOnce (on ? 0.0 : 1.0); });
    }

    void ParamToggle::paint (juce::Graphics& g)
    {
        const auto box = square().reduced (1.0f);

        g.setColour (on ? accent : palette::controlTrack);
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (palette::controlBorder);
        g.drawRoundedRectangle (box, 3.0f, 1.0f);

        if (showLabel)
        {
            g.setColour (palette::textSecondary);
            g.setFont (fontOf (labelFont));
            g.drawText (label, getLocalBounds().toFloat().removeFromTop (labelHeight), juce::Justification::centred, false);
        }
    }

    void ParamToggle::mouseDown (const juce::MouseEvent&)
    {
        setOnce (on ? 0.0 : 1.0);
    }
}
