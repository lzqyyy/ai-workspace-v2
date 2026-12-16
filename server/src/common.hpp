#pragma once

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ws {

using Json = nlohmann::json;

inline std::string lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

struct Config {
    std::string database_url{"host=127.0.0.1 port=5432 dbname=workspace user=workspace password=workspace"};
    int db_pool_size{8};
    int db_acquire_timeout_ms{5000};
    int db_connect_timeout_seconds{5};
    int db_idle_validate_seconds{30};
    std::string http_host{"0.0.0.0"};
    int http_port{8080};
    std::string grpc_host{"0.0.0.0"};
    int grpc_port{50051};
    std::string grpc_worker_token;
    std::string frontend_dir{"frontend"};
    std::string migrations_dir{"db/migrations"};
    std::string app_origin{"http://localhost:8080,http://127.0.0.1:8080"};
    std::string trusted_login_proxy_addresses;
    std::string account_bootstrap_key;
    int session_ttl_seconds{604800};
    int review_reminder_age_seconds{300};
    bool cookie_secure{false};
    bool disable_demo_accounts{false};
    std::string model_provider_type;
    std::string model_provider_name;
    std::string model_provider_base_url;
    std::string model_provider_model;

    static Config load()
    {
        Config c;
        auto env = [](const char* name) -> std::optional<std::string> {
            const char* raw = std::getenv(name);
            if (raw == nullptr || *raw == '\0') return std::nullopt;
            return std::string(raw);
        };
        if (auto v = env("DATABASE_URL")) c.database_url = *v;
        if (auto v = env("DB_POOL_SIZE")) c.db_pool_size = std::stoi(*v);
        if (auto v = env("DB_ACQUIRE_TIMEOUT_MS")) c.db_acquire_timeout_ms = std::stoi(*v);
        if (auto v = env("DB_CONNECT_TIMEOUT_SECONDS")) c.db_connect_timeout_seconds = std::stoi(*v);
        if (auto v = env("DB_IDLE_VALIDATE_SECONDS")) c.db_idle_validate_seconds = std::stoi(*v);
        if (auto v = env("HTTP_HOST")) c.http_host = *v;
        if (auto v = env("HTTP_PORT")) c.http_port = std::stoi(*v);
        if (auto v = env("GRPC_HOST")) c.grpc_host = *v;
        if (auto v = env("GRPC_PORT")) c.grpc_port = std::stoi(*v);
        if (auto v = env("GRPC_WORKER_TOKEN")) c.grpc_worker_token = *v;
        if (c.grpc_worker_token.size() != 64 || !std::all_of(c.grpc_worker_token.begin(), c.grpc_worker_token.end(),
                [](unsigned char ch) { return std::isxdigit(ch) != 0; }))
            throw std::runtime_error("GRPC_WORKER_TOKEN must contain 64 hexadecimal characters");
        if (auto v = env("FRONTEND_DIR")) c.frontend_dir = *v;
        if (auto v = env("MIGRATIONS_DIR")) c.migrations_dir = *v;
        if (auto v = env("APP_ORIGIN")) c.app_origin = *v;
        if (auto v = env("TRUSTED_LOGIN_PROXIES")) c.trusted_login_proxy_addresses = *v;
        if (auto v = env("ACCOUNT_BOOTSTRAP_KEY")) {
            if (v->size() != 64 || v->find_first_not_of("0123456789abcdef") != std::string::npos)
                throw std::runtime_error("ACCOUNT_BOOTSTRAP_KEY must contain 64 lowercase hexadecimal characters");
            c.account_bootstrap_key = *v;
        }
        if (auto v = env("SESSION_TTL_SECONDS")) c.session_ttl_seconds = std::stoi(*v);
        if (auto v = env("REVIEW_REMINDER_AGE_SECONDS")) c.review_reminder_age_seconds = std::max(0, std::stoi(*v));
        if (auto v = env("COOKIE_SECURE")) {
            std::transform(v->begin(), v->end(), v->begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            c.cookie_secure = (*v == "1" || *v == "true" || *v == "yes");
        }
        if (auto v = env("DISABLE_DEMO_ACCOUNTS")) {
            auto flag = lower(*v);
            c.disable_demo_accounts = (flag == "1" || flag == "true" || flag == "yes");
        }
        if (auto v = env("MODEL_PROVIDER_TYPE")) c.model_provider_type = lower(*v);
        if (auto v = env("MODEL_PROVIDER_NAME")) c.model_provider_name = *v;
        if (auto v = env("MODEL_PROVIDER_BASE_URL")) c.model_provider_base_url = *v;
        if (auto v = env("MODEL_PROVIDER_MODEL")) c.model_provider_model = *v;
        return c;
    }
};

class ServiceError : public std::runtime_error {
public:
    ServiceError(int http_status, std::string code, std::string message, bool retryable = false)
        : std::runtime_error(message), http_status(http_status), code(std::move(code)), retryable(retryable) {}

    int http_status;
    std::string code;
    bool retryable;
};

inline std::string trim(std::string value)
{
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

inline std::size_t utf8_codepoint_length(std::string_view value)
{
    std::size_t count = 0;
    for (std::size_t i = 0; i < value.size();) {
        const auto lead = static_cast<unsigned char>(value[i]);
        std::size_t width = 0;
        std::uint32_t codepoint = 0;
        if (lead <= 0x7f) {
            width = 1;
            codepoint = lead;
        } else if ((lead & 0xe0) == 0xc0) {
            width = 2;
            codepoint = lead & 0x1f;
        } else if ((lead & 0xf0) == 0xe0) {
            width = 3;
            codepoint = lead & 0x0f;
        } else if ((lead & 0xf8) == 0xf0) {
            width = 4;
            codepoint = lead & 0x07;
        }
        if (width == 0 || i + width > value.size())
            throw ServiceError(400, "VALIDATION_FAILED", "invalid UTF-8");
        for (std::size_t j = 1; j < width; ++j) {
            const auto continuation = static_cast<unsigned char>(value[i + j]);
            if ((continuation & 0xc0) != 0x80)
                throw ServiceError(400, "VALIDATION_FAILED", "invalid UTF-8");
            codepoint = (codepoint << 6) | (continuation & 0x3f);
        }
        if ((width == 2 && codepoint < 0x80) ||
            (width == 3 && codepoint < 0x800) ||
            (width == 4 && codepoint < 0x10000) ||
            codepoint > 0x10ffff ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff))
            throw ServiceError(400, "VALIDATION_FAILED", "invalid UTF-8");
        i += width;
        ++count;
    }
    return count;
}

inline std::string json_string(const Json& body, const std::string& field, std::string fallback = {})
{
    auto value = body.find(field);
    if (value == body.end() || value->is_null()) return fallback;
    if (!value->is_string()) throw ServiceError(400, "VALIDATION_FAILED", field + " must be a string");
    return value->get<std::string>();
}

inline void require_allowed_fields(const Json& body, std::initializer_list<std::string_view> allowed)
{
    for (auto it = body.begin(); it != body.end(); ++it) {
        const std::string_view key = it.key();
        const bool known = std::any_of(allowed.begin(), allowed.end(), [&](std::string_view field) { return key == field; });
        if (!known) throw ServiceError(400, "VALIDATION_FAILED", "unknown field: " + std::string(key));
    }
}

inline std::string random_bytes_hex(std::size_t count)
{
    std::vector<unsigned char> bytes(count);
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        throw ServiceError(500, "INTERNAL", "secure random generation failed", true);
    }
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (unsigned char byte : bytes) out << std::setw(2) << static_cast<int>(byte);
    return out.str();
}

inline std::string uuid4()
{
    auto value = random_bytes_hex(16);
    value[12] = '4';
    const char variant[] = "89ab";
    value[16] = variant[std::stoi(value.substr(16, 1), nullptr, 16) & 0x3];
    return value.substr(0, 8) + "-" + value.substr(8, 4) + "-" + value.substr(12, 4) + "-" +
           value.substr(16, 4) + "-" + value.substr(20, 12);
}

inline std::string sha256_hex(std::string_view input)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw ServiceError(500, "INTERNAL", "hash context allocation failed", true);
    const bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
                    EVP_DigestUpdate(ctx, input.data(), input.size()) == 1 &&
                    EVP_DigestFinal_ex(ctx, digest, &length) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) throw ServiceError(500, "INTERNAL", "hash operation failed", true);
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < length; ++i) out << std::setw(2) << static_cast<int>(digest[i]);
    return out.str();
}

inline std::vector<std::string> split(std::string_view value, char delimiter)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= value.size()) {
        auto end = value.find(delimiter, start);
        if (end == std::string_view::npos) {
            parts.emplace_back(value.substr(start));
            break;
        }
        parts.emplace_back(value.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

inline std::string password_digest(const std::string& password, const std::string& salt_hex, int iterations)
{
    std::vector<unsigned char> salt_bytes;
    if (salt_hex.size() % 2 != 0) return {};
    for (std::size_t i = 0; i < salt_hex.size(); i += 2) {
        salt_bytes.push_back(static_cast<unsigned char>(std::stoi(salt_hex.substr(i, 2), nullptr, 16)));
    }
    unsigned char output[32];
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), salt_bytes.data(),
                          static_cast<int>(salt_bytes.size()), iterations, EVP_sha256(), sizeof(output), output) != 1) {
        return {};
    }
    std::ostringstream hex;
    hex << std::hex << std::setfill('0');
    for (unsigned char byte : output) hex << std::setw(2) << static_cast<int>(byte);
    return hex.str();
}

inline std::string hash_password(const std::string& password)
{
    constexpr int iterations = 120000;
    const auto salt = random_bytes_hex(16);
    const auto digest = password_digest(password, salt, iterations);
    if (digest.empty()) throw ServiceError(500, "INTERNAL", "password hashing failed", true);
    return "pbkdf2_sha256$" + std::to_string(iterations) + "$" + salt + "$" + digest;
}

inline bool verify_password(const std::string& password, const std::string& encoded)
{
    auto parts = split(encoded, '$');
    if (parts.size() != 4 || parts[0] != "pbkdf2_sha256") return false;
    const auto actual = password_digest(password, parts[2], std::stoi(parts[1]));
    if (actual.empty()) return false;
    return actual.size() == parts[3].size() && CRYPTO_memcmp(actual.data(), parts[3].data(), actual.size()) == 0;
}

inline std::string request_id_from(std::string value)
{
    value = trim(std::move(value));
    if (value.empty()) return "req-" + uuid4();
    if (value.size() > 100) return value.substr(0, 100);
    return value;
}

} // namespace ws
