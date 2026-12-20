#pragma once

#include "../core/types.hpp"

#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace cutzero {

struct AppState {
    std::string active_scenario_id;
    std::map<std::string, MaterialProfile> materials;
    std::vector<StockBoard> inventory;
    std::vector<CutPart> parts;
    SolverConfig config;
    OptimizationReport last_report;
    bool has_report = false;
    bool job_committed = false;
    std::vector<ExchangeListing> exchange_listings;
    std::vector<HarvestedLabel> last_harvested_labels;
    CumulativeStats cumulative_stats;
    int next_remnant_seq = 500;
    int next_part_seq = 100;
    int next_exchange_seq = 100;
    std::mutex mu;
};

int run_http_server(const std::string& host, int port, const std::string& web_dir);

} // namespace cutzero
