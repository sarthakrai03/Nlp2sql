// NL2SQL - natural language to SQL. Local web server (cpp-httplib) + SQLite.
#ifdef _WIN32
#define _WIN32_WINNT 0x0A00
#endif
#include <cstdlib>
#include <iostream>
#include "../third_party/httplib.h"
#include "engine.hpp"

int main(int argc, char** argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 8080;
    Engine engine;
    std::string err;
    if (!engine.init("data/seed.sql", err)) { std::cerr << "Startup failed: " << err << "\n"; return 1; }

    httplib::Server svr;
    svr.set_payload_max_length(30 * 1024 * 1024);
    svr.set_default_headers({{"Cache-Control", "no-store"}});
    if (!svr.set_mount_point("/", "./web")) { std::cerr << "Cannot find the web folder. Run from the project folder.\n"; return 1; }

    auto json = [](httplib::Response& res, const std::string& body) { res.set_content(body, "application/json; charset=utf-8"); };
    svr.Get("/api/schema", [&](const httplib::Request& req, httplib::Response& res) { json(res, engine.schemaJson(req.get_param_value("mode"))); });
    svr.Post("/api/query", [&](const httplib::Request& req, httplib::Response& res) { json(res, engine.query(req.get_param_value("text"), req.get_param_value("mode"))); });
    svr.Post("/api/sql", [&](const httplib::Request& req, httplib::Response& res) { json(res, engine.runSql(req.get_param_value("sql"), req.get_param_value("mode"))); });
    svr.Post("/api/load", [&](const httplib::Request& req, httplib::Response& res) { json(res, engine.loadData(req.get_param_value("data"))); });

    if (!svr.bind_to_port("127.0.0.1", port)) { std::cerr << "Port " << port << " is busy. Close the other program or run: nl2sql 8090\n"; return 1; }
    std::cout << "NL2SQL running at http://localhost:" << port << "  (Ctrl+C to stop)\n";
#ifdef _WIN32
    std::system(("start http://localhost:" + std::to_string(port)).c_str());
#endif
    svr.listen_after_bind();
    return 0;
}
