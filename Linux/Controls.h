#pragma once
#include <SDL2/SDL.h>
#include <algorithm>
#include <array>

namespace Comfy::LinuxInput {
// Menu actions use the same indices as GameRuntime::MenuAction.
enum Action { None=-1, Up, Down, Left, Right, Confirm, Back, Sort, Options, Vocal, Previous, Next };
struct Binding {
    int id = 0;
    int note = -1;
    Action menu = None;
    int trigger = -1;
};

inline Binding keyboard(SDL_Scancode key) {
    // PlaySession uses the PC binding IDs to light the correct Classic cluster.
    const int id = 100 + int(key);
    switch (key) {
    case SDL_SCANCODE_W: return {100,0,Up};
    case SDL_SCANCODE_UP: return {101,0,Up};
    case SDL_SCANCODE_I: return {102,0};
    case SDL_SCANCODE_A: return {103,1,Left};
    case SDL_SCANCODE_LEFT: return {104,1,Left};
    case SDL_SCANCODE_J: return {105,1,Back};
    case SDL_SCANCODE_S: return {106,2,Down};
    case SDL_SCANCODE_DOWN: return {107,2,Down};
    case SDL_SCANCODE_K: return {108,2,Confirm};
    case SDL_SCANCODE_D: return {109,3,Right};
    case SDL_SCANCODE_RIGHT: return {110,3,Right};
    case SDL_SCANCODE_L: return {111,3};
    case SDL_SCANCODE_Q: return {112,4,Previous};
    case SDL_SCANCODE_U: return {113,4};
    case SDL_SCANCODE_E: return {114,5,Next};
    case SDL_SCANCODE_O: return {115,5,Options};
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: return {id,-1,Confirm};
    case SDL_SCANCODE_ESCAPE: return {id,-1,Back};
    case SDL_SCANCODE_T: case SDL_SCANCODE_TAB: return {id,-1,Sort};
    case SDL_SCANCODE_C: return {id,-1,Vocal};
    default: return {};
    }
}

inline Binding button(int key) {
    // IDs 40000..40007 resolve the user's configurable pad bindings.
    switch (key) {
    case SDL_CONTROLLER_BUTTON_Y: return {40000,-1,Options};
    case SDL_CONTROLLER_BUTTON_X: return {40001,-1,Vocal};
    case SDL_CONTROLLER_BUTTON_A: return {40002,-1,Confirm};
    case SDL_CONTROLLER_BUTTON_B: return {40003,-1,Back};
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return {40004,-1,Up};
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return {40005,-1,Left};
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return {40006,-1,Down};
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return {40007,-1,Right};
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return {40020,-1,Left,0};
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return {40021,-1,Right,1};
    case SDL_CONTROLLER_BUTTON_START: return {0,-1,Confirm};
    case SDL_CONTROLLER_BUTTON_BACK: return {0,-1,Sort};
    default: return {};
    }
}

struct Axes {
    std::array<bool,8> held{};
    template<class Emit>
    void change(int axis, int value, Emit emit) {
        auto edge = [&](int slot, int strength, Binding bind) {
            const bool down = strength > (held[slot] ? 8500 : 12450);
            if (held[slot] == down) return;
            held[slot] = down;
            emit(bind,down);
        };
        switch (axis) {
        case SDL_CONTROLLER_AXIS_LEFTX:
        case SDL_CONTROLLER_AXIS_RIGHTX: {
            const int index = axis==SDL_CONTROLLER_AXIS_LEFTX ? 0 : 2;
            edge(index,-value,{800+index,4,Left});
            edge(index+1,value,{801+index,5,Right});
            break;
        }
        case SDL_CONTROLLER_AXIS_LEFTY:
            edge(4,-value,{0,-1,Up});
            edge(5,value,{0,-1,Down});
            break;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: edge(6,value,{40022,-1,Previous,2}); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: edge(7,value,{40023,-1,Next,3}); break;
        }
    }
};

// Use the event time for judgement even when several inputs arrive in one frame.
inline double inputTime(double chart, Uint32 ticks, Uint32 stamp) {
    const auto age = static_cast<Sint32>(ticks - stamp);
    return std::max(0.,chart - std::clamp(age,0,100)*0.001);
}
}
