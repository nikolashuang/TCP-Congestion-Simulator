#pragma once
#include "Simulation.h"
#include <string>
#include <vector>

using namespace std;

// Deterministic, named configurations that each isolate one mechanism.
// Shared by the CLI, the test suite and the web frontend.
struct Scenario {
    string id;
    string name;
    string description;
    SimulationConfig config;
};

const vector<Scenario> &allScenarios();
const Scenario *findScenario(const string &id);
