/**
 * JS8Net
 * Copyright (C) 2026 Chris Olson AC9KH
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNUv3 General Public License as published by
 * the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://gnu.org>.
 */

#pragma once
#include <memory>
#include <string>
#include <vector>
#include "js8core/audio.hpp"

namespace js8net {

struct SimpleAudioDevice {
  std::string id;
  std::string name;
  bool is_default = false;
};

std::vector<SimpleAudioDevice> list_capture_devices();
std::vector<SimpleAudioDevice> list_playback_devices();

std::unique_ptr<js8core::AudioInput> make_miniaudio_input(std::string device_name_hint = "");
std::unique_ptr<js8core::AudioOutput> make_miniaudio_output(std::string device_name_hint = "");

}  // namespace js8net
