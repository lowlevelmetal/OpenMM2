// OpenMM2's own keys and gamepad buttons next to the player's MM2 bindings:
// a gamepad's Back and Start (the enhancements panel and the race menu with
// [Tweaks] GamepadMenus) and the function keys are left to an action bound to
// them (RaceScreen::padMenuPressed, app::run).

#include "app/Controls.h"
#include "app/GameInput.h"

#include <gtest/gtest.h>

using namespace mm2;
using namespace mm2::app::controls;
using platform::GamepadButton;
using platform::Key;

namespace {

GameInput make(Controller c, int buttons = 10) {
    GameInput g;
    Options o;
    o.controller = c;
    g.configure(c, defaultBindings(c, buttons), o, true);
    return g;
}

} // namespace

// readJoystick's order: a pad standing for the joystick has Back and Start as
// joystick buttons 7 and 8; the D-pad is the POV hat, not a button.
TEST(OpenMM2Input, PadButtonsAreReadAsJoystickButtons) {
    EXPECT_EQ(padJoyButton(GamepadButton::South), 1);
    EXPECT_EQ(padJoyButton(GamepadButton::Back), 7);
    EXPECT_EQ(padJoyButton(GamepadButton::Start), 8);
    EXPECT_EQ(padJoyButton(GamepadButton::RightStick), 10);
    EXPECT_EQ(padJoyButton(GamepadButton::DpadUp), 0);
    EXPECT_EQ(padJoyButton(GamepadButton::Guide), 0);
}

// The game pad controller takes a pad before a raw joystick, the others a raw
// joystick before a pad.
TEST(OpenMM2Input, PadStandsForTheJoystick) {
    EXPECT_TRUE(padIsJoystick(Controller::GamePad, true, true));
    EXPECT_FALSE(padIsJoystick(Controller::GamePad, false, true));
    EXPECT_FALSE(padIsJoystick(Controller::Wheel, true, true));
    EXPECT_TRUE(padIsJoystick(Controller::Wheel, true, false));
    EXPECT_TRUE(padIsJoystick(Controller::Keyboard, true, false));
    EXPECT_FALSE(padIsJoystick(Controller::Keyboard, false, false));
}

// The GamePad set's defaults bind Shift Down and Shift Up to Back and Start
// (joystick buttons 7 and 8), so with them neither opens a menu; the keyboard
// set binds no joystick button.
TEST(OpenMM2Input, BoundControlsAreFound) {
    const Binding back = Binding::joy(component::joyButton(padJoyButton(GamepadButton::Back)));
    const Binding start = Binding::joy(component::joyButton(padJoyButton(GamepadButton::Start)));
    const GameInput pad = make(Controller::GamePad);
    EXPECT_TRUE(pad.bound(back));
    EXPECT_TRUE(pad.bound(start));
    EXPECT_FALSE(pad.bound(Binding::joy(component::joyButton(9))));
    const GameInput keys = make(Controller::Keyboard);
    EXPECT_FALSE(keys.bound(back));
    EXPECT_FALSE(keys.bound(start));
    EXPECT_TRUE(keys.bound(Binding::key(Key::Up)));    // Throttle
    EXPECT_FALSE(keys.bound(Binding::key(Key::Num8))); // the keyboard does not read Steering's key
    EXPECT_FALSE(keys.bound(Binding::key(Key::F12)));

    // A player's own binding on a slot the controller reads.
    GameInput g;
    Options o;
    BindingSet set = defaultBindings(Controller::Keyboard, -1);
    set[static_cast<std::size_t>(Action::Horn)] = Binding::key(Key::F12);
    g.configure(Controller::Keyboard, set, o, false);
    EXPECT_TRUE(g.bound(Binding::key(Key::F12)));
}

// The customize page refuses MM2's F1-F10 (xasn_dlg) and OpenMM2's F11 and F12
// (the window mode and screenshot keys); the keys after them bind as in MM2.
TEST(OpenMM2Input, FunctionKeysAreRefusedAsBindings) {
    for (int k = static_cast<int>(Key::F1); k <= static_cast<int>(Key::F12); ++k)
        EXPECT_TRUE(reservedKey(static_cast<Key>(k))) << k;
    EXPECT_FALSE(reservedKey(Key::Escape));
    EXPECT_FALSE(reservedKey(Key::CapsLock));    // just before F1
    EXPECT_FALSE(reservedKey(Key::PrintScreen)); // just after F12
    EXPECT_FALSE(reservedKey(Key::A));
}
