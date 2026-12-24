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

#pragma once

/*
    THE CONTROLS OF THE COLUMNS AND THE FOOT: one parameter of the table
    each, through the editor's Host. They look and handle as the controls of
    WFS-DIY's output EQ do, written here on Likyu's own parameters:

      ParamDial    an arc of 315 degrees with a dot, turned by dragging round
                   its centre (WfsBasicDial); its name above, its value below
      ParamSpanDial  a dial for a limit that holds either way, the Transient's
                   Range: lit from the top outwards on both sides as far as
                   the value's magnitude, a dot at each end, either of which
                   drags it (WFS-DIY's WfsWidthExpansionSlider on a dial); its
                   value shown as "±6.0 dB"
      ParamBar     a bar; a press jumps to the pointer (WfsStandardSlider);
                   its value below. As a marker (a band's Frequency) the
                   whole bar is tinted in the band's colour and a block of
                   that colour marks the value, so that a band at 30 Hz
                   shows as much colour as one at 14 kHz; otherwise it is
                   filled to the value, from 0 where 0 is inside the range
      ParamChoice  a combo box of the table's choices
      ParamToggle  a square in the band's colour when on (EQBandToggle)

    A value is shown with the table's own text and unit (core/ValueText.h)
    and can be typed, with or without its unit; a text with no number in it
    changes nothing. Shift is a fine drag, a double click the table's
    default, the wheel a hundredth of the range. Every change is inside a
    gesture. One pointer turns a control at a time: a second finger on it is
    ignored until the first is lifted.

    Each has the parameter's name, value and range for a screen reader. None
    takes the keyboard's focus, which would take the host its own keys.

    refresh() is the editor's timer: each control reads its parameter and
    repaints only if it moved.
*/

#include "EditorHost.h"

#include <dsp/Parameters.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <memory>
#include <utility>

namespace likyu::editor
{
    class ParamControl : public juce::Component
    {
    public:
        ParamControl (Host& host, int index, juce::String label, juce::Colour accent);

        virtual void refresh() = 0;

        int parameterIndex() const noexcept     { return index; }

        /** Drawn faint, still usable: a control of something not in use now. */
        void setDimmed (bool shouldBeDimmed);

    protected:
        const dsp::ParamSpec& spec() const;
        double value() const;
        double normalised() const;

        /** One change, in a gesture of its own. */
        void setOnce (double value);

        Host& host;
        const int index;
        const juce::String label;
        const juce::Colour accent;
        bool dimmed = false;
    };

    //==========================================================================
    /** What the dial and the bar share: a value text that can be typed, and a
        drag inside one gesture. */
    class ContinuousControl : public ParamControl
    {
    public:
        ContinuousControl (Host& host, int index, juce::String label, juce::Colour accent);
        ~ContinuousControl() override;

        void refresh() override;

        void mouseDown (const juce::MouseEvent&) final;
        void mouseDrag (const juce::MouseEvent&) final;
        void mouseUp (const juce::MouseEvent&) final;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** A pointer: its kind (true for a touch), then its index within the kind. */
        using PointerKey = std::pair<bool, int>;

        /** What the mouse handlers do, by pointer: for them, and for a test,
            which has no touch screen. */
        void pointerDown (PointerKey key, juce::Point<float> at, juce::ModifierKeys mods);
        void pointerMoved (PointerKey key, juce::Point<float> at, juce::ModifierKeys mods);
        void pointerUp (PointerKey key);

        /** The value last drawn, along the host's 0 to 1. */
        double shownNormalised() const noexcept     { return shown; }

        /** The value as the control says it, and what a typed text does:
            the value it names is set, or nothing when it names none. */
        virtual juce::String shownText() const;
        void typed (const juce::String& newText);

        /** The text under the control, for a test. */
        juce::Label& valueLabel() noexcept          { return text; }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    protected:
        /** A press that starts a drag, and its moves; by one pointer until it is let go. */
        virtual void pressed (juce::Point<float> at, juce::ModifierKeys mods) = 0;
        virtual void moved (juce::Point<float> at, juce::ModifierKeys mods) = 0;

        /** A typed value, in the parameter's units. */
        virtual void commit (double value)          { setOnce (value); }

        /** The value moved: its text is rewritten, now or once it is no longer being typed. */
        void textChanged();
        void writeText();

        static PointerKey keyOf (const juce::MouseEvent&) noexcept;
        bool isHeldBy (PointerKey key) const noexcept   { return dragging && holder == key; }

        void beginDrag();
        void dragTo (double normalisedValue);
        void endDrag();

        juce::Label text;
        double shown = 0.0;         // the normalised value last drawn
        bool dragging = false;

    private:
        bool read = false;
        bool textDue = false;       // the label is not the value's yet
        PointerKey holder;          // whose drag it is, while dragging
    };

    class ParamDial final : public ContinuousControl
    {
    public:
        using ContinuousControl::ContinuousControl;

        /** For a Q: the lit arc is centred on the dot and is as wide as the
            band is, narrow at a high Q and wide at a low one, instead of
            running from the range's start. */
        void setShowsWidth (bool shouldShowWidth);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void pressed (juce::Point<float> at, juce::ModifierKeys mods) override;
        void moved (juce::Point<float> at, juce::ModifierKeys mods) override;

        juce::Rectangle<float> dialArea() const;

        bool showsWidth = false;

        double fromNormalised = 0.0;
        float lastAngle = 0.0f;
        double turned = 0.0;
    };

    /*  The Transient mode's Range (decided by the author 2026-11-21): the
        shaper limits its offset to ±|Range| (dsp/Transient.h), so -6 and +6
        dB are the same there. The dial shows and edits the magnitude only,
        and writes it back with the sign the parameter had, so that the band
        is what it was if it goes back to Dynamic, where the sign is the
        direction. The parameter itself is unchanged. */
    class ParamSpanDial final : public ContinuousControl
    {
    public:
        using ContinuousControl::ContinuousControl;

        void refresh() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        juce::String shownText() const override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** The magnitude shown, in the parameter's units: for a test. */
        double magnitude() const noexcept       { return shownMagnitude; }

        /** Where each dot is, in the control's coordinates: for a test. */
        juce::Point<float> dotAt (bool left) const;

    private:
        void pressed (juce::Point<float> at, juce::ModifierKeys mods) override;
        void moved (juce::Point<float> at, juce::ModifierKeys mods) override;

        /** The magnitude, whatever sign is typed; the parameter keeps its own. */
        void commit (double value) override         { setMagnitude (std::abs (value)); }

        juce::Rectangle<float> dialArea() const;
        double limit() const;
        void setMagnitude (double magnitude);

        double shownMagnitude = -1.0;
        double sign = -1.0;             // the parameter's, kept through a write; a cut by default
        double fromMagnitude = 0.0;
        float lastAngle = 0.0f;
        double turned = 0.0;
        bool leftDot = false;
    };

    class ParamBar final : public ContinuousControl
    {
    public:
        using ContinuousControl::ContinuousControl;

        /** The value to the right of the bar, on its line, instead of under
            it: for a row of controls. */
        void setTextBeside (bool beside);

        /** A tinted bar with a block at the value, in place of a fill. */
        void setMarker (bool marker);

        /** How wide a marker's colour is, from 0 (narrowest) to 1 (widest):
            a band's Frequency bar is given its Q, so a sharp band is a
            narrow mark and a broad one a wide mark. */
        void setSpread (double spread);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void pressed (juce::Point<float> at, juce::ModifierKeys mods) override;
        void moved (juce::Point<float> at, juce::ModifierKeys mods) override;

        juce::Rectangle<float> barArea() const;

        bool textBeside = false;
        bool marker = false;
        double spread = 0.6;

        double fromNormalised = 0.0;
        float pressX = 0.0f;
        bool fine = false;
    };

    //==========================================================================
    class ParamChoice final : public ParamControl
    {
    public:
        /** `showLabel`: the control's name above the box. */
        ParamChoice (Host& host, int index, juce::String label, juce::Colour accent, bool showLabel);

        void refresh() override;
        void paint (juce::Graphics&) override;
        void resized() override;

        /** The box, for a test. */
        juce::ComboBox& comboBox() noexcept     { return box; }

    private:
        juce::ComboBox box;
        const bool showLabel;
        int lastValue = -1;     // the parameter's choice at the last refresh
    };

    class ParamToggle final : public ParamControl
    {
    public:
        /** `showLabel`: the control's name beside the square. */
        ParamToggle (Host& host, int index, juce::String label, juce::Colour accent, bool showLabel);

        void refresh() override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    private:
        juce::Rectangle<float> square() const;

        const bool showLabel;
        bool on = false;
        bool read = false;
    };
}
