// Development-only bridge: exposes the same C API the WebAssembly build
// exports, over stdin/stdout, so tools/dev_server.js can serve the website
// backed by a natively compiled engine (useful when Emscripten is not
// installed, and for automated browser tests). Not used in deployment.
//
// Protocol: one command per line, one line of output per command.
//   set_config <12 numbers>    -> ok
//   clear_drops | reset | inject_loss -> ok
//   load_scenario <id>         -> 1 | 0
//   step <n>                   -> ticks executed
//   is_finished                -> 0 | 1
//   event_count                -> n
//   events <from> | history <from> | state | config | scenarios -> JSON

#include <iostream>
#include <sstream>
#include <string>

using namespace std;

extern "C" {
void sim_set_config(int, double, int, int, int, int, double, double, int, int, int, unsigned int);
void sim_clear_scripted_drops();
int sim_load_scenario(const char *);
void sim_reset();
int sim_step(int);
int sim_is_finished();
void sim_inject_loss();
int sim_event_count();
const char *sim_events_json(int);
const char *sim_state_json();
const char *sim_history_json(int);
const char *sim_config_json();
const char *sim_scenarios_json();
}

int main() {
    ios::sync_with_stdio(false);

    string line;

    while (getline(cin, line)) {
        istringstream in(line);

        string cmd;

        in >> cmd;

        if (cmd == "set_config") {
            int total, latency, jitter, bandwidth, queue, window, rto, adaptive;
            double loss, cwnd, ssthresh;
            unsigned seed;
            in >> total >> loss >> latency >> jitter >> bandwidth >> queue >> cwnd >> ssthresh >> window >> rto >>
                adaptive >> seed;
            sim_set_config(total, loss, latency, jitter, bandwidth, queue, cwnd, ssthresh, window, rto, adaptive, seed);
            cout << "ok\n";
        } else if (cmd == "clear_drops") { sim_clear_scripted_drops(); cout << "ok\n"; }
        else if (cmd == "reset") { sim_reset(); cout << "ok\n"; }
        else if (cmd == "inject_loss") { sim_inject_loss(); cout << "ok\n"; }
        else if (cmd == "load_scenario") { string id; in >> id; cout << sim_load_scenario(id.c_str()) << "\n"; }
        else if (cmd == "step") { int n = 1; in >> n; cout << sim_step(n) << "\n"; }
        else if (cmd == "is_finished") cout << sim_is_finished() << "\n";
        else if (cmd == "event_count") cout << sim_event_count() << "\n";
        else if (cmd == "events") { int f = 0; in >> f; cout << sim_events_json(f) << "\n"; }
        else if (cmd == "history") { int f = 0; in >> f; cout << sim_history_json(f) << "\n"; }
        else if (cmd == "state") cout << sim_state_json() << "\n";
        else if (cmd == "config") cout << sim_config_json() << "\n";
        else if (cmd == "scenarios") cout << sim_scenarios_json() << "\n";
        else cout << "error unknown command\n";

        cout.flush();
    };

    return 0;
};
