#include "app/gamepad.hpp"

#include <algorithm>
#include <cmath>

#include "app/app.hpp"

namespace openday::app {
namespace {

// Sticks: below this share of the full deflection the stick counts as at
// rest (worn sticks do not rest at the centre).
constexpr float kDeadZone = 0.24f;
// A trigger counts as pressed above this.
constexpr float kTriggerDown = 0.3f;
// The pointer at full deflection crosses the window's width in this many
// seconds; the left trigger slows it, the right trigger speeds it up.
constexpr float kPointerSeconds = 1.25f;
constexpr float kSlow = 0.3f, kFast = 2.0f;
// The right stick over a screen without a map: wheel steps per second at
// full deflection.
constexpr float kWheelRate = 12.0f;
// Held direction buttons: the first repeat after kRepeatDelay, then every
// kRepeatInterval.
constexpr int kRepeatDelay = 350, kRepeatInterval = 80;
// The scroll speed setting: tiles per second at full deflection, as the
// smooth edge scrolling (app/map_drag.hpp).
constexpr float kTilesPerSecond[3] = {10.0f, 20.0f, 40.0f};

// A stick's deflection beyond the dead zone, 0..1, on a curve that leaves
// room for fine movement.
float response(float magnitude) {
    if (magnitude <= kDeadZone) return 0;
    const float m = std::min(1.0f, (magnitude - kDeadZone) / (1.0f - kDeadZone));
    return m * m;
}

} // namespace

GamepadInput::GamepadInput(App& app, SDL_Window* window, ToLogical toLogical)
    : app_(app), window_(window), toLogical_(std::move(toLogical)) {}

GamepadInput::~GamepadInput() {
    for (SDL_Gamepad* p : pads_) SDL_CloseGamepad(p);
}

GamepadInput::Binding GamepadInput::binding(SDL_GamepadButton button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return {1, 0, false};
    case SDL_GAMEPAD_BUTTON_EAST: return {3, 0, false};
    case SDL_GAMEPAD_BUTTON_WEST: return {0, ui::kKeyEscape, false};
    case SDL_GAMEPAD_BUTTON_NORTH: return {0, 'f', false};             // fire mode
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return {0, 'p', false};     // previous unit
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return {0, ' ', false};    // next unit
    case SDL_GAMEPAD_BUTTON_START: return {0, ui::kKeyF2, false};      // menu
    case SDL_GAMEPAD_BUTTON_BACK: return {0, ui::kKeyF4, false};       // map
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return {0, ui::kKeyF6, false}; // center
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return {0, ui::kKeyF5, false}; // goal
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return {0, ui::kKeyUp, true};
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return {0, ui::kKeyDown, true};
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return {0, ui::kKeyLeft, true};
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return {0, ui::kKeyRight, true};
    default: return {};
    }
}

bool GamepadInput::event(const SDL_Event& ev) {
    switch (ev.type) {
    case SDL_EVENT_GAMEPAD_ADDED: open(ev.gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: close(ev.gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (enabled() && focused())
            button(static_cast<SDL_GamepadButton>(ev.gbutton.button), ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_GAMEPAD_REMAPPED:
    case SDL_EVENT_GAMEPAD_UPDATE_COMPLETE:
    case SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: return true;
    case SDL_EVENT_MOUSE_MOTION:
        // The mouse moved the pointer: go on from there. The motion of our
        // own warps arrives at (about) the point already known.
        if (!synced_ || std::abs(ev.motion.x - x_) > 1.5f || std::abs(ev.motion.y - y_) > 1.5f) {
            x_ = ev.motion.x;
            y_ = ev.motion.y;
            synced_ = true;
        }
        return false;
    default: return false;
    }
}

void GamepadInput::update(int ms) {
    if (!enabled()) {
        if (wasEnabled_) releaseAll();
        wasEnabled_ = false;
        return;
    }
    wasEnabled_ = true;
    if (pads_.empty()) return;
    if (!focused()) {
        releaseAll();
        return;
    }
    const float dt = static_cast<float>(ms) / 1000.0f;

    // Left stick: the pointer.
    const float lx = axis(SDL_GAMEPAD_AXIS_LEFTX), ly = axis(SDL_GAMEPAD_AXIS_LEFTY);
    const float lm = std::hypot(lx, ly);
    if (const float r = response(lm); r > 0) {
        int w = 0, h = 0;
        SDL_GetWindowSize(window_, &w, &h);
        float speed = r * static_cast<float>(w) / kPointerSeconds;
        if (axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerDown) speed *= kSlow;
        else if (axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerDown) speed *= kFast;
        syncPointer();
        x_ = std::clamp(x_ + lx / lm * speed * dt, 0.0f, static_cast<float>(std::max(w - 1, 0)));
        y_ = std::clamp(y_ + ly / lm * speed * dt, 0.0f, static_cast<float>(std::max(h - 1, 0)));
        SDL_WarpMouseInWindow(window_, x_, y_);
        send(at(ui::InputEvent::Type::MouseMove));
    }

    // Right stick: the map view, or the wheel where there is no map.
    const float rx = axis(SDL_GAMEPAD_AXIS_RIGHTX), ry = axis(SDL_GAMEPAD_AXIS_RIGHTY);
    const float rm = std::hypot(rx, ry);
    if (const float r = response(rm); r > 0) {
        const int speed = std::clamp(app_.settings().scrollSpeed, 0, 2);
        const float tiles = r * kTilesPerSecond[speed] * dt;
        Screen* top = app_.top();
        if (top && top->scrollView(rx / rm * 56.0f * tiles, ry / rm * 28.0f * tiles)) {
            wheelAcc_ = 1;
        } else if (const float v = response(std::abs(ry)); v > 0) {
            for (wheelAcc_ += v * kWheelRate * dt; wheelAcc_ >= 1; wheelAcc_ -= 1) {
                syncPointer();
                ui::InputEvent e = at(ui::InputEvent::Type::Wheel);
                e.key = ry < 0 ? 1 : -1;
                send(e);
            }
        }
    } else {
        wheelAcc_ = 1; // the first step comes at once
    }

    // Held direction buttons repeat.
    if (heldKey_) {
        for (repeatMs_ -= ms; repeatMs_ <= 0 && heldKey_; repeatMs_ += kRepeatInterval) {
            ui::InputEvent e = at(ui::InputEvent::Type::KeyDown);
            e.key = heldKey_;
            send(e);
        }
    }
}

void GamepadInput::open(SDL_JoystickID id) {
    for (SDL_Gamepad* p : pads_)
        if (SDL_GetGamepadID(p) == id) return;
    if (SDL_Gamepad* p = SDL_OpenGamepad(id)) pads_.push_back(p);
}

void GamepadInput::close(SDL_JoystickID id) {
    for (auto it = pads_.begin(); it != pads_.end(); ++it)
        if (SDL_GetGamepadID(*it) == id) {
            SDL_CloseGamepad(*it);
            pads_.erase(it);
            break;
        }
    if (pads_.empty()) releaseAll();
}

void GamepadInput::button(SDL_GamepadButton b, bool down) {
    const Binding bind = binding(b);
    if (bind.mouseButton) {
        bool& held = mouseHeld_[static_cast<std::size_t>(bind.mouseButton)];
        if (held == down) return;
        held = down;
        syncPointer();
        ui::InputEvent e = at(down ? ui::InputEvent::Type::MouseDown : ui::InputEvent::Type::MouseUp);
        e.button = bind.mouseButton;
        send(e);
    } else if (bind.key && down) {
        ui::InputEvent e = at(ui::InputEvent::Type::KeyDown);
        e.key = bind.key;
        send(e);
        if (bind.repeat) {
            heldKey_ = bind.key;
            repeatMs_ = kRepeatDelay;
        }
    } else if (bind.key && heldKey_ == bind.key) {
        heldKey_ = 0;
    }
}

// Buttons held down when the controller goes away, the window loses the
// focus or the option is switched off are released.
void GamepadInput::releaseAll() {
    heldKey_ = 0;
    for (int b = 1; b < static_cast<int>(mouseHeld_.size()); ++b) {
        if (!mouseHeld_[static_cast<std::size_t>(b)]) continue;
        mouseHeld_[static_cast<std::size_t>(b)] = false;
        ui::InputEvent e = at(ui::InputEvent::Type::MouseUp);
        e.button = b;
        send(e);
    }
}

bool GamepadInput::enabled() const { return app_.settings().gamepad; }

bool GamepadInput::focused() const { return (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0; }

void GamepadInput::syncPointer() {
    if (synced_) return;
    SDL_GetMouseState(&x_, &y_);
    synced_ = true;
}

void GamepadInput::send(ui::InputEvent e) {
    if (app_.quitting()) return;
    app_.handle(e);
    app_.applyChanges();
}

ui::InputEvent GamepadInput::at(ui::InputEvent::Type type) const {
    ui::InputEvent e;
    e.type = type;
    toLogical_(x_, y_, e.x, e.y);
    const SDL_Keymod mods = SDL_GetModState();
    e.shift = (mods & SDL_KMOD_SHIFT) != 0;
    e.ctrl = (mods & SDL_KMOD_CTRL) != 0;
    return e;
}

float GamepadInput::axis(SDL_GamepadAxis a) const {
    float sum = 0;
    for (SDL_Gamepad* p : pads_) sum += static_cast<float>(SDL_GetGamepadAxis(p, a)) / 32767.0f;
    return std::clamp(sum, -1.0f, 1.0f);
}

} // namespace openday::app
