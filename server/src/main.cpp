#include "core.hpp"
#include "grpc_server.hpp"
#include "http_server.hpp"
#include <drogon/drogon.h>
#include <grpcpp/grpcpp.h>
#include <exception>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

int main(int argc, char* argv[])
{
    using namespace ws;
    const bool provision = argc == 2 && std::string_view(argv[1]) == "--provision-user";
    if (argc != 1 && !provision) {
        std::cerr << "usage: workspace_server [--provision-user]\n";
        return 2;
    }
    std::string stage = "config.load";
    std::thread grpc_thread;
    std::shared_ptr<grpc::Server> grpc_server;
    auto stop_grpc = [&]() {
        if (grpc_server) grpc_server->Shutdown();
        if (grpc_thread.joinable()) grpc_thread.join();
    };
    try {
        LOG_INFO << "startup stage=config.load";
        Config config = Config::load();
        if (provision) {
            stage = "account.provision";
            char line[4097];
            if (!std::cin.getline(line, sizeof line))
                throw ServiceError(400, "VALIDATION_FAILED", "expected one JSON object on stdin");
            const auto input = ws::Json::parse(line, nullptr, false);
            if (!input.is_object()) throw ServiceError(400, "VALIDATION_FAILED", "expected a JSON object on stdin");
            CoreService service(config);
            std::cout << service.provisionUser(input).dump() << '\n';
            return 0;
        }

        stage = "database.connect";
        LOG_INFO << "startup stage=database.connect pool_max=" << config.db_pool_size
                 << " acquire_timeout_ms=" << config.db_acquire_timeout_ms
                 << " connect_timeout_s=" << config.db_connect_timeout_seconds
                 << " idle_validate_s=" << config.db_idle_validate_seconds;
        Database database(config.database_url, config.db_pool_size, config.db_acquire_timeout_ms,
                           config.db_connect_timeout_seconds, config.db_idle_validate_seconds);
        (void)database.session();

        stage = "database.migrate";
        LOG_INFO << "startup stage=database.migrate directory=" << config.migrations_dir;
        database.applyMigrations(config.migrations_dir);

        CoreService service(config);
        stage = "startup.policy";
        LOG_INFO << "startup stage=startup.policy";
        const auto policy = service.applyStartupPolicy();
        if (config.disable_demo_accounts) {
            LOG_WARN << "demo accounts disabled seen=" << policy.value("demo_accounts_seen", 0)
                     << " newly_disabled=" << policy.value("demo_accounts_disabled", 0);
        }
        if (policy.value("model_provider_configured", false)) {
            LOG_INFO << "model provider configured type=" << policy.value("model_provider_type", "")
                     << " model=" << policy.value("model_provider_model", "");
            if (policy.value("model_provider_type", "") == "mock") {
                LOG_WARN << "model provider is mock; set MODEL_PROVIDER_TYPE=openai_compatible for real models";
            }
        }
        stage = "grpc.start";
        LOG_INFO << "startup stage=grpc.start";
        std::promise<std::shared_ptr<grpc::Server>> grpc_started;
        grpc_thread = std::thread([&]() {
            bool announced = false;
            try {
                runGrpcServer(service, config, [&](std::shared_ptr<grpc::Server> server) {
                    announced = true;
                    grpc_started.set_value(std::move(server));
                });
            } catch (const std::exception& e) {
                if (!announced) grpc_started.set_exception(std::current_exception());
                else LOG_ERROR << "gRPC server stopped with error: " << e.what();
            }
        });
        grpc_server = grpc_started.get_future().get();
        if (!grpc_server) throw std::runtime_error("gRPC server failed to bind");

        stage = "http.start";
        LOG_INFO << "startup stage=http.start";
        runHttpServer(service, config);

        stage = "shutdown";
        LOG_INFO << "startup stage=shutdown";
        stop_grpc();
    } catch (const std::exception& e) {
        LOG_ERROR << "fatal startup error stage=" << stage << " error=" << e.what();
        stop_grpc();
        return 1;
    } catch (...) {
        LOG_ERROR << "fatal startup error stage=" << stage << " error=unknown";
        stop_grpc();
        return 1;
    }
    return 0;
}
