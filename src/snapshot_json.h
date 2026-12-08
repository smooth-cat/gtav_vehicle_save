#pragma once
#include "snapshot.h"
#include <nlohmann/json.hpp>

void to_json(nlohmann::json& j, const VehicleSnapshot& s);
void from_json(const nlohmann::json& j, VehicleSnapshot& s);
