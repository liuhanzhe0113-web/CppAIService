#pragma once

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../../../../HttpServer/include/utils/JsonUtil.h"

class AIStrategy {
public:
    virtual ~AIStrategy() = default;

    virtual std::string getApiUrl() const = 0;
    virtual std::string getApiKey() const = 0;
    virtual std::string getModel() const = 0;

    virtual json buildRequest(
        const std::vector<std::pair<std::string, long long>>& messages) const = 0;
    virtual std::string parseResponse(const json& response) const = 0;

    bool isMCPModel = false;
};

namespace ai_config_detail {

// Credentials are supplied by the process environment. Never include their
// values in exception messages, because those messages may reach logs.
inline std::string requireSecret(const char* variableName) {
    const char* value = std::getenv(variableName);
    if (value == nullptr || value[0] == '\0') {
        throw std::runtime_error(
            std::string("Required environment variable is missing: ") + variableName);
    }

    const std::string secret(value);
    if (secret == "your-api-key" ||
        secret == "replace-with-your-api-key" ||
        secret.rfind("replace-with-your-", 0) == 0) {
        throw std::runtime_error(
            std::string("Environment variable still contains a placeholder: ") +
            variableName);
    }
    return secret;
}

}  // namespace ai_config_detail

class AliyunStrategy : public AIStrategy {
public:
    AliyunStrategy()
        : apiKey_(ai_config_detail::requireSecret("DASHSCOPE_API_KEY")) {
        isMCPModel = false;
    }

    std::string getApiUrl() const override;
    std::string getApiKey() const override;
    std::string getModel() const override;
    json buildRequest(
        const std::vector<std::pair<std::string, long long>>& messages) const override;
    std::string parseResponse(const json& response) const override;

private:
    std::string apiKey_;
};

class DouBaoStrategy : public AIStrategy {
public:
    DouBaoStrategy()
        : apiKey_(ai_config_detail::requireSecret("DOUBAO_API_KEY")) {
        isMCPModel = false;
    }

    std::string getApiUrl() const override;
    std::string getApiKey() const override;
    std::string getModel() const override;
    json buildRequest(
        const std::vector<std::pair<std::string, long long>>& messages) const override;
    std::string parseResponse(const json& response) const override;

private:
    std::string apiKey_;
};

class AliyunRAGStrategy : public AIStrategy {
public:
    AliyunRAGStrategy()
        : apiKey_(ai_config_detail::requireSecret("DASHSCOPE_API_KEY")) {
        isMCPModel = false;
    }

    std::string getApiUrl() const override;
    std::string getApiKey() const override;
    std::string getModel() const override;
    json buildRequest(
        const std::vector<std::pair<std::string, long long>>& messages) const override;
    std::string parseResponse(const json& response) const override;

private:
    std::string apiKey_;
};

class AliyunMcpStrategy : public AIStrategy {
public:
    AliyunMcpStrategy()
        : apiKey_(ai_config_detail::requireSecret("DASHSCOPE_API_KEY")) {
        isMCPModel = false;
    }

    std::string getApiUrl() const override;
    std::string getApiKey() const override;
    std::string getModel() const override;
    json buildRequest(
        const std::vector<std::pair<std::string, long long>>& messages) const override;
    std::string parseResponse(const json& response) const override;

private:
    std::string apiKey_;
};
