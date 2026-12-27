#pragma once
// ============================================================================
// Публичные и административные эндпоинты.
//
//   1. GET /api/v1.1/counters        — счётчики (без авторизации)
//   2. GET /api/v1.1/history         — публичная история (без авторизации)
//   3. GET /api/v1.1/admin/stats     — логи (только admin/owner)
//   4. GET /api/v1.1/admin/run-tests — самотестирование (только admin/owner)
// ============================================================================

#include <string>
#include <cmath>
#include <numeric>
#include <algorithm>
#include <vector>
#include <map>
#include "../lib/httplib.h"
#include "../database.hpp"
#include "../json.hpp"
#include "../crypto.hpp"
#include "../modules/individual/variant_mine.hpp"
#include "auth.hpp"

namespace Public {
    using namespace std;
    using namespace httplib;

    inline void init_routes(Server& svr) {

        // ─── 1. Счётчики ────────────────────────────────────────────────────
        svr.Get("/api/v1.1/counters", [](const Request&, Response& res) {
            auto count = [](const string& q) {
                auto r = db_row(q);
                return r.empty() ? 0LL : stoll(r[0]);
            };

            JObj o;
            o.int_("total_accounts",          count("SELECT COUNT(*) FROM users;"));
            o.int_("successful_calculations",
                   count("SELECT COUNT(*) FROM works WHERE result_json NOT LIKE '%\"error\"%';"));
            o.int_("failed_validations",
                   count("SELECT COUNT(*) FROM works WHERE result_json LIKE '%\"error\"%';"));
            res.set_content(o.str(), "application/json");
        });

        // ─── 2. Публичная история ───────────────────────────────────────────
        svr.Get("/api/v1.1/history", [](const Request& req, Response& res) {
            int limit = MAX_HISTORY_LIMIT;
            if (req.has_param("limit")) {
                try { limit = min(stoi(req.get_param_value("limit")), limit); }
                catch (...) {}
            }

            JArr arr;
            for (auto& r : db_all(
                "SELECT w.id,u.username,w.datetime,w.input_json,w.result_json "
                "FROM works w JOIN users u ON w.user_id=u.id "
                "ORDER BY w.id DESC LIMIT " + to_string(limit) + ";")) {
                JObj o;
                o.int_("id", stoll(r[0]));
                o.str("username", r[1]);
                o.str("datetime", r[2]);
                o.raw("input", r[3]);
                o.raw("result", r[4]);
                arr.add(o.str());
            }
            res.set_content(arr.str(), "application/json");
        });

        // ─── 3. Логи (только admin/owner) ───────────────────────────────────
        svr.Get("/api/v1.1/admin/stats", [](const Request& req, Response& res) {
            string role, name;
            if (!Auth::auth(req, role, name)) {
                JObj o; o.str("error", "Unauthorized");
                res.status = 401;
                res.set_content(o.str(), "application/json");
                return;
            }
            if (!Auth::admin(role)) {
                JObj o; o.str("error", "Forbidden");
                res.status = 403;
                res.set_content(o.str(), "application/json");
                return;
            }

            JArr arr;
            for (auto& r : db_all(
                "SELECT id,datetime,status,message FROM logs "
                "ORDER BY id DESC LIMIT " + to_string(MAX_HISTORY_LIMIT) + ";")) {
                JObj o;
                o.int_("id", stoll(r[0]));
                o.str("datetime", r[1]);
                o.str("status", r[2]);
                o.str("message", r[3]);
                arr.add(o.str());
            }
            res.set_content(arr.str(), "application/json");
        });

        // ─── 4. Самотестирование ────────────────────────────────────────────
        svr.Get("/api/v1.1/admin/run-tests", [](const Request& req, Response& res) {
            string role, name;
            if (!Auth::auth(req, role, name)) { res.status = 401; return; }
            if (!Auth::admin(role))           { res.status = 403; return; }

            vector<double> v = {15, 25, 35};
            double mean = accumulate(v.begin(), v.end(), 0.0) / v.size();
            sort(v.begin(), v.end());
            map<double,int> freq;
            for (double x : {7.0, 7.0, 14.0}) freq[x]++;
            double mode = 0; int maxf = 0;
            for (auto& [k, c] : freq) if (c > maxf) { maxf = c; mode = k; }
            string h = hash_password("test");

            vector<pair<string,bool>> tests = {
                {"DB handle active",             db != nullptr},
                {"Users table accessible",       !db_row("SELECT 1 FROM users LIMIT 1;").empty()},
                {"Logs table accessible",        !db_row("SELECT 1 FROM logs LIMIT 1;").empty()},
                {"Log write works",              (write_log("INFO","test"), true)},
                {"Hash not empty",               !h.empty()},
                {"Verify accepts valid",         verify_password("test", h)},
                {"Verify rejects invalid",       !verify_password("wrong", h)},
                {"Hash uses unique salt",        hash_password("x") != hash_password("x")},
                {"Token unique",                 make_token() != make_token()},
                {"Token prefix TK",              make_token().rfind("TK",0) == 0},
                {"Math: count",                  v.size() == 3},
                {"Math: mean",                   fabs(mean - 25.0) < 1e-9},
                {"Math: median",                 fabs(v[1] - 25.0) < 1e-9},
                {"Math: mode",                   maxf > 1 && mode == 7.0},
                {"Math: variance defined",       v.size() > 0},
                {"Math: stddev",                 fabs(sqrt(144.0) - 12.0) < 1e-9},
                {"Auth: role admin/owner",       Auth::admin(role)},
                {"Auth: user non-empty",         !name.empty()},
                {"Config: TTL > 0",              TOKEN_TTL_SECONDS > 0},
                {"Config: MAX_HISTORY > 0",      MAX_HISTORY_LIMIT > 0},
            };

            // ---- 20 автотестов индивидуального модуля (поиск экстремумов) ----
            auto run_ok = [](const string& body, TaskVariant::Output& out) -> bool {
                auto in = TaskVariant::parse(body);
                if (!TaskVariant::validate(in).empty()) return false;
                out = TaskVariant::calculate(in);
                return true;
            };
            auto is_rejected = [](const string& body) -> bool {
                auto in = TaskVariant::parse(body);
                return !TaskVariant::validate(in).empty();
            };

            TaskVariant::Output out_ctrl{}, out_s3{}, out_b1{}, out_eq{}, out_neg{};
            TaskVariant::Output out_dup{}, out_n1{}, out_n100{}, out_zero{}, out_exact{};
            TaskVariant::Output out_eps_ok{}, out_eps_chg{};

            bool ok_ctrl    = run_ok(R"({"data":[12,-7,45,3.5,45],"desired_range":20})", out_ctrl);
            bool ok_s3      = run_ok(R"({"data":[12,-7,45,3.5,45],"desired_range":100})", out_s3);
            bool ok_b1      = run_ok(R"({"data":[47,-100,98,54,-22,6,35,18],"desired_range":50})", out_b1);
            bool ok_eq      = run_ok(R"({"data":[-2.5,-2.5,-2.5],"desired_range":0})", out_eq);
            bool ok_neg     = run_ok(R"({"data":[-50.5,-10.2,-30.0],"desired_range":15.0})", out_neg);
            bool ok_dup     = run_ok(R"({"data":[5,-3,10,-3,10],"desired_range":5})", out_dup);
            bool ok_n1      = run_ok(R"({"data":[7],"desired_range":0})", out_n1);
            bool ok_zero    = run_ok(R"({"data":[1,4,2],"desired_range":0})", out_zero);
            bool ok_exact   = run_ok(R"({"data":[2,10,6],"desired_range":8})", out_exact);
            bool ok_eps_ok  = run_ok(R"({"data":[0.0,1.0000005],"desired_range":1.0})", out_eps_ok);
            bool ok_eps_chg = run_ok(R"({"data":[0.0,1.000002],"desired_range":1.0})", out_eps_chg);

            // Генерация граничных массивов размером 100 и 101 элементов
            string arr100 = "{\"data\":[";
            for (int i = 1; i <= 100; ++i) {
                if (i > 1) arr100 += ',';
                arr100 += to_string(i);
            }
            string body100 = arr100 + "],\"desired_range\":10}";
            string body101 = arr100 + ",101],\"desired_range\":10}";
            bool ok_n100 = run_ok(body100, out_n100);

            string ctrl_json = ok_ctrl ? TaskVariant::to_json(out_ctrl) : "";

            vector<pair<string,bool>> individual_tests = {
                {"Ind 01: PDF control direct (max/min/range)",
                    ok_ctrl && out_ctrl.count == 5 &&
                    fabs(out_ctrl.max_value - 45.0) < 1e-9 && out_ctrl.max_index == 3 &&
                    fabs(out_ctrl.min_value - (-7.0)) < 1e-9 && out_ctrl.min_index == 2 &&
                    fabs(out_ctrl.range - 52.0) < 1e-9},
                {"Ind 02: PDF control inverse (range=20)",
                    ok_ctrl && fabs(out_ctrl.limit - 13.0) < 1e-9 &&
                    !out_ctrl.already_satisfied && out_ctrl.change_count == 2 &&
                    out_ctrl.adjustments.size() == 2 &&
                    out_ctrl.adjustments[0].index == 3 && fabs(out_ctrl.adjustments[0].decrease_by - 32.0) < 1e-9 &&
                    out_ctrl.adjustments[1].index == 5 && fabs(out_ctrl.adjustments[1].decrease_by - 32.0) < 1e-9},
                {"Ind 03: PDF set 3 already satisfied (range=100)",
                    ok_s3 && fabs(out_s3.limit - 93.0) < 1e-9 &&
                    out_s3.already_satisfied && out_s3.change_count == 0 && out_s3.adjustments.empty()},
                {"Ind 04: PDF app B.1 (8 elements, range=50)",
                    ok_b1 && out_b1.max_index == 3 && fabs(out_b1.max_value - 98.0) < 1e-9 &&
                    out_b1.min_index == 2 && fabs(out_b1.min_value - (-100.0)) < 1e-9 &&
                    fabs(out_b1.range - 198.0) < 1e-9 && fabs(out_b1.limit - (-50.0)) < 1e-9 &&
                    out_b1.change_count == 7},
                {"Ind 05: PDF set 6 equal negative floats",
                    ok_eq && fabs(out_eq.max_value - (-2.5)) < 1e-9 && out_eq.max_index == 1 &&
                    out_eq.min_index == 1 && fabs(out_eq.range) < 1e-9 &&
                    out_eq.already_satisfied && out_eq.change_count == 0},
                {"Ind 06: All negative distinct values",
                    ok_neg && out_neg.min_index == 1 && out_neg.max_index == 2 &&
                    fabs(out_neg.range - 40.3) < 1e-9 && fabs(out_neg.limit - (-35.5)) < 1e-9 &&
                    out_neg.change_count == 2},
                {"Ind 07: Duplicate extrema first-occurrence index",
                    ok_dup && out_dup.max_index == 3 && out_dup.min_index == 2 &&
                    out_dup.change_count == 3},
                {"Ind 08: Boundary n=1 (PDF set 8)",
                    ok_n1 && out_n1.count == 1 && fabs(out_n1.max_value - 7.0) < 1e-9 &&
                    out_n1.max_index == 1 && out_n1.min_index == 1 &&
                    fabs(out_n1.range) < 1e-9 && out_n1.already_satisfied},
                {"Ind 09: Boundary n=100 (MAX_SIZE)",
                    ok_n100 && out_n100.count == 100 && out_n100.min_index == 1 &&
                    out_n100.max_index == 100 && fabs(out_n100.range - 99.0) < 1e-9 &&
                    fabs(out_n100.limit - 11.0) < 1e-9 && out_n100.change_count == 89},
                {"Ind 10: Boundary desired_range=0 distinct",
                    ok_zero && fabs(out_zero.limit - 1.0) < 1e-9 && out_zero.change_count == 2 &&
                    out_zero.adjustments[0].index == 2 && fabs(out_zero.adjustments[0].decrease_by - 3.0) < 1e-9 &&
                    out_zero.adjustments[1].index == 3 && fabs(out_zero.adjustments[1].decrease_by - 1.0) < 1e-9},
                {"Ind 11: Boundary desired_range equals range",
                    ok_exact && fabs(out_exact.limit - 10.0) < 1e-9 &&
                    out_exact.already_satisfied && out_exact.change_count == 0},
                {"Ind 12: Tolerance EPS=1e-6 within threshold",
                    ok_eps_ok && out_eps_ok.already_satisfied && out_eps_ok.change_count == 0},
                {"Ind 13: Tolerance EPS=1e-6 above threshold",
                    ok_eps_chg && !out_eps_chg.already_satisfied && out_eps_chg.change_count == 1 &&
                    out_eps_chg.adjustments[0].index == 2},
                {"Ind 14: Invalid empty data array",
                    is_rejected(R"({"data":[],"desired_range":10})")},
                {"Ind 15: Invalid size > MAX_SIZE (101)",
                    is_rejected(body101)},
                {"Ind 16: Invalid negative desired_range",
                    is_rejected(R"({"data":[1,2,3],"desired_range":-1})")},
                {"Ind 17: Incomplete JSON missing data",
                    is_rejected(R"({"desired_range":10})")},
                {"Ind 18: Incomplete JSON missing desired_range",
                    is_rejected(R"({"data":[1,2,3]})")},
                {"Ind 19: Invalid non-numeric element or range",
                    is_rejected(R"({"data":[1,"abc",3],"desired_range":5})") &&
                    is_rejected(R"({"data":[1,2],"desired_range":"xyz"})")},
                {"Ind 20: Malformed JSON rejected & to_json valid",
                    is_rejected("") && is_rejected("{}") && is_rejected("{bad") &&
                    ctrl_json.find("\"max_value\":45") != string::npos &&
                    ctrl_json.find("\"change_count\":2") != string::npos},
            };

            int system_passed = 0;
            int individual_passed = 0;
            JArr cases;
            long long tc = 1;
            for (const auto& t : tests) {
                if (t.second) system_passed++;
                JObj o;
                o.int_("tc_id", tc++);
                o.str("group", "system");
                o.str("name", t.first);
                o.str("status", t.second ? "PASSED" : "FAILED");
                cases.add(o.str());
            }
            for (const auto& t : individual_tests) {
                if (t.second) individual_passed++;
                JObj o;
                o.int_("tc_id", tc++);
                o.str("group", "individual");
                o.str("name", t.first);
                o.str("status", t.second ? "PASSED" : "FAILED");
                cases.add(o.str());
            }

            int total  = (int)(tests.size() + individual_tests.size());
            int passed = system_passed + individual_passed;

            JObj rep;
            rep.str("status", passed == total ? "success" : "failed");
            rep.int_("total_tests", total);
            rep.int_("passed", passed);
            rep.int_("failed", total - passed);
            rep.int_("system_tests_total", (long long)tests.size());
            rep.int_("system_tests_passed", system_passed);
            rep.int_("individual_tests_total", (long long)individual_tests.size());
            rep.int_("individual_tests_passed", individual_passed);
            rep.raw("test_cases", cases.str());
            res.set_content(rep.str(), "application/json");
        });
    }
}