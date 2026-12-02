// Standalone command-line front end for the simulator.
//
//   simulator                     run the default configuration
//   simulator <scenario>          run a named scenario (see --list)
//   simulator --list              list scenarios
//   simulator [options]           custom run, e.g. --packets 300 --loss 0.02
//
// Output: an event log followed by a summary. --verbose also prints per-ACK
// events (every send, ACK, cwnd increment); --quiet prints only the summary.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include "Simulation.h"
#include "Scenarios.h"

namespace {

void usage() {
    std::cout <<
        "Usage: simulator [scenario] [options]\n"
        "  --list               list built-in scenarios\n"
        "  --packets N          total packets to send\n"
        "  --loss P             random loss probability (0..1)\n"
        "  --latency T          one-way latency in ticks\n"
        "  --jitter T           extra random delay 0..T (reordering)\n"
        "  --bandwidth B        bottleneck packets per tick (0 = unlimited)\n"
        "  --queue Q            bottleneck queue capacity (0 = unlimited)\n"
        "  --cwnd C             initial congestion window\n"
        "  --ssthresh S         initial slow start threshold\n"
        "  --window W           receiver / configured window limit\n"
        "  --rto T              initial retransmission timeout (ticks)\n"
        "  --fixed-rto          disable the adaptive RFC 6298 estimator\n"
        "  --drop SEQ           drop SEQ on its first transmission (repeatable)\n"
        "  --seed N             RNG seed\n"
        "  --verbose | --quiet  event log detail\n";
}

bool isPerPacketNoise(const Event &e) {
    switch (e.type) {
        case EventType::PacketSent:
        case EventType::PacketDelivered:
        case EventType::AckSent:
        case EventType::AckReceived:
        case EventType::RttSample:
            return true;
        case EventType::CwndChange:
            return !e.major;
        default:
            return false;
    }
}

} // namespace

int main(int argc, char **argv) {
    SimulationConfig config;
    std::string title = "Custom run";
    bool verbose = false, quiet = false;

    int i = 1;
    if (i < argc && argv[i][0] != '-') {
        const Scenario *s = findScenario(argv[i]);
        if (!s) {
            std::cerr << "Unknown scenario '" << argv[i] << "'. Use --list.\n";
            return 1;
        }
        config = s->config;
        title = s->name + " - " + s->description;
        i++;
    }

    for (; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> const char * {
            if (i + 1 >= argc) { std::cerr << "Missing value for " << a << "\n"; std::exit(1); }
            return argv[++i];
        };
        if (a == "--list") {
            for (const Scenario &s : allScenarios()) std::cout << s.id << "\t" << s.name << "\n";
            return 0;
        } else if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (a == "--packets") config.sender.totalPackets = std::atoi(next());
        else if (a == "--loss") config.network.lossProbability = std::atof(next());
        else if (a == "--latency") config.network.latency = std::atoi(next());
        else if (a == "--jitter") config.network.jitter = std::atoi(next());
        else if (a == "--bandwidth") config.network.bandwidth = std::atoi(next());
        else if (a == "--queue") config.network.queueCapacity = std::atoi(next());
        else if (a == "--cwnd") config.sender.initialCwnd = std::atof(next());
        else if (a == "--ssthresh") config.sender.initialSsthresh = std::atof(next());
        else if (a == "--window") config.sender.windowSize = std::atoi(next());
        else if (a == "--rto") config.sender.initialRto = std::atoi(next());
        else if (a == "--fixed-rto") config.sender.adaptiveRto = false;
        else if (a == "--drop") config.network.scriptedDrops.insert(std::atoi(next()));
        else if (a == "--seed") config.network.seed = static_cast<unsigned>(std::strtoul(next(), nullptr, 10));
        else if (a == "--verbose") verbose = true;
        else if (a == "--quiet") quiet = true;
        else { std::cerr << "Unknown option " << a << "\n"; usage(); return 1; }
    }

    Simulation sim(config);
    sim.run();

    if (!quiet) {
        std::cout << title << "\n\n";
        for (const Event &e : sim.getEvents()) {
            if (!verbose && isPerPacketNoise(e)) continue;
            std::printf("[t=%5d] %-21s %s\n", e.tick, eventTypeName(e.type), e.message.c_str());
        }
        std::cout << "\n";
    }

    const Sender &s = sim.getSender();
    const Receiver &r = sim.getReceiver();
    const Network &n = sim.getNetwork();
    std::printf("Summary\n");
    std::printf("  completed            %s at tick %d\n", sim.isComplete() ? "yes" : "NO (tick limit)",
                sim.currentTick() - 1);
    std::printf("  packets delivered    %d / %d\n", r.deliveredCount, config.sender.totalPackets);
    std::printf("  transmissions        %d (%d retransmissions)\n", s.packetsSent, s.retransmissions);
    std::printf("  fast retransmits     %d\n", s.fastRetransmits);
    std::printf("  timeouts             %d\n", s.timeouts);
    std::printf("  packets dropped      %d (%d queue overflow)\n", n.droppedPackets, n.queueDrops);
    std::printf("  duplicate ACKs       %d\n", s.duplicateAcksReceived);
    std::printf("  final cwnd/ssthresh  %.2f / %.2f\n", s.getCongestionWindow(), s.getSlowStartThreshold());
    std::printf("  final RTO / SRTT     %d / %.2f ticks\n", s.retransmissionTimeout, s.getSmoothedRtt());
    if (sim.currentTick() > 0)
        std::printf("  average goodput      %.3f packets/tick\n",
                    static_cast<double>(r.deliveredCount) / sim.currentTick());

    return sim.isComplete() ? 0 : 2;
}
