// netdesign: command-line entry point.
//
//   netdesign info <instance-dir>
//   netdesign evaluate <instance-dir> --open A,B,C [--scenarios N] [--oos] [--threads K]
//   netdesign solve <instance-dir> [--method milp|benders|brute] [--demand scenarios|mean|today] [--scenarios N] ...
//
// Exit codes: 0 success, 2 usage or input error.

#include <algorithm>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "netdesign/benders.hpp"
#include "netdesign/instance.hpp"
#include "netdesign/second_stage.hpp"
#include "netdesign/solve.hpp"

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
                 "  --threads    worker threads for the scenario LPs (default 1)\n"
                 "  --csv        print one line: scenarios,dcs,fixed,transport,total,p95_total,third_party,design\n"
                 "\n"
                 "  Sensitivity flags for evaluate and solve: --fixed-scale F, --transport-scale T, --demand-scale D,\n"
                 "  --close A,B (these candidate sites cannot be opened)\n"
                 "\n"
                 "  netdesign solve <instance-dir> [--method milp|benders|brute] [--demand scenarios|mean|today]\n"
                 "            [--scenarios N] [--weak] [--single-cut] [--no-lp-phase] [--time S] [--gap G]\n"
                 "            [--threads K] [--history file.csv] [--verbose] [--csv]\n"
                 "\n"
                 "  --method     milp: the extensive form in HiGHS (default); benders: Benders decomposition;\n"
                 "              brute: every design (small instances)\n"
                 "  --single-cut, --no-lp-phase   Benders variants (default: multi-cut with an LP phase)\n"
                 "  --threads    HiGHS threads (milp) or scenario LP workers (benders, brute)\n"
                 "  --history    benders: write iteration,seconds,phase,lower,upper,cuts to this CSV\n"
                 "  --demand     scenarios (default); mean: one scenario of mean demand; today: today's demand\n"
                 "  --weak       milp without the linking rows x_ijs <= d_js y_i\n"
                 "  --time       time limit in seconds (default 3600); --gap relative gap (default 1e-4)\n"
                 "  --csv        print one line: method,demand,scenarios,objective,bound,gap,seconds,status,design\n";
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

/// Sensitivity flags shared by evaluate and solve. Returns true if args[i] was one (and advances i).
struct Transform {
    double fixed = 1.0;
    double transport = 1.0;
    double demand = 1.0;
    std::vector<std::string> closed;

    bool parse(std::span<const std::string_view> args, std::size_t& i) {
        const std::string_view a = args[i];
        if (i + 1 >= args.size()) return false;
        if (a == "--fixed-scale") {
            fixed = std::stod(std::string(args[++i]));
        } else if (a == "--transport-scale") {
            transport = std::stod(std::string(args[++i]));
        } else if (a == "--demand-scale") {
            demand = std::stod(std::string(args[++i]));
        } else if (a == "--close") {
            closed = split_names(args[++i]);
        } else {
            return false;
        }
        return true;
    }
    [[nodiscard]] netdesign::Instance apply(const netdesign::Instance& inst) const {
        netdesign::Instance out = inst.scaled(fixed, transport, demand);
        return closed.empty() ? out : out.without_sites(closed);
    }
};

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
    bool csv = false;
    Transform transform;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view a = args[i];
        const bool has_value = i + 1 < args.size();
        if (transform.parse(args, i)) continue;
        if (a == "--open" && has_value) {
            open = args[++i];
        } else if (a == "--scenarios" && has_value) {
            scenarios = std::stoi(std::string(args[++i]));
        } else if (a == "--threads" && has_value) {
            threads = std::stoi(std::string(args[++i]));
        } else if (a == "--oos") {
            oos = true;
        } else if (a == "--csv") {
            csv = true;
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
    inst = transform.apply(inst);
    const netdesign::Design y = netdesign::design_from_names(inst, split_names(open));
    const netdesign::Evaluation e = netdesign::evaluate(inst, y, threads);
    if (csv) {
        std::vector<double> sorted = e.scenario_cost;
        std::sort(sorted.begin(), sorted.end());
        const double p95 =
            sorted[std::min(sorted.size() - 1, static_cast<std::size_t>(0.95 * static_cast<double>(sorted.size())))];
        int open_count = 0;
        for (char v : y) open_count += v;
        std::printf("%d,%d,%.2f,%.2f,%.2f,%.2f,%.1f,\"%s\"\n", inst.num_scenarios(), open_count, e.fixed_cost,
                    e.expected_second, e.total(), p95, e.expected_unmet, netdesign::design_to_string(inst, y).c_str());
        return 0;
    }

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

int cmd_solve(std::span<const std::string_view> args) {
    std::string dir;
    std::string method = "milp";
    std::string demand = "scenarios";
    int scenarios = 0;
    int threads = 1;
    bool csv = false;
    netdesign::MilpOptions milp;
    netdesign::BendersOptions benders;
    std::string history_path;
    Transform transform;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view a = args[i];
        const bool has_value = i + 1 < args.size();
        if (transform.parse(args, i)) continue;
        if (a == "--method" && has_value) {
            method = args[++i];
        } else if (a == "--demand" && has_value) {
            demand = args[++i];
        } else if (a == "--scenarios" && has_value) {
            scenarios = std::stoi(std::string(args[++i]));
        } else if (a == "--threads" && has_value) {
            threads = std::stoi(std::string(args[++i]));
        } else if (a == "--time" && has_value) {
            milp.time_limit = std::stod(std::string(args[++i]));
        } else if (a == "--gap" && has_value) {
            milp.mip_gap = std::stod(std::string(args[++i]));
        } else if (a == "--weak") {
            milp.strong = false;
        } else if (a == "--single-cut") {
            benders.multi_cut = false;
        } else if (a == "--no-lp-phase") {
            benders.lp_phase = false;
        } else if (a == "--verbose") {
            milp.verbose = true;
            benders.verbose = true;
        } else if (a == "--history" && has_value) {
            history_path = args[++i];
        } else if (a == "--csv") {
            csv = true;
        } else if (dir.empty() && !a.starts_with("--")) {
            dir = a;
        } else {
            print_usage();
            return kExitUsage;
        }
    }
    const bool known_demand = demand == "scenarios" || demand == "mean" || demand == "today";
    if (dir.empty() || !known_demand || (method != "milp" && method != "brute" && method != "benders")) {
        print_usage();
        return kExitUsage;
    }
    netdesign::Instance inst = netdesign::load_instance(dir, scenarios);
    if (demand == "mean") inst = inst.mean_value();
    if (demand == "today") inst = inst.today();
    inst = transform.apply(inst);

    milp.threads = threads;
    benders.threads = threads;
    benders.time_limit = milp.time_limit;
    benders.gap = milp.mip_gap;
    std::vector<netdesign::BendersProgress> history;
    netdesign::SolveResult r;
    if (method == "brute") {
        r = netdesign::brute_force(inst, threads);
    } else if (method == "benders") {
        r = netdesign::solve_benders(inst, benders, &history);
    } else {
        r = netdesign::solve_extensive(inst, milp);
    }
    if (!history_path.empty()) {
        std::ofstream out(history_path);
        out << "iteration,seconds,phase,lower,upper,cuts\n";
        for (const auto& h : history) {
            out << h.iteration << ',' << h.seconds << ',' << (h.integer_phase ? "mip" : "lp") << ',' << h.lower << ','
                << h.upper << ',' << h.cuts_added << '\n';
        }
    }
    const std::string design = r.design.empty() ? "" : netdesign::design_to_string(inst, r.design);
    std::string label = method == "milp" && !milp.strong ? "milp-weak" : method;
    if (method == "benders") {
        label += benders.multi_cut ? "-multi" : "-single";
        if (!benders.lp_phase) label += "-nolp";
        label += "-t" + std::to_string(threads);
    }
    if (csv) {
        std::printf("%s,%s,%d,%.2f,%.2f,%.6f,%.3f,%s,\"%s\"\n", label.c_str(), demand.c_str(), inst.num_scenarios(),
                    r.objective, r.bound, r.gap(), r.seconds, r.status.c_str(), design.c_str());
        return 0;
    }
    std::printf("method          %s\n", label.c_str());
    std::printf("demand          %s (%d scenario%s)\n", demand.c_str(), inst.num_scenarios(),
                inst.num_scenarios() == 1 ? "" : "s");
    std::printf("status          %s\n", r.status.c_str());
    std::printf("design          %s\n", design.c_str());
    std::printf("objective       $%.0f per year\n", r.objective);
    std::printf("bound           $%.0f (gap %.4f%%)\n", r.bound, 100.0 * r.gap());
    std::printf("time            %.2f s\n", r.seconds);
    if (r.nodes > 0) std::printf("nodes           %lld\n", r.nodes);
    if (r.iterations > 0) std::printf("iterations      %d (%lld scenario LPs)\n", r.iterations, r.lp_solves);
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
        if (command == "solve") return cmd_solve(args);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return kExitUsage;
    }
    print_usage();
    return kExitUsage;
}
