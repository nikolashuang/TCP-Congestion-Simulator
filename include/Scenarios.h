#pragma once
#include "Simulation.h"
#include <string>
#include <vector>

// Deterministic, named configurations that each isolate one mechanism.
// Shared by the CLI, the test suite and the web frontend.
struct Scenario {
    std::string id;
    std::string name;
    std::string description;
    SimulationConfig config;
};

const std::vector<Scenario> &allScenarios();
const Scenario *findScenario(const std::string &id);
