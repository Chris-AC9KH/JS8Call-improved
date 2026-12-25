#pragma once
#include <memory>
#include <string>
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

#include <vector>
#include "js8core/rig.hpp"

namespace js8net {

struct HamlibConfig {
  int rig_model = 2;
  std::string port = "127.0.0.1:4532";
  int baud_rate = 38400;
  int poll_interval_ms = 500;
};

std::unique_ptr<js8core::RigControl> make_hamlib_rig(HamlibConfig config);

}  // namespace js8net

namespace js8net {
struct SimpleRigModel {
  int id = 0;
  std::string mfg;
  std::string model;
};
std::vector<SimpleRigModel> list_rig_models();
}  // namespace js8net
