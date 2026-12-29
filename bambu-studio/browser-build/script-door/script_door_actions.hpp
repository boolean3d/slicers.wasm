// The slicer door's hand tools (script_door_actions.cpp): paint, layers, cut, transform.
#pragma once
#include <string>
#include <nlohmann/json.hpp>

// Runs one of the four; handled is false when what is none of them. Throws std::runtime_error in the screen's words.
nlohmann::json b3d_door_action(const std::string &what, const nlohmann::json &args, bool &handled);
// Each of the four with its inputs, for the door's help.
nlohmann::json b3d_door_actions_help();
