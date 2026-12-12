// Scripted gamepad for the macOS test build.
//
// Key presses posted to the window need it focused, and other programs (or other test sessions)
// can take the focus between a check and a press. When the environment variable GTAIV_INPUT
// names a file, this attaches a virtual SDL gamepad instead and plays the file: every 50 ms it
// takes the file's lines and deletes it. One command per line:
//
//   <control> <seconds>     hold a control, then release it (seconds default to 0.08)
//   hold <control>          press a control and keep it pressed while later lines run
//   release <control>       let go of a held control
//   wait <seconds>          do nothing
//
// Controls: a b x y lb rb lt rt back start up down left right (D-pad), l3 r3,
// stick-up stick-down stick-left stick-right (left stick), look-up look-down look-left look-right
// (right stick). Join controls with '+' to hold them together, e.g. "stick-left+rt 2".
// "hold rt" keeps the throttle down while later lines steer.

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Control {
  const char* name;
  int button;  // SDL_GamepadButton, or -1
  int axis;    // SDL_GamepadAxis, or -1
  int value;   // axis value while held
};

constexpr Control kControls[] = {
    {"a", SDL_GAMEPAD_BUTTON_SOUTH, -1, 0},
    {"b", SDL_GAMEPAD_BUTTON_EAST, -1, 0},
    {"x", SDL_GAMEPAD_BUTTON_WEST, -1, 0},
    {"y", SDL_GAMEPAD_BUTTON_NORTH, -1, 0},
    {"lb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, -1, 0},
    {"rb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, 0},
    {"l3", SDL_GAMEPAD_BUTTON_LEFT_STICK, -1, 0},
    {"r3", SDL_GAMEPAD_BUTTON_RIGHT_STICK, -1, 0},
    {"back", SDL_GAMEPAD_BUTTON_BACK, -1, 0},
    {"start", SDL_GAMEPAD_BUTTON_START, -1, 0},
    {"up", SDL_GAMEPAD_BUTTON_DPAD_UP, -1, 0},
    {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN, -1, 0},
    {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT, -1, 0},
    {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, -1, 0},
    {"lt", -1, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX},
    {"rt", -1, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX},
    {"stick-up", -1, SDL_GAMEPAD_AXIS_LEFTY, SDL_JOYSTICK_AXIS_MIN},
    {"stick-down", -1, SDL_GAMEPAD_AXIS_LEFTY, SDL_JOYSTICK_AXIS_MAX},
    {"stick-left", -1, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MIN},
    {"stick-right", -1, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX},
    {"look-up", -1, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN},
    {"look-down", -1, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MAX},
    {"look-left", -1, SDL_GAMEPAD_AXIS_RIGHTX, SDL_JOYSTICK_AXIS_MIN},
    {"look-right", -1, SDL_GAMEPAD_AXIS_RIGHTX, SDL_JOYSTICK_AXIS_MAX},
};

const Control* FindControl(const std::string& name) {
  for (const Control& candidate : kControls) {
    if (name == candidate.name) {
      return &candidate;
    }
  }
  std::fprintf(stderr, "input script: unknown control '%s'\n", name.c_str());
  return nullptr;
}

void Set(SDL_Joystick* pad, const Control& control, bool down) {
  if (control.button >= 0) {
    SDL_SetJoystickVirtualButton(pad, control.button, down);
  } else {
    SDL_SetJoystickVirtualAxis(pad, control.axis, static_cast<Sint16>(down ? control.value : 0));
  }
}

void Sleep(double seconds) {
  std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}

void Play(SDL_Joystick* pad, const std::string& script) {
  std::istringstream lines(script);
  std::string line;
  while (std::getline(lines, line)) {
    std::istringstream words(line);
    std::string name;
    if (!(words >> name)) {
      continue;
    }
    if (name == "hold" || name == "release") {
      std::string which;
      words >> which;
      if (const Control* control = FindControl(which)) {
        Set(pad, *control, name == "hold");
      }
      continue;
    }
    double seconds = 0.08;
    words >> seconds;
    if (name == "wait") {
      Sleep(seconds);
      continue;
    }
    std::vector<const Control*> held;
    std::istringstream parts(name);
    std::string part;
    while (std::getline(parts, part, '+')) {
      if (const Control* control = FindControl(part)) {
        held.push_back(control);
      }
    }
    for (const Control* control : held) {
      Set(pad, *control, true);
    }
    Sleep(seconds);
    for (const Control* control : held) {
      Set(pad, *control, false);
    }
    Sleep(0.05);
  }
}

}  // namespace

void StartInputScript() {
  const char* file = std::getenv("GTAIV_INPUT");
  if (!file || !*file) {
    return;
  }
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  SDL_VirtualJoystickDesc description;
  SDL_INIT_INTERFACE(&description);
  description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  description.naxes = SDL_GAMEPAD_AXIS_COUNT;
  description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  description.name = "GTA IV Script Gamepad";
  const SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
  SDL_Joystick* pad = id ? SDL_OpenJoystick(id) : nullptr;
  if (!pad) {
    std::fprintf(stderr, "input script: no virtual gamepad: %s\n", SDL_GetError());
    return;
  }
  std::fprintf(stderr, "input script: reading %s\n", file);
  std::thread([pad, path = std::string(file)] {
    for (;;) {
      std::ifstream in(path);
      if (in) {
        std::stringstream text;
        text << in.rdbuf();
        in.close();
        std::remove(path.c_str());
        Play(pad, text.str());
      }
      Sleep(0.05);
    }
  }).detach();
}
