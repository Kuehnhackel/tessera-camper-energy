#pragma once
#include "esphome/core/component.h"
#include "esphome/components/smart_display/plugin_api.h"

namespace esphome::camper_energy {

// The plugin: the tile "flow", the power of a camper right now from sensors a person chooses.
class CamperEnergy : public Component, public tessera::Plugin {
 public:
  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
};

}  // namespace esphome::camper_energy
