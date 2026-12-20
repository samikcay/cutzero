#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
static inline void close_socket(SocketHandle s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
static constexpr SocketHandle kInvalidSocket = -1;
static inline void close_socket(SocketHandle s) { close(s); }
#endif

#include "http_server.hpp"

#include "../core/optimizer.hpp"
#include "../core/vision.hpp"
#include "../data/presets.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>
#include <unordered_set>

namespace cutzero {

namespace {

// --- JSON Serialization Helpers ---

JsonValue serialize_material(const MaterialProfile& m) {
    JsonValue o = JsonValue::make_object();
    o["id"] = m.id;
    o["name"] = m.name;
    o["thickness_mm"] = m.thickness_mm;
    o["density_kg_m3"] = m.density_kg_m3;
    o["cost_per_m2_usd"] = m.cost_per_m2_usd;
    o["co2e_per_kg"] = m.co2e_per_kg;
    o["default_sheet_w_mm"] = m.default_sheet_w_mm;
    o["default_sheet_h_mm"] = m.default_sheet_h_mm;
    o["default_grain_locked"] = m.default_grain_locked;
    o["color_hex"] = m.color_hex;
    return o;
}

JsonValue serialize_board(const StockBoard& b) {
    JsonValue o = JsonValue::make_object();
    o["id"] = b.id;
    o["type"] = stock_type_to_string(b.type);
    o["material_id"] = b.material_id;
    o["width_mm"] = b.width_mm;
    o["height_mm"] = b.height_mm;
    o["age_days"] = b.age_days;
    o["location_tag"] = b.location_tag;
    o["status"] = stock_status_to_string(b.status);
    return o;
}

JsonValue serialize_part(const CutPart& p) {
    JsonValue o = JsonValue::make_object();
    o["id"] = p.id;
    o["label"] = p.label;
    o["material_id"] = p.material_id;
    o["width_mm"] = p.width_mm;
    o["height_mm"] = p.height_mm;
    o["quantity"] = p.quantity;
    o["grain_locked"] = p.grain_locked;
    return o;
}

JsonValue serialize_config(const SolverConfig& c) {
    JsonValue o = JsonValue::make_object();
    o["mode"] = cut_mode_to_string(c.mode);
    o["kerf_mm"] = c.kerf_mm;
    o["min_remnant_w_mm"] = c.min_remnant_w_mm;
    o["min_remnant_h_mm"] = c.min_remnant_h_mm;
    o["offcut_first"] = c.offcut_first;
    o["time_budget_ms"] = c.time_budget_ms;
    o["threads"] = c.threads;
    return o;
}

JsonValue serialize_layout(const BoardLayout& l) {
    JsonValue o = JsonValue::make_object();
    o["board_id"] = l.board_id;
    o["board_type"] = stock_type_to_string(l.board_type);
    o["material_id"] = l.material_id;
    o["material_name"] = l.material_name;
    o["width_mm"] = l.width_mm;
    o["height_mm"] = l.height_mm;
    o["age_days"] = l.age_days;
    o["location_tag"] = l.location_tag;
    o["used_parts_area_m2"] = l.used_parts_area_m2;
    o["reusable_remnant_area_m2"] = l.reusable_remnant_area_m2;
    o["baseline_kept_slab_area_m2"] = l.baseline_kept_slab_area_m2;
    o["untracked_clutter_area_m2"] = l.untracked_clutter_area_m2;
    o["kerf_and_scrap_area_m2"] = l.kerf_and_scrap_area_m2;
    o["utilization_pct"] = l.utilization_pct;
    o["effective_yield_pct"] = l.effective_yield_pct;

    JsonValue placements = JsonValue::make_array();
    for (const auto& p : l.placements) {
        JsonValue po = JsonValue::make_object();
        po["part_id"] = p.part_id;
        po["label"] = p.label;
        po["instance_index"] = p.instance_index;
        po["x"] = p.x;
        po["y"] = p.y;
        po["w"] = p.w;
        po["h"] = p.h;
        po["rotated"] = p.rotated;
        po["grain_locked"] = p.grain_locked;
        po["cut_order"] = p.cut_order;
        po["released_at_step"] = p.released_at_step;
        placements.push_back(std::move(po));
    }
    o["placements"] = std::move(placements);

    JsonValue steps = JsonValue::make_array();
    for (const auto& cs : l.cut_steps) {
        JsonValue so = JsonValue::make_object();
        so["step_number"] = cs.step_number;
        so["is_vertical"] = cs.is_vertical;
        so["x1"] = cs.x1;
        so["y1"] = cs.y1;
        so["x2"] = cs.x2;
        so["y2"] = cs.y2;
        so["kerf_mm"] = cs.kerf_mm;
        so["description"] = cs.description;
        steps.push_back(std::move(so));
    }
    o["cut_steps"] = std::move(steps);

    JsonValue leftovers = JsonValue::make_array();
    for (const auto& lo : l.leftovers) {
        JsonValue lo_obj = JsonValue::make_object();
        lo_obj["x"] = lo.x;
        lo_obj["y"] = lo.y;
        lo_obj["w"] = lo.w;
        lo_obj["h"] = lo.h;
        lo_obj["reusable"] = lo.reusable;
        lo_obj["baseline_kept_slab"] = lo.baseline_kept_slab;
        lo_obj["harvested_remnant_id"] = lo.harvested_remnant_id;
        leftovers.push_back(std::move(lo_obj));
    }
    o["leftovers"] = std::move(leftovers);
    return o;
}

JsonValue serialize_metrics(const ImpactMetrics& m) {
    JsonValue o = JsonValue::make_object();
    o["fresh_sheets_used"] = m.fresh_sheets_used;
    o["remnants_consumed"] = m.remnants_consumed;
    o["new_remnants_harvested"] = m.new_remnants_harvested;
    o["unplaced_parts_count"] = m.unplaced_parts_count;
    JsonValue ul = JsonValue::make_array();
    for (const auto& lbl : m.unplaced_labels) ul.push_back(lbl);
    o["unplaced_labels"] = std::move(ul);
    o["total_board_area_m2"] = m.total_board_area_m2;
    o["parts_area_m2"] = m.parts_area_m2;
    o["reusable_area_m2"] = m.reusable_area_m2;
    o["immediate_scrap_area_m2"] = m.immediate_scrap_area_m2;
    o["untracked_clutter_area_m2"] = m.untracked_clutter_area_m2;
    o["kept_slab_area_m2"] = m.kept_slab_area_m2;
    o["true_waste_area_m2"] = m.true_waste_area_m2;
    o["true_waste_pct"] = m.true_waste_pct;
    o["true_waste_kg"] = m.true_waste_kg;
    o["material_cost_usd"] = m.material_cost_usd;
    o["embodied_co2e_kg"] = m.embodied_co2e_kg;
    return o;
}

JsonValue serialize_report(const OptimizationReport& r) {
    JsonValue o = JsonValue::make_object();
    o["config"] = serialize_config(r.config);

    JsonValue cz = JsonValue::make_array();
    for (const auto& l : r.cutzero_layouts) cz.push_back(serialize_layout(l));
    o["cutzero_layouts"] = std::move(cz);

    JsonValue bl = JsonValue::make_array();
    for (const auto& l : r.baseline_layouts) bl.push_back(serialize_layout(l));
    o["baseline_layouts"] = std::move(bl);

    o["cutzero_metrics"] = serialize_metrics(r.cutzero_metrics);
    o["baseline_metrics"] = serialize_metrics(r.baseline_metrics);

    JsonValue d = JsonValue::make_object();
    d["fresh_sheets_saved"] = r.savings.fresh_sheets_saved;
    d["waste_reduced_m2"] = r.savings.waste_reduced_m2;
    d["waste_reduced_kg"] = r.savings.waste_reduced_kg;
    d["co2e_saved_kg"] = r.savings.co2e_saved_kg;
    d["cost_saved_usd"] = r.savings.cost_saved_usd;
    d["waste_reduction_pct"] = r.savings.waste_reduction_pct;
    o["savings"] = std::move(d);

    o["iterations_evaluated"] = r.iterations_evaluated;
    o["threads_used"] = r.threads_used;
    o["solve_time_ms"] = r.solve_time_ms;

    JsonValue conv = JsonValue::make_array();
    for (const auto& cp : r.convergence_history) {
        JsonValue co = JsonValue::make_object();
        co["iteration"] = cp.iteration;
        co["best_cost"] = cp.best_cost;
        co["waste_pct"] = cp.waste_pct;
        conv.push_back(std::move(co));
    }
    o["convergence_history"] = std::move(conv);
    return o;
}

JsonValue serialize_exchange_listing(const ExchangeListing& e) {
    JsonValue o = JsonValue::make_object();
    o["id"] = e.id;
    o["board_id"] = e.board_id;
    o["workshop_name"] = e.workshop_name;
    o["district"] = e.district;
    o["distance_km"] = e.distance_km;
    o["material_id"] = e.material_id;
    o["material_name"] = e.material_name;
    o["width_mm"] = e.width_mm;
    o["height_mm"] = e.height_mm;
    o["estimated_weight_kg"] = e.estimated_weight_kg;
    o["co2e_saved_kg"] = e.co2e_saved_kg;
    o["price_usd"] = e.price_usd;
    o["suggested_use"] = e.suggested_use;
    o["claimed"] = e.claimed;
    o["claimed_by"] = e.claimed_by;
    return o;
}

JsonValue serialize_label(const HarvestedLabel& lbl) {
    JsonValue o = JsonValue::make_object();
    o["remnant_id"] = lbl.remnant_id;
    o["material_id"] = lbl.material_id;
    o["material_name"] = lbl.material_name;
    o["width_mm"] = lbl.width_mm;
    o["height_mm"] = lbl.height_mm;
    o["area_m2"] = lbl.area_m2;
    o["location_tag"] = lbl.location_tag;
    o["source_board_id"] = lbl.source_board_id;
    return o;
}

JsonValue serialize_cumulative(const CumulativeStats& s) {
    JsonValue o = JsonValue::make_object();
    o["jobs_committed"] = s.jobs_committed;
    o["sheets_saved"] = s.sheets_saved;
    o["remnants_reused"] = s.remnants_reused;
    o["remnants_harvested"] = s.remnants_harvested;
    o["waste_diverted_kg"] = s.waste_diverted_kg;
    o["co2e_avoided_kg"] = s.co2e_avoided_kg;
    o["cost_saved_usd"] = s.cost_saved_usd;
    o["community_claims"] = s.community_claims;
    o["community_diverted_kg"] = s.community_diverted_kg;
    o["community_co2e_kg"] = s.community_co2e_kg;
    return o;
}

JsonValue serialize_state(const AppState& st) {
    JsonValue o = JsonValue::make_object();
    o["active_scenario_id"] = st.active_scenario_id;

    JsonValue mats = JsonValue::make_array();
    for (const auto& [_, m] : st.materials) mats.push_back(serialize_material(m));
    o["materials"] = std::move(mats);

    JsonValue scenarios = JsonValue::make_array();
    for (const auto& sc : build_default_scenarios()) {
        JsonValue so = JsonValue::make_object();
        so["id"] = sc.id;
        so["name"] = sc.name;
        so["subtitle"] = sc.subtitle;
        scenarios.push_back(std::move(so));
    }
    o["scenarios"] = std::move(scenarios);

    JsonValue inv = JsonValue::make_array();
    for (const auto& b : st.inventory) inv.push_back(serialize_board(b));
    o["inventory"] = std::move(inv);

    JsonValue pts = JsonValue::make_array();
    for (const auto& p : st.parts) pts.push_back(serialize_part(p));
    o["parts"] = std::move(pts);

    o["config"] = serialize_config(st.config);
    o["has_report"] = st.has_report;
    o["job_committed"] = st.job_committed;
    if (st.has_report) {
        o["report"] = serialize_report(st.last_report);
    }

    JsonValue ex = JsonValue::make_array();
    for (const auto& e : st.exchange_listings) ex.push_back(serialize_exchange_listing(e));
    o["exchange_listings"] = std::move(ex);

    JsonValue labels = JsonValue::make_array();
    for (const auto& lbl : st.last_harvested_labels) labels.push_back(serialize_label(lbl));
    o["harvested_labels"] = std::move(labels);

    o["cumulative_stats"] = serialize_cumulative(st.cumulative_stats);
    o["engine"] = "C++20 Native (Multi-Threaded SA + Homography)";
    return o;
}

void recompute_report(AppState& st) {
    st.job_committed = false;
    st.last_harvested_labels.clear();
    st.last_report = solve_optimization(st.parts, st.inventory, st.materials, st.config, st.next_remnant_seq);
    st.has_report = true;
}

void load_scenario_into_state(AppState& st, const std::string& scenario_id) {
    ScenarioPreset sc = load_scenario_by_id(scenario_id);
    st.active_scenario_id = sc.id;
    st.inventory = std::move(sc.remnants);
    st.parts = std::move(sc.parts);
    st.config = sc.default_config;
    st.last_harvested_labels.clear();
    recompute_report(st);
}

void init_state(AppState& st) {
    st.materials = build_default_materials();
    st.exchange_listings = build_initial_exchange_listings(st.materials);
    st.cumulative_stats = CumulativeStats{};
    st.last_harvested_labels.clear();
    st.next_remnant_seq = 500;
    st.next_part_seq = 100;
    st.next_exchange_seq = 100;
    load_scenario_into_state(st, "cabinetry");
}

// --- HTTP Helpers ---

struct HttpRequest {
    std::string method;
    std::string path;
    std::string body;
};

struct HttpResponse {
    int status = 200;
    std::string status_text = "OK";
    std::string content_type = "application/json; charset=utf-8";
    std::string body;
};

std::string mime_type_for_path(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (ext == ".html") return "text/html; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".ico") return "image/x-icon";
    return "application/octet-stream";
}

HttpResponse json_response(const JsonValue& val, int status = 200, const std::string& status_text = "OK") {
    HttpResponse r;
    r.status = status;
    r.status_text = status_text;
    r.content_type = "application/json; charset=utf-8";
    r.body = val.serialize(4);
    return r;
}

HttpResponse error_response(int status, const std::string& msg) {
    JsonValue o = JsonValue::make_object();
    o["ok"] = false;
    o["error"] = msg;
    return json_response(o, status, status == 404 ? "Not Found" : "Bad Request");
}

bool read_http_request(SocketHandle client, HttpRequest& req) {
    std::string buffer;
    char chunk[8192];
    std::size_t header_end = std::string::npos;

    while (buffer.size() < 4 * 1024 * 1024) {
        int n = recv(client, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        buffer.append(chunk, static_cast<std::size_t>(n));
        header_end = buffer.find("\r\n\r\n");
        if (header_end != std::string::npos) break;
    }
    if (header_end == std::string::npos) return false;

    std::string header_part = buffer.substr(0, header_end);
    std::size_t body_start = header_end + 4;

    std::istringstream hss(header_part);
    std::string request_line;
    if (!std::getline(hss, request_line)) return false;
    if (!request_line.empty() && request_line.back() == '\r') request_line.pop_back();

    std::istringstream rls(request_line);
    std::string target;
    if (!(rls >> req.method >> target)) return false;

    std::size_t qpos = target.find('?');
    req.path = (qpos == std::string::npos) ? target : target.substr(0, qpos);

    std::size_t content_length = 0;
    std::string line;
    while (std::getline(hss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (key == "content-length") {
            std::string val = line.substr(colon + 1);
            content_length = static_cast<std::size_t>(std::strtoull(val.c_str(), nullptr, 10));
        }
    }

    if (content_length > 4 * 1024 * 1024) return false;

    req.body = buffer.substr(body_start);
    while (req.body.size() < content_length) {
        int n = recv(client, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        req.body.append(chunk, static_cast<std::size_t>(n));
    }
    if (req.body.size() > content_length) {
        req.body.resize(content_length);
    }
    return true;
}

void send_all(SocketHandle client, const std::string& data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
#ifdef _WIN32
        int n = send(client, data.data() + sent, static_cast<int>(std::min<std::size_t>(65536, data.size() - sent)), 0);
#else
        ssize_t n = send(client, data.data() + sent, std::min<std::size_t>(65536, data.size() - sent), MSG_NOSIGNAL);
#endif
        if (n <= 0) break;
        sent += static_cast<std::size_t>(n);
    }
}

void send_http_response(SocketHandle client, const HttpResponse& resp) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << resp.status << " " << resp.status_text << "\r\n"
        << "Content-Type: " << resp.content_type << "\r\n"
        << "Content-Length: " << resp.body.size() << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        << "Access-Control-Allow-Headers: Content-Type\r\n"
        << "Cache-Control: no-store\r\n"
        << "Connection: close\r\n\r\n";
    std::string header = oss.str();
    send_all(client, header);
    send_all(client, resp.body);
}

HttpResponse serve_static_file(const std::string& web_dir, const std::string& req_path) {
    std::string rel = req_path;
    if (rel == "/" || rel.empty()) rel = "/index.html";
    if (rel.find("..") != std::string::npos || rel.find('\\') != std::string::npos) {
        return error_response(400, "Invalid path");
    }
    if (!rel.empty() && rel[0] == '/') rel.erase(0, 1);

    std::filesystem::path full = std::filesystem::path(web_dir) / rel;
    if (!std::filesystem::exists(full) || !std::filesystem::is_regular_file(full)) {
        return error_response(404, "File not found");
    }
    std::ifstream ifs(full, std::ios::binary);
    if (!ifs) return error_response(404, "Cannot open file");

    std::ostringstream oss;
    oss << ifs.rdbuf();
    HttpResponse r;
    r.status = 200;
    r.status_text = "OK";
    r.content_type = mime_type_for_path(full);
    r.body = oss.str();
    return r;
}

HttpResponse handle_api_request(AppState& state, const HttpRequest& req) {
    if (req.method == "GET" && req.path == "/api/state") {
        std::lock_guard<std::mutex> lock(state.mu);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/scenario") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        std::string id = body.get("id").as_string("cabinetry");
        std::lock_guard<std::mutex> lock(state.mu);
        load_scenario_into_state(state, id);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/reset") {
        std::lock_guard<std::mutex> lock(state.mu);
        init_state(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/stock/add") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);

        double w = body.get("width_mm").as_double(0.0);
        double h = body.get("height_mm").as_double(0.0);
        std::string mat_id = body.get("material_id").as_string("birch18");
        int age = std::max(0, body.get("age_days").as_int(0));
        std::string loc = body.get("location_tag").as_string("Scanner Intake");

        if (w < 10.0 || h < 10.0 || w > 12000.0 || h > 12000.0) {
            return error_response(400, "Dimensions must be between 10mm and 12000mm.");
        }

        std::lock_guard<std::mutex> lock(state.mu);
        if (state.materials.find(mat_id) == state.materials.end()) {
            return error_response(400, "Unknown material_id: " + mat_id);
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "REM-%03d", state.next_remnant_seq++);
        StockBoard nb;
        nb.id = buf;
        nb.type = StockType::Remnant;
        nb.material_id = mat_id;
        nb.width_mm = w;
        nb.height_mm = h;
        nb.age_days = age;
        nb.location_tag = loc;
        nb.status = StockStatus::Available;
        state.inventory.insert(state.inventory.begin(), nb);
        recompute_report(state);

        JsonValue out = serialize_state(state);
        out["added_board_id"] = nb.id;
        return json_response(out);
    }

    if (req.method == "POST" && req.path == "/api/stock/delete") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        std::string id = body.get("id").as_string("");

        std::lock_guard<std::mutex> lock(state.mu);
        state.inventory.erase(
            std::remove_if(state.inventory.begin(), state.inventory.end(), [&](const StockBoard& b) {
                return b.id == id;
            }),
            state.inventory.end()
        );
        state.exchange_listings.erase(
            std::remove_if(state.exchange_listings.begin(), state.exchange_listings.end(), [&](const ExchangeListing& l) {
                return !l.claimed && l.board_id == id;
            }),
            state.exchange_listings.end()
        );
        recompute_report(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/parts/set") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        if (!body.has("parts") || !body.get("parts").is_array()) {
            return error_response(400, "Expected 'parts' array.");
        }

        std::lock_guard<std::mutex> lock(state.mu);
        std::vector<CutPart> next_parts;
        std::unordered_set<std::string> seen_ids;
        for (const auto& pv : body.get("parts").as_array()) {
            double w = pv.get("width_mm").as_double(0.0);
            double h = pv.get("height_mm").as_double(0.0);
            int q = std::max(1, std::min(500, pv.get("quantity").as_int(1)));
            std::string mat_id = pv.get("material_id").as_string("birch18");
            if (w < 5.0 || h < 5.0) continue;
            if (state.materials.find(mat_id) == state.materials.end()) continue;
            std::string id = pv.get("id").as_string("");
            while (id.empty() || seen_ids.count(id)) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "P-%03d", state.next_part_seq++);
                id = buf;
            }
            seen_ids.insert(id);
            next_parts.push_back(CutPart{
                id,
                pv.get("label").as_string("Part " + id),
                mat_id,
                w,
                h,
                q,
                pv.get("grain_locked").as_bool(false)
            });
        }
        state.parts = std::move(next_parts);
        recompute_report(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/parts/parse") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        std::string text = body.get("text").as_string("");
        std::string mat_id = body.get("material_id").as_string("birch18");
        bool replace = body.get("replace").as_bool(false);

        std::lock_guard<std::mutex> lock(state.mu);
        if (state.materials.find(mat_id) == state.materials.end()) {
            return error_response(400, "Unknown material_id: " + mat_id);
        }
        bool default_grain = state.materials.at(mat_id).default_grain_locked;
        auto parsed = parse_cutlist_text(text, mat_id, default_grain, state.next_part_seq);
        if (parsed.empty()) {
            return error_response(400, "No valid parts found. Try formats like: 4x 600x400 Side Panel or Shelf, 800, 320, 3");
        }
        state.next_part_seq += static_cast<int>(parsed.size());
        if (replace) {
            state.parts = parsed;
        } else {
            for (const auto& p : parsed) state.parts.push_back(p);
        }
        recompute_report(state);
        JsonValue out = serialize_state(state);
        out["parsed_count"] = static_cast<int>(parsed.size());
        return json_response(out);
    }

    if (req.method == "POST" && req.path == "/api/optimize") {
        JsonValue body;
        std::string err;
        if (!req.body.empty()) {
            if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        }

        std::lock_guard<std::mutex> lock(state.mu);
        if (body.has("config") && body.get("config").is_object()) {
            const auto& c = body.get("config");
            if (c.has("mode")) state.config.mode = cut_mode_from_string(c.get("mode").as_string("GUILLOTINE"));
            if (c.has("kerf_mm")) state.config.kerf_mm = std::clamp(c.get("kerf_mm").as_double(3.2), 0.0, 20.0);
            if (c.has("min_remnant_w_mm")) state.config.min_remnant_w_mm = std::clamp(c.get("min_remnant_w_mm").as_double(150.0), 40.0, 1000.0);
            if (c.has("min_remnant_h_mm")) state.config.min_remnant_h_mm = std::clamp(c.get("min_remnant_h_mm").as_double(150.0), 40.0, 1000.0);
            if (c.has("offcut_first")) state.config.offcut_first = c.get("offcut_first").as_bool(true);
            if (c.has("time_budget_ms")) state.config.time_budget_ms = std::clamp(c.get("time_budget_ms").as_int(50), 10, 500);
        }
        if (body.has("parts") && body.get("parts").is_array()) {
            std::vector<CutPart> next_parts;
            int seq = 1;
            for (const auto& pv : body.get("parts").as_array()) {
                double w = pv.get("width_mm").as_double(0.0);
                double h = pv.get("height_mm").as_double(0.0);
                int q = std::max(1, std::min(500, pv.get("quantity").as_int(1)));
                std::string mat_id = pv.get("material_id").as_string("birch18");
                if (w < 5.0 || h < 5.0 || state.materials.find(mat_id) == state.materials.end()) continue;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "P-%02d", seq++);
                next_parts.push_back(CutPart{
                    pv.get("id").as_string(buf),
                    pv.get("label").as_string("Part " + std::to_string(seq)),
                    mat_id, w, h, q, pv.get("grain_locked").as_bool(false)
                });
            }
            state.parts = std::move(next_parts);
        }

        recompute_report(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/commit-job") {
        std::lock_guard<std::mutex> lock(state.mu);
        if (state.job_committed) {
            return error_response(400, "This cut job was already committed. Edit parts or load a follow-up order to cut again.");
        }
        if (!state.has_report || state.last_report.cutzero_layouts.empty()) {
            return error_response(400, "No optimization report available to commit.");
        }

        const auto& rep = state.last_report;
        std::vector<HarvestedLabel> minted;

        // 1. Mark consumed remnants as CONSUMED
        for (const auto& layout : rep.cutzero_layouts) {
            if (layout.board_type == StockType::Remnant) {
                for (auto& b : state.inventory) {
                    if (b.id == layout.board_id) {
                        b.status = StockStatus::Consumed;
                    }
                }
            }
        }

        // 2. Harvest every reusable leftover as a tracked REM-xxx remnant and stamp exact ID back onto report
        for (auto& layout : state.last_report.cutzero_layouts) {
            for (auto& lo : layout.leftovers) {
                if (!lo.reusable) continue;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "REM-%03d", state.next_remnant_seq++);
                lo.harvested_remnant_id = buf;

                StockBoard nr;
                nr.id = buf;
                nr.type = StockType::Remnant;
                nr.material_id = layout.material_id;
                nr.width_mm = std::floor(lo.w + 1e-4);
                nr.height_mm = std::floor(lo.h + 1e-4);
                nr.age_days = 0;
                nr.location_tag = "QR Harvested";
                nr.status = StockStatus::Available;
                state.inventory.insert(state.inventory.begin(), nr);

                HarvestedLabel lbl;
                lbl.remnant_id = nr.id;
                lbl.material_id = nr.material_id;
                lbl.material_name = layout.material_name;
                lbl.width_mm = nr.width_mm;
                lbl.height_mm = nr.height_mm;
                lbl.area_m2 = (nr.width_mm * nr.height_mm) / 1e6;
                lbl.location_tag = nr.location_tag;
                lbl.source_board_id = layout.board_id;
                minted.push_back(lbl);
            }
        }

        // 3. Update cumulative circularity stats
        state.cumulative_stats.jobs_committed += 1;
        state.cumulative_stats.sheets_saved += std::max(0, state.last_report.savings.fresh_sheets_saved);
        state.cumulative_stats.remnants_reused += state.last_report.cutzero_metrics.remnants_consumed;
        state.cumulative_stats.remnants_harvested += static_cast<int>(minted.size());
        state.cumulative_stats.waste_diverted_kg += std::max(0.0, state.last_report.savings.waste_reduced_kg);
        state.cumulative_stats.co2e_avoided_kg += std::max(0.0, state.last_report.savings.co2e_saved_kg);
        state.cumulative_stats.cost_saved_usd += std::max(0.0, state.last_report.savings.cost_saved_usd);

        state.last_harvested_labels = minted;
        state.job_committed = true;

        JsonValue out = serialize_state(state);
        out["committed_minted_count"] = static_cast<int>(minted.size());
        return json_response(out);
    }

    if (req.method == "POST" && req.path == "/api/followup-order") {
        std::lock_guard<std::mutex> lock(state.mu);
        std::vector<CutPart> next;
        int seq = state.next_part_seq;
        auto add_part = [&](const std::string& label, const std::string& mat, double w, double h, int q, bool grain) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "F-%02d", seq++);
            next.push_back(CutPart{buf, label, mat, w, h, q, grain});
        };

        if (state.active_scenario_id == "fablab") {
            add_part("Camera Mount", "acrylic6", 170, 120, 2, false);
            add_part("Relay Guard", "acrylic6", 150, 110, 3, false);
            add_part("Switch Plate", "acrylic6", 130, 95, 2, false);
        } else if (state.active_scenario_id == "sheetmetal") {
            add_part("Sensor Flange", "alu2", 240, 180, 2, false);
            add_part("Bracket Gusset", "alu2", 190, 150, 2, false);
            add_part("Inspection Cover", "steel15", 280, 190, 2, false);
        } else {
            add_part("Drawer Divider", "birch18", 290, 160, 2, true);
            add_part("Spice Shelf", "birch18", 260, 170, 2, true);
            add_part("Cabinet Cleat", "mdf18", 280, 155, 2, false);
        }
        state.next_part_seq = seq;
        state.parts = std::move(next);
        recompute_report(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/vision/measure") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);

        auto read_quad = [&](const std::string& key, std::array<Point2D, 4>& quad) -> bool {
            if (!body.has(key) || !body.get(key).is_array()) return false;
            const auto& arr = body.get(key).as_array();
            if (arr.size() != 4) return false;
            for (int i = 0; i < 4; ++i) {
                quad[i].x = arr[i].get("x").as_double(0.0);
                quad[i].y = arr[i].get("y").as_double(0.0);
            }
            return true;
        };

        std::array<Point2D, 4> ref_px{};
        std::array<Point2D, 4> target_px{};
        if (!read_quad("ref_px", ref_px) || !read_quad("target_px", target_px)) {
            return error_response(400, "Expected 'ref_px' and 'target_px' arrays with 4 {x,y} corners each.");
        }
        double ref_w = body.get("ref_w_mm").as_double(210.0);
        double ref_h = body.get("ref_h_mm").as_double(297.0);

        VisionMeasurementResult res = measure_offcut_homography(ref_px, ref_w, ref_h, target_px);
        JsonValue o = JsonValue::make_object();
        o["ok"] = res.ok;
        o["error"] = res.error;
        o["width_mm"] = res.width_mm;
        o["height_mm"] = res.height_mm;
        o["usable_w_mm"] = res.usable_w_mm;
        o["usable_h_mm"] = res.usable_h_mm;
        o["top_edge_mm"] = res.top_edge_mm;
        o["bottom_edge_mm"] = res.bottom_edge_mm;
        o["left_edge_mm"] = res.left_edge_mm;
        o["right_edge_mm"] = res.right_edge_mm;
        o["avg_angle_error_deg"] = res.avg_angle_error_deg;
        o["confidence_pct"] = res.confidence_pct;
        o["area_m2"] = res.area_m2;
        JsonValue rc = JsonValue::make_array();
        for (const auto& pt : res.rectified_corners_mm) {
            JsonValue po = JsonValue::make_object();
            po["x"] = pt.x;
            po["y"] = pt.y;
            rc.push_back(std::move(po));
        }
        o["rectified_corners_mm"] = std::move(rc);
        return json_response(o, res.ok ? 200 : 400, res.ok ? "OK" : "Bad Request");
    }

    if (req.method == "POST" && req.path == "/api/exchange/publish") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        std::string board_id = body.get("board_id").as_string("");
        double price = std::max(0.0, body.get("price_usd").as_double(0.0));

        std::lock_guard<std::mutex> lock(state.mu);
        bool found = false;
        for (auto& b : state.inventory) {
            if (b.id == board_id && b.status == StockStatus::Available) {
                b.status = StockStatus::ListedOnExchange;
                ExchangeListing l;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "EX-%03d", state.next_exchange_seq++);
                l.id = buf;
                l.board_id = b.id;
                l.workshop_name = "My Workshop (CutZero)";
                l.district = "Central Hub";
                l.distance_km = 0.2;
                l.material_id = b.material_id;
                auto it = state.materials.find(b.material_id);
                if (it != state.materials.end()) {
                    double area_m2 = (b.width_mm * b.height_mm) / 1e6;
                    l.material_name = it->second.name;
                    l.estimated_weight_kg = it->second.area_to_kg(area_m2);
                    l.co2e_saved_kg = it->second.area_to_co2e_kg(area_m2);
                } else {
                    l.material_name = b.material_id;
                }
                l.width_mm = b.width_mm;
                l.height_mm = b.height_mm;
                l.price_usd = price;
                l.suggested_use = "Surplus offcut listed directly from active workshop rack";
                l.claimed = false;
                state.exchange_listings.insert(state.exchange_listings.begin(), std::move(l));
                found = true;
                break;
            }
        }
        if (!found) return error_response(404, "Available remnant not found: " + board_id);
        recompute_report(state);
        return json_response(serialize_state(state));
    }

    if (req.method == "POST" && req.path == "/api/exchange/claim") {
        JsonValue body;
        std::string err;
        if (!JsonValue::parse(req.body, body, err)) return error_response(400, err);
        std::string id = body.get("id").as_string("");
        std::string claimer = body.get("claimed_by").as_string("Student Maker Club");

        std::lock_guard<std::mutex> lock(state.mu);
        bool found = false;
        for (auto& l : state.exchange_listings) {
            if (l.id == id && !l.claimed) {
                l.claimed = true;
                l.claimed_by = claimer;
                state.cumulative_stats.community_claims += 1;
                state.cumulative_stats.community_diverted_kg += l.estimated_weight_kg;
                state.cumulative_stats.community_co2e_kg += l.co2e_saved_kg;
                found = true;
                break;
            }
        }
        if (!found) return error_response(404, "Active exchange listing not found: " + id);
        return json_response(serialize_state(state));
    }

    return error_response(404, "Unknown API endpoint: " + req.path);
}

void handle_client(SocketHandle client, AppState& state, const std::string& web_dir) {
    HttpRequest req;
    if (!read_http_request(client, req)) {
        close_socket(client);
        return;
    }

    if (req.method == "OPTIONS") {
        HttpResponse r;
        r.status = 204;
        r.status_text = "No Content";
        r.content_type = "text/plain";
        send_http_response(client, r);
        close_socket(client);
        return;
    }

    if (req.method == "HEAD") {
        HttpResponse r;
        r.status = 200;
        r.status_text = "OK";
        r.content_type = "text/plain";
        send_http_response(client, r);
        close_socket(client);
        return;
    }

    if (req.path == "/health") {
        JsonValue h = JsonValue::make_object();
        h["status"] = "ok";
        send_http_response(client, json_response(h));
        close_socket(client);
        return;
    }

    HttpResponse resp;
    if (req.path.rfind("/api/", 0) == 0) {
        resp = handle_api_request(state, req);
    } else {
        resp = serve_static_file(web_dir, req.path);
    }

    send_http_response(client, resp);
    close_socket(client);
}

} // namespace

int run_http_server(const std::string& host, int port, const std::string& web_dir) {
#ifdef _WIN32
    WSADATA wsa_data;
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        std::cerr << "[CutZero] WSAStartup failed.\n";
        return 1;
    }
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif

    SocketHandle server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == kInvalidSocket) {
        std::cerr << "[CutZero] Failed to create socket.\n";
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    int opt = 1;
#ifdef _WIN32
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
#else
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<unsigned short>(port));
    if (host == "0.0.0.0" || host.empty()) {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) <= 0) {
            addr.sin_addr.s_addr = INADDR_ANY;
        }
    }

    if (bind(server_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::cerr << "[CutZero] Failed to bind " << host << ":" << port << ".\n";
        close_socket(server_fd);
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    if (listen(server_fd, 64) != 0) {
        std::cerr << "[CutZero] listen() failed.\n";
        close_socket(server_fd);
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    AppState state;
    init_state(state);

    std::cout << "================================================================\n"
              << "  CutZero C++20 Circular 2D Nesting & Offcut Lifecycle Engine\n"
              << "  Serving CAD Studio at: http://" << (host == "0.0.0.0" ? "127.0.0.1" : host)
              << ":" << port << "\n"
              << "  Web assets directory : " << web_dir << "\n"
              << "  Hardware threads     : " << state.last_report.threads_used << "\n"
              << "  Initial solve        : " << state.last_report.iterations_evaluated
              << " layouts in " << state.last_report.solve_time_ms << " ms\n"
              << "================================================================\n"
              << std::flush;

    while (true) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        SocketHandle client_fd = accept(server_fd, reinterpret_cast<sockaddr*>(&client_addr), &client_len);
        if (client_fd == kInvalidSocket) {
            continue;
        }
        std::thread(handle_client, client_fd, std::ref(state), web_dir).detach();
    }

    close_socket(server_fd);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}

} // namespace cutzero
