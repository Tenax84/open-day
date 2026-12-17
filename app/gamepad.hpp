// Game controller support (docs/mechanics/interface.md, "Game controller"):
// the game is played with the mouse, so a gamepad drives the mouse pointer
// with its left stick and clicks with its face buttons; the right stick
// scrolls the map views, and the other buttons stand in for keys of the
// keyboard.
#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <functional>
#include <vector>

#include "ui/widgets.hpp"

namespace openday::app {

class App;

class GamepadInput {
public:
    // Window pixels (SDL window coordinates) -> logical screen pixels.
    using ToLogical = std::function<void(float x, float y, int& lx, int& ly)>;

    GamepadInput(App& app, SDL_Window* window, ToLogical toLogical);
    ~GamepadInput();
    GamepadInput(const GamepadInput&) = delete;
    GamepadInput& operator=(const GamepadInput&) = delete;

    // Gamepad events (connection, buttons): true when the event was one.
    // Mouse motion is watched too (the pointer moved by the mouse), but not
    // consumed.
    bool event(const SDL_Event& ev);
    // Once a frame: the sticks move the pointer and scroll the map, held
    // direction buttons repeat.
    void update(int ms);

    // The mapping of a game controller button: a mouse button (1 / 3), a key
    // (ui::Key or ASCII), or nothing.
    struct Binding {
        int mouseButton = 0;
        int key = 0;
        bool repeat = false; // held: the key repeats
    };
    static Binding binding(SDL_GamepadButton button);

private:
    void open(SDL_JoystickID id);
    void close(SDL_JoystickID id);
    void button(SDL_GamepadButton b, bool down);
    void releaseAll();
    bool enabled() const;
    bool focused() const;
    void syncPointer();
    void send(ui::InputEvent e);
    ui::InputEvent at(ui::InputEvent::Type type) const;
    // The sum of an axis over the open controllers, in -1..1.
    float axis(SDL_GamepadAxis a) const;

    App& app_;
    SDL_Window* window_;
    ToLogical toLogical_;
    std::vector<SDL_Gamepad*> pads_;
    float x_ = 0, y_ = 0;  // the pointer, window coordinates
    bool synced_ = false;  // x_, y_ follow the real pointer
    std::array<bool, 4> mouseHeld_{}; // by mouse button number
    int heldKey_ = 0;      // a repeating key held down
    int repeatMs_ = 0;     // until its next repeat
    float wheelAcc_ = 0;   // right stick over a screen without a map
    bool wasEnabled_ = false;
};

} // namespace openday::app
