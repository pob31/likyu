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
    WHAT THE EDITOR'S OWN CONTROLS ARE TO A SCREEN READER: the two kinds that
    are pressed. The continuous ones are sliders (ParamControls.cpp), the
    combo boxes JUCE's own.
*/

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <utility>

namespace likyu::editor
{
    /** Something that is on or off, and changes when pressed. */
    class ToggleHandler final : public juce::AccessibilityHandler
    {
    public:
        ToggleHandler (juce::Component& component, std::function<bool()> isOnIn, const std::function<void()>& press)
            : juce::AccessibilityHandler (component, juce::AccessibilityRole::toggleButton,
                                          juce::AccessibilityActions()
                                              .addAction (juce::AccessibilityActionType::press, press)
                                              .addAction (juce::AccessibilityActionType::toggle, press)),
              isOn (std::move (isOnIn))
        {
        }

        juce::AccessibleState getCurrentState() const override
        {
            const auto state = juce::AccessibilityHandler::getCurrentState().withCheckable();
            return isOn() ? state.withChecked() : state;
        }

    private:
        const std::function<bool()> isOn;
    };

    inline std::unique_ptr<juce::AccessibilityHandler> makeToggleHandler (juce::Component& component, std::function<bool()> isOn,
                                                                          const std::function<void()>& press)
    {
        return std::make_unique<ToggleHandler> (component, std::move (isOn), press);
    }

    /** Something that does one thing when pressed. */
    inline std::unique_ptr<juce::AccessibilityHandler> makeButtonHandler (juce::Component& component, const std::function<void()>& press)
    {
        return std::make_unique<juce::AccessibilityHandler> (
            component, juce::AccessibilityRole::button,
            juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, press));
    }
}
