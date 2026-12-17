// netdesign: command-line entry point.
//
//   netdesign info <instance-dir>
//   netdesign evaluate <instance-dir> --open A,B,C [--scenarios N] [--oos] [--threads K]
//
// Exit codes: 0 success, 2 usage or input error.

#include <cstdio>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "netdesign/instance.hpp"
#include "netdesign/second_stage.hpp"

namespace {

constexpr int kExitUsage = 2;

void print_usage() {
    std::cerr << "usage:\n"
                 "  netdesign info <instance-dir>\n"
                 "  netdesign evaluate <instance-dir> --open A,B,C [--scenarios N] [--oos] [--threads K]\n"
                 "\n"
                 "  --open       comma-separated names of the open sites (as in sites.csv)\n"
                 "  --scenarios  use only the first N scenarios (default: all)\n"
                 "  --oos        score on scenarios_oos.csv (out of sample) instead of scenarios.csv\n"
                 "  --threads    worker threads for the scenario LPs (default 1)\n";
}

std::vector<std::string> split_names(std::string_view list) {
    std::vector<std::string> out;
    while (!list.empty()) {
        const auto comma = list.find(',');
        out.emplace_back(list.substr(0, comma));
        list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
    }
    return out;
}

int cmd_info(std::span<const std::string_view> args) {
    if (args.size() != 1) {
        print_usage();
        return kExitUsage;
    }
    const netdesign::Instance inst = netdesign::load_instance(std::string(args[0]));
    double people = 0.0;
    double today = 0.0;
    for (const auto& c : inst.cities) {
        people += c.population;
        today += c.base_demand;
    }
    double mean = 0.0;
    for (int s = 0; s < inst.num_scenarios(); ++s) {
        for (int j = 0; j < inst.num_cities(); ++j)
            mean += inst.probability[static_cast<std::size_t>(s)] * inst.d(j, s);
    }
    std::printf("sites           %d\n", inst.num_sites());
    std::printf("cities          %d (%.1fM people)\n", inst.num_cities(), people / 1e6);
    std::printf("scenarios       %d\n", inst.num_scenarios());
    std::printf("demand today    %.0f pallets/yr\n", today);
    std::printf("demand year 5   %.0f pallets/yr (mean over scenarios)\n", mean);
    std::printf("penalty         $%.0f per pallet\n", inst.penalty);
    return 0;
}

int cmd_evaluate(std::span<const std::string_view> args) {
    std::string dir;
    std::string open;
    int scenarios = 0;
    int threads = 1;
    bool oos = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view a = args[i];
        const bool has_value = i + 1 < args.size();
        if (a == "--open" && has_value) {
            open = args[++i];
        } else if (a == "--scenarios" && has_value) {
            scenarios = std::stoi(std::string(args[++i]));
        } else if (a == "--threads" && has_value) {
            threads = std::stoi(std::string(args[++i]));
        } else if (a == "--oos") {
            oos = true;
        } else if (dir.empty() && !a.starts_with("--")) {
            dir = a;
        } else {
            print_usage();
            return kExitUsage;
        }
    }
    if (dir.empty() || open.empty()) {
        print_usage();
        return kExitUsage;
    }
    netdesign::Instance inst = netdesign::load_instance(dir, oos ? 1 : scenarios);
    if (oos) inst = inst.with_scenarios(std::string(dir) + "/scenarios_oos.csv", scenarios);
    const netdesign::Design y = netdesign::design_from_names(inst, split_names(open));
    const netdesign::Evaluation e = netdesign::evaluate(inst, y, threads);

    std::printf("design          %s\n", netdesign::design_to_string(inst, y).c_str());
    std::printf("scenarios       %d%s\n", inst.num_scenarios(), oos ? " (out of sample)" : "");
    std::printf("fixed cost      $%.0f\n", e.fixed_cost);
    std::printf("transport       $%.0f (expected)\n", e.expected_second);
    std::printf("total           $%.0f per year\n", e.total());
    std::printf("third party     %.0f pallets/yr (expected)\n", e.expected_unmet);
    for (int i = 0; i < inst.num_sites(); ++i) {
        if (y[static_cast<std::size_t>(i)] == 0) continue;
        const auto& site = inst.sites[static_cast<std::size_t>(i)];
        std::printf("  %-16s %9.0f pallets/yr  %5.1f%% of capacity\n", site.name.c_str(),
                    e.expected_flow[static_cast<std::size_t>(i)],
                    100.0 * e.expected_flow[static_cast<std::size_t>(i)] / site.capacity);
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> raw(argv, static_cast<std::size_t>(argc));
    if (raw.size() < 2) {
        print_usage();
        return kExitUsage;
    }
    const std::vector<std::string_view> args(raw.begin() + 2, raw.end());
    const std::string_view command = raw[1];
    try {
        if (command == "info") return cmd_info(args);
        if (command == "evaluate") return cmd_evaluate(args);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return kExitUsage;
    }
    print_usage();
    return kExitUsage;
}
