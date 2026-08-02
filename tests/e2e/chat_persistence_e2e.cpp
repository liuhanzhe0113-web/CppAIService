#include <curl/curl.h>
#include <hiredis/hiredis.h>
#include <mysql/mysql.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

struct Options {
    std::string phase;
    std::string baseUrl = "http://127.0.0.1:8117";
    std::string databaseHost = "127.0.0.1";
    unsigned int databasePort = 13306;
    std::string databaseUser = "chat_user";
    std::string databasePassword = "chat_pass";
    std::string databaseName = "ChatHttpServer";
    std::string redisHost = "127.0.0.1";
    int redisPort = 16379;
    std::filesystem::path statePath =
        "tests/e2e/results/chat_persistence_state.json";
    std::filesystem::path jsonOutput =
        "tests/e2e/results/chat_persistence_latest.json";
    std::filesystem::path markdownOutput =
        "tests/e2e/results/chat_persistence_latest.md";
};

struct HttpResponse {
    long status = 0;
    std::string body;
    double durationMs = 0.0;
};

struct DatabaseMessage {
    bool isUser = false;
    std::string content;
};

class CurlRuntime final {
public:
    CurlRuntime() {
        const CURLcode code = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (code != CURLE_OK) {
            throw std::runtime_error(
                std::string("curl_global_init failed: ")
                + curl_easy_strerror(code));
        }
    }

    ~CurlRuntime() {
        curl_global_cleanup();
    }
};

std::string normalizeBaseUrl(std::string value) {
    if (value.rfind("http://", 0) != 0
        && value.rfind("https://", 0) != 0) {
        throw std::invalid_argument(
            "--base-url must start with http:// or https://");
    }
    while (value.size() > 1 && value.back() == '/') {
        value.pop_back();
    }
    return value;
}

std::size_t appendBody(
    char* contents, std::size_t size, std::size_t count, void* userData) {
    const std::size_t bytes = size * count;
    static_cast<std::string*>(userData)->append(contents, bytes);
    return bytes;
}

class HttpClient final {
public:
    explicit HttpClient(std::string baseUrl)
        : baseUrl_(normalizeBaseUrl(std::move(baseUrl))),
          handle_(curl_easy_init()) {
        if (handle_ == nullptr) {
            throw std::runtime_error("curl_easy_init returned null");
        }
        jsonHeaders_ = curl_slist_append(
            jsonHeaders_, "Content-Type: application/json");
        jsonHeaders_ = curl_slist_append(
            jsonHeaders_, "Accept: application/json");
        curl_easy_setopt(handle_, CURLOPT_COOKIEFILE, "");
        curl_easy_setopt(handle_, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle_, CURLOPT_TCP_KEEPALIVE, 1L);
        curl_easy_setopt(handle_, CURLOPT_USERAGENT,
            "CppAIService-chat-persistence-e2e/1.0");
        curl_easy_setopt(handle_, CURLOPT_HTTPHEADER, jsonHeaders_);
        curl_easy_setopt(handle_, CURLOPT_WRITEFUNCTION, appendBody);
    }

    ~HttpClient() {
        if (jsonHeaders_ != nullptr) {
            curl_slist_free_all(jsonHeaders_);
        }
        if (handle_ != nullptr) {
            curl_easy_cleanup(handle_);
        }
    }

    HttpResponse get(const std::string& path, long timeoutSeconds = 15) {
        return request("GET", path, "", timeoutSeconds);
    }

    HttpResponse post(
        const std::string& path,
        const Json& body,
        long timeoutSeconds = 30) {
        return request("POST", path, body.dump(), timeoutSeconds);
    }

    HttpResponse remove(
        const std::string& path,
        const Json& body,
        long timeoutSeconds = 30) {
        return request("DELETE", path, body.dump(), timeoutSeconds);
    }

private:
    HttpResponse request(
        const std::string& method,
        const std::string& path,
        const std::string& body,
        long timeoutSeconds) {
        HttpResponse response;
        char errorBuffer[CURL_ERROR_SIZE] = {};
        const std::string url = baseUrl_
            + (path.empty() || path.front() == '/' ? "" : "/") + path;

        curl_easy_setopt(handle_, CURLOPT_URL, url.c_str());
        curl_easy_setopt(handle_, CURLOPT_WRITEDATA, &response.body);
        curl_easy_setopt(handle_, CURLOPT_ERRORBUFFER, errorBuffer);
        curl_easy_setopt(handle_, CURLOPT_TIMEOUT, timeoutSeconds);
        curl_easy_setopt(handle_, CURLOPT_CONNECTTIMEOUT, 10L);
        curl_easy_setopt(handle_, CURLOPT_CUSTOMREQUEST, nullptr);
        curl_easy_setopt(handle_, CURLOPT_POSTFIELDS, nullptr);
        curl_easy_setopt(handle_, CURLOPT_POSTFIELDSIZE, 0L);

        if (method == "GET") {
            curl_easy_setopt(handle_, CURLOPT_HTTPGET, 1L);
        } else {
            curl_easy_setopt(handle_, CURLOPT_CUSTOMREQUEST, method.c_str());
            curl_easy_setopt(handle_, CURLOPT_POSTFIELDS, body.data());
            curl_easy_setopt(handle_, CURLOPT_POSTFIELDSIZE,
                static_cast<long>(body.size()));
        }

        const Clock::time_point started = Clock::now();
        const CURLcode code = curl_easy_perform(handle_);
        response.durationMs = std::chrono::duration<double, std::milli>(
            Clock::now() - started).count();
        curl_easy_getinfo(handle_, CURLINFO_RESPONSE_CODE, &response.status);

        if (code != CURLE_OK) {
            const std::string detail = errorBuffer[0] != '\0'
                ? errorBuffer
                : curl_easy_strerror(code);
            throw std::runtime_error(
                method + " " + path + " failed: " + detail);
        }
        return response;
    }

    std::string baseUrl_;
    CURL* handle_ = nullptr;
    curl_slist* jsonHeaders_ = nullptr;
};

class MySqlClient final {
public:
    explicit MySqlClient(const Options& options)
        : connection_(mysql_init(nullptr)) {
        if (connection_ == nullptr) {
            throw std::runtime_error("mysql_init returned null");
        }
        mysql_options(connection_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
        if (mysql_real_connect(
                connection_,
                options.databaseHost.c_str(),
                options.databaseUser.c_str(),
                options.databasePassword.c_str(),
                options.databaseName.c_str(),
                options.databasePort,
                nullptr,
                0) == nullptr) {
            const std::string message = mysql_error(connection_);
            mysql_close(connection_);
            connection_ = nullptr;
            throw std::runtime_error("MySQL connection failed: " + message);
        }
    }

    ~MySqlClient() {
        if (connection_ != nullptr) {
            mysql_close(connection_);
        }
    }

    long long scalar(const std::string& sql) {
        query(sql);
        std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)> result(
            mysql_store_result(connection_), mysql_free_result);
        if (!result) {
            throw std::runtime_error(
                "MySQL result failed: " + std::string(mysql_error(connection_)));
        }
        MYSQL_ROW row = mysql_fetch_row(result.get());
        if (row == nullptr || row[0] == nullptr) {
            throw std::runtime_error("MySQL scalar query returned no value");
        }
        return std::stoll(row[0]);
    }

    int findUserId(const std::string& username) {
        const std::string sql =
            "SELECT COALESCE(MAX(id), 0) FROM users WHERE username = '"
            + escape(username) + "'";
        return static_cast<int>(scalar(sql));
    }

    std::vector<DatabaseMessage> messages(
        int userId, const std::string& sessionId) {
        query(
            "SELECT is_user, content FROM chat_message WHERE id = "
            + std::to_string(userId)
            + " AND session_id = '" + escape(sessionId)
            + "' ORDER BY ts ASC, is_user DESC");
        std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)> result(
            mysql_store_result(connection_), mysql_free_result);
        if (!result) {
            throw std::runtime_error(
                "MySQL result failed: " + std::string(mysql_error(connection_)));
        }

        std::vector<DatabaseMessage> rows;
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(result.get())) != nullptr) {
            const unsigned long* lengths = mysql_fetch_lengths(result.get());
            rows.push_back(DatabaseMessage{
                row[0] != nullptr && std::string(row[0]) == "1",
                row[1] == nullptr
                    ? ""
                    : std::string(row[1], lengths[1]),
            });
        }
        return rows;
    }

    void cleanup(
        int userId,
        const std::string& username,
        const std::string& sessionId) {
        if (userId > 0) {
            execute(
                "DELETE FROM chat_message WHERE id = "
                + std::to_string(userId));
            execute(
                "DELETE FROM users WHERE id = " + std::to_string(userId)
                + " AND username = '" + escape(username) + "'");
        } else if (!username.empty()) {
            execute(
                "DELETE FROM chat_message WHERE username = '"
                + escape(username) + "'");
            execute(
                "DELETE FROM users WHERE username = '"
                + escape(username) + "'");
        }
        (void)sessionId;
    }

    long long messageCount(int userId, const std::string& sessionId) {
        return scalar(
            "SELECT COUNT(*) FROM chat_message WHERE id = "
            + std::to_string(userId)
            + " AND session_id = '" + escape(sessionId) + "'");
    }

private:
    void query(const std::string& sql) {
        if (mysql_query(connection_, sql.c_str()) != 0) {
            throw std::runtime_error(
                "MySQL query failed: " + std::string(mysql_error(connection_)));
        }
    }

    void execute(const std::string& sql) {
        query(sql);
    }

    std::string escape(const std::string& value) {
        std::string escaped(value.size() * 2 + 1, '\0');
        const unsigned long length = mysql_real_escape_string(
            connection_, escaped.data(), value.data(),
            static_cast<unsigned long>(value.size()));
        escaped.resize(length);
        return escaped;
    }

    MYSQL* connection_ = nullptr;
};

class RedisClient final {
public:
    explicit RedisClient(const Options& options) {
        timeval timeout{};
        timeout.tv_sec = 3;
        context_ = redisConnectWithTimeout(
            options.redisHost.c_str(), options.redisPort, timeout);
        if (context_ == nullptr) {
            throw std::runtime_error("Redis connection allocation failed");
        }
        if (context_->err != 0) {
            const std::string message = context_->errstr;
            redisFree(context_);
            context_ = nullptr;
            throw std::runtime_error("Redis connection failed: " + message);
        }
    }

    ~RedisClient() {
        if (context_ != nullptr) {
            redisFree(context_);
        }
    }

    void remove(const std::string& key) {
        if (key.empty()) {
            return;
        }
        std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(
            static_cast<redisReply*>(redisCommand(
                context_, "DEL %b", key.data(), key.size())),
            freeReplyObject);
        if (!reply) {
            throw std::runtime_error(
                "Redis DEL failed: " + std::string(context_->errstr));
        }
        if (reply->type == REDIS_REPLY_ERROR) {
            throw std::runtime_error(
                "Redis DEL failed: " + std::string(reply->str));
        }
    }

    void cleanup(const Json& state) {
        const std::string username = state.value("username", "");
        const std::string password = state.value("password", "");
        const std::string sessionId = state.value("session_id", "");
        const int userId = state.value("user_id", 0);
        remove("auth:" + username + ":" + password);
        if (userId > 0) {
            remove("user:" + std::to_string(userId));
        }
        if (!sessionId.empty()) {
            remove("chat:messages:" + sessionId);
            remove("chat:history:" + sessionId);
        }
    }

private:
    redisContext* context_ = nullptr;
};

std::string nextValue(int& index, int argc, char* argv[]) {
    if (index + 1 >= argc) {
        throw std::invalid_argument(
            std::string("missing value for ") + argv[index]);
    }
    return argv[++index];
}

void printHelp(const char* executable) {
    std::cout
        << "Usage: " << executable << " --phase prepare|verify|cleanup [options]\n"
        << "  --base-url URL          Application URL\n"
        << "  --db-host HOST          MySQL host\n"
        << "  --db-port PORT          MySQL port\n"
        << "  --db-user USER          MySQL user\n"
        << "  --db-password PASSWORD  MySQL password\n"
        << "  --db-name NAME          MySQL database\n"
        << "  --redis-host HOST       Redis host\n"
        << "  --redis-port PORT       Redis port\n"
        << "  --state PATH            Fixed cross-restart state path\n"
        << "  --json-output PATH      Fixed JSON report path\n"
        << "  --markdown-output PATH  Fixed Markdown report path\n";
}

Options parseOptions(int argc, char* argv[]) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "-h" || argument == "--help") {
            printHelp(argv[0]);
            std::exit(0);
        } else if (argument == "--phase") {
            options.phase = nextValue(index, argc, argv);
        } else if (argument == "--base-url") {
            options.baseUrl = nextValue(index, argc, argv);
        } else if (argument == "--db-host") {
            options.databaseHost = nextValue(index, argc, argv);
        } else if (argument == "--db-port") {
            options.databasePort = static_cast<unsigned int>(
                std::stoul(nextValue(index, argc, argv)));
        } else if (argument == "--db-user") {
            options.databaseUser = nextValue(index, argc, argv);
        } else if (argument == "--db-password") {
            options.databasePassword = nextValue(index, argc, argv);
        } else if (argument == "--db-name") {
            options.databaseName = nextValue(index, argc, argv);
        } else if (argument == "--redis-host") {
            options.redisHost = nextValue(index, argc, argv);
        } else if (argument == "--redis-port") {
            options.redisPort = std::stoi(nextValue(index, argc, argv));
        } else if (argument == "--state") {
            options.statePath = nextValue(index, argc, argv);
        } else if (argument == "--json-output") {
            options.jsonOutput = nextValue(index, argc, argv);
        } else if (argument == "--markdown-output") {
            options.markdownOutput = nextValue(index, argc, argv);
        } else {
            throw std::invalid_argument("unknown argument: " + argument);
        }
    }
    if (options.phase != "prepare"
        && options.phase != "verify"
        && options.phase != "cleanup") {
        throw std::invalid_argument(
            "--phase must be prepare, verify, or cleanup");
    }
    return options;
}

std::string utcTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    std::ostringstream output;
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return output.str();
}

void replaceFile(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination) {
    std::error_code error;
    std::filesystem::rename(temporary, destination, error);
    if (!error) {
        return;
    }
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
    if (error) {
        throw std::runtime_error(
            "cannot replace " + destination.string() + ": " + error.message());
    }
}

void writeJsonFile(const std::filesystem::path& path, const Json& value) {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("cannot open " + temporary.string());
        }
        output << value.dump(2) << '\n';
    }
    replaceFile(temporary, path);
}

Json readJsonFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open state file: " + path.string());
    }
    Json value;
    input >> value;
    return value;
}

std::string responseDetail(const HttpResponse& response) {
    std::string body = response.body;
    if (body.size() > 500) {
        body.resize(500);
        body += "...";
    }
    return "HTTP " + std::to_string(response.status) + ": " + body;
}

Json parseJsonResponse(const HttpResponse& response, long expectedStatus) {
    if (response.status != expectedStatus) {
        throw std::runtime_error(responseDetail(response));
    }
    try {
        return Json::parse(response.body);
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "invalid JSON response: " + std::string(error.what()));
    }
}

template <typename Function>
void runStep(
    Json& steps,
    const std::string& name,
    const std::string& label,
    Function&& function) {
    const Clock::time_point started = Clock::now();
    try {
        const std::string detail = function();
        const double durationMs = std::chrono::duration<double, std::milli>(
            Clock::now() - started).count();
        steps.push_back({
            {"name", name},
            {"label", label},
            {"passed", true},
            {"duration_ms", std::round(durationMs * 1000.0) / 1000.0},
            {"detail", detail},
        });
        std::cout << "[PASS] " << label << " - " << detail << std::endl;
    } catch (const std::exception& error) {
        const double durationMs = std::chrono::duration<double, std::milli>(
            Clock::now() - started).count();
        steps.push_back({
            {"name", name},
            {"label", label},
            {"passed", false},
            {"duration_ms", std::round(durationMs * 1000.0) / 1000.0},
            {"detail", error.what()},
        });
        std::cerr << "[FAIL] " << label << " - " << error.what() << std::endl;
        throw;
    }
}

bool containsMessage(
    const std::vector<DatabaseMessage>& messages,
    bool isUser,
    const std::string& content) {
    for (const DatabaseMessage& message : messages) {
        if (message.isUser == isUser && message.content == content) {
            return true;
        }
    }
    return false;
}

bool historyContains(
    const Json& history,
    bool isUser,
    const std::string& content) {
    if (!history.is_array()) {
        return false;
    }
    for (const Json& message : history) {
        if (message.value("is_user", !isUser) == isUser
            && message.value("content", "") == content) {
            return true;
        }
    }
    return false;
}

bool sessionsContain(const Json& sessions, const std::string& sessionId) {
    if (!sessions.is_array()) {
        return false;
    }
    for (const Json& session : sessions) {
        if (session.value("sessionId", "") == sessionId) {
            return true;
        }
    }
    return false;
}

std::vector<DatabaseMessage> waitForMessages(
    MySqlClient& database,
    int userId,
    const std::string& sessionId,
    std::chrono::seconds timeout) {
    const Clock::time_point deadline = Clock::now() + timeout;
    std::vector<DatabaseMessage> messages;
    do {
        messages = database.messages(userId, sessionId);
        if (messages.size() >= 2) {
            return messages;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    } while (Clock::now() < deadline);
    return messages;
}

void cleanupState(
    MySqlClient& database,
    RedisClient& redis,
    const Json& state) {
    database.cleanup(
        state.value("user_id", 0),
        state.value("username", ""),
        state.value("session_id", ""));
    redis.cleanup(state);
}

Json publicTestData(const Json& state) {
    return Json{
        {"username", state.value("username", "")},
        {"user_id", state.value("user_id", 0)},
        {"session_id", state.value("session_id", "")},
        {"question", state.value("question", "")},
        {"answer", state.value("answer", "")},
    };
}

void writeMarkdown(const Options& options, const Json& report) {
    if (options.markdownOutput.has_parent_path()) {
        std::filesystem::create_directories(
            options.markdownOutput.parent_path());
    }
    std::filesystem::path temporary = options.markdownOutput;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("cannot open " + temporary.string());
        }
        output
            << "# CppAIService 对话持久化 E2E 验收\n\n"
            << "- 状态：`" << report["status"].get<std::string>() << "`\n"
            << "- 生成时间（UTC）：`"
            << report["generated_at_utc"].get<std::string>() << "`\n"
            << "- 测试账号：`"
            << report["test_data"]["username"].get<std::string>() << "`\n"
            << "- 测试会话：`"
            << report["test_data"]["session_id"].get<std::string>() << "`\n\n"
            << "| 验收项 | 结果 | 耗时(ms) | 说明 |\n"
            << "|---|---|---:|---|\n";
        for (const Json& step : report["steps"]) {
            std::string detail = step.value("detail", "");
            for (char& character : detail) {
                if (character == '\n' || character == '\r' || character == '|') {
                    character = ' ';
                }
            }
            output
                << "| " << step.value("label", step.value("name", ""))
                << " | " << (step.value("passed", false) ? "PASS" : "FAIL")
                << " | " << step.value("duration_ms", 0.0)
                << " | " << detail << " |\n";
        }
        if (!report.value("error", "").empty()) {
            output << "\n错误：`" << report["error"].get<std::string>() << "`\n";
        }
    }
    replaceFile(temporary, options.markdownOutput);
}

void writeReport(
    const Options& options,
    const Json& state,
    const std::string& status,
    const std::string& error = "") {
    const Json report{
        {"schema_version", 1},
        {"generator", "CppAIService chat_persistence_e2e (C++17)"},
        {"status", status},
        {"generated_at_utc", utcTimestamp()},
        {"base_url", options.baseUrl},
        {"test_data", publicTestData(state)},
        {"steps", state.value("steps", Json::array())},
        {"error", error},
        {"cleanup_completed", state.value("cleanup_completed", false)},
    };
    writeJsonFile(options.jsonOutput, report);
    writeMarkdown(options, report);
}

int runPrepare(const Options& options) {
    MySqlClient database(options);
    RedisClient redis(options);

    if (std::filesystem::exists(options.statePath)) {
        const Json previous = readJsonFile(options.statePath);
        cleanupState(database, redis, previous);
        std::filesystem::remove(options.statePath);
    }

    const long long token = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const std::string marker = std::to_string(token);
    Json state{
        {"schema_version", 1},
        {"started_at_utc", utcTimestamp()},
        {"username", "e2e_" + marker},
        {"password", "E2ePass" + marker},
        {"user_id", 0},
        {"session_id", ""},
        {"question", "Reply briefly to persistence test " + marker},
        {"answer", ""},
        {"steps", Json::array()},
        {"cleanup_completed", false},
    };
    writeJsonFile(options.statePath, state);
    Json& steps = state["steps"];

    try {
        HttpClient http(options.baseUrl);
        runStep(steps, "application_reachable", "应用接口可访问", [&] {
            const HttpResponse response = http.get("/entry");
            if (response.status != 200 || response.body.empty()) {
                throw std::runtime_error(responseDetail(response));
            }
            return "GET /entry returned HTTP 200";
        });

        runStep(steps, "register", "注册成功", [&] {
            const Json response = parseJsonResponse(
                http.post("/register", {
                    {"username", state["username"]},
                    {"password", state["password"]},
                }),
                200);
            if (response.value("status", "") != "success"
                || response.value("userId", 0) <= 0) {
                throw std::runtime_error("register response did not contain a userId");
            }
            state["user_id"] = response["userId"];
            writeJsonFile(options.statePath, state);
            return "registered user_id=" + std::to_string(
                state["user_id"].get<int>());
        });

        runStep(steps, "user_written_to_mysql", "注册用户写入 MySQL", [&] {
            const int databaseUserId = database.findUserId(
                state["username"].get<std::string>());
            if (databaseUserId != state["user_id"].get<int>()) {
                throw std::runtime_error("database user id does not match register response");
            }
            return "users row verified";
        });

        runStep(steps, "login_before_restart", "登录成功", [&] {
            const Json response = parseJsonResponse(
                http.post("/login", {
                    {"username", state["username"]},
                    {"password", state["password"]},
                }),
                200);
            if (!response.value("success", false)
                || response.value("userId", 0) != state["user_id"].get<int>()) {
                throw std::runtime_error("login response is invalid");
            }
            return "authenticated session cookie established";
        });

        runStep(steps, "chat", "真实对话成功", [&] {
            const Json response = parseJsonResponse(
                http.post("/chat/send-new-session", {
                    {"question", state["question"]},
                    {"modelType", "1"},
                }, 150),
                200);
            const std::string answer = response.value("Information", "");
            const std::string sessionId = response.value("sessionId", "");
            if (!response.value("success", false)
                || answer.empty() || sessionId.empty()
                || answer.rfind("[Error]", 0) == 0) {
                throw std::runtime_error("chat response is incomplete");
            }
            state["answer"] = answer;
            state["session_id"] = sessionId;
            writeJsonFile(options.statePath, state);
            return "AI answer received, session_id=" + sessionId;
        });

        runStep(steps, "messages_written_to_mysql", "消息成功写入 MySQL", [&] {
            const std::vector<DatabaseMessage> messages = waitForMessages(
                database,
                state["user_id"].get<int>(),
                state["session_id"].get<std::string>(),
                std::chrono::seconds(30));
            if (messages.size() != 2
                || !containsMessage(messages, true, state["question"])
                || !containsMessage(messages, false, state["answer"])) {
                throw std::runtime_error(
                    "expected exactly one user and one assistant database row");
            }
            return "2 chat_message rows verified";
        });

        runStep(steps, "history_before_restart", "重启前历史可查询", [&] {
            const Json response = parseJsonResponse(
                http.post("/chat/history", {
                    {"sessionId", state["session_id"]},
                }),
                200);
            const Json history = response.value("history", Json::array());
            if (!response.value("success", false)
                || !historyContains(history, true, state["question"])
                || !historyContains(history, false, state["answer"])) {
                throw std::runtime_error("history did not contain both messages");
            }
            return "question and answer found in history";
        });

        runStep(steps, "sessions_before_restart", "重启前会话列表可查询", [&] {
            const Json response = parseJsonResponse(http.get("/chat/sessions"), 200);
            if (!response.value("success", false)
                || !sessionsContain(
                    response.value("sessions", Json::array()),
                    state["session_id"].get<std::string>())) {
                throw std::runtime_error("session list did not contain test session");
            }
            return "session found before restart";
        });

        state["steps"] = steps;
        writeJsonFile(options.statePath, state);
        writeReport(options, state, "restart_required");
        std::cout << "[READY] preparation passed; restart chat-app now" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        state["steps"] = steps;
        writeJsonFile(options.statePath, state);
        writeReport(options, state, "failed", error.what());
        return 1;
    }
}

int runVerify(const Options& options) {
    Json state = readJsonFile(options.statePath);
    Json& steps = state["steps"];
    try {
        MySqlClient database(options);
        RedisClient redis(options);
        HttpClient http(options.baseUrl);

        runStep(steps, "application_restarted", "应用重启后恢复服务", [&] {
            const HttpResponse response = http.get("/entry");
            if (response.status != 200) {
                throw std::runtime_error(responseDetail(response));
            }
            redis.remove(
                "auth:" + state["username"].get<std::string>() + ":"
                + state["password"].get<std::string>());
            return "HTTP 200; authentication cache cleared";
        });

        runStep(steps, "login_after_restart", "重启后重新登录成功", [&] {
            const Json response = parseJsonResponse(
                http.post("/login", {
                    {"username", state["username"]},
                    {"password", state["password"]},
                }),
                200);
            if (!response.value("success", false)
                || response.value("userId", 0) != state["user_id"].get<int>()) {
                throw std::runtime_error("re-login response is invalid");
            }
            return "new authenticated session established from MySQL credentials";
        });

        runStep(steps, "sessions_restored", "重启后会话列表恢复", [&] {
            const Json response = parseJsonResponse(http.get("/chat/sessions"), 200);
            if (!response.value("success", false)
                || !sessionsContain(
                    response.value("sessions", Json::array()),
                    state["session_id"].get<std::string>())) {
                throw std::runtime_error("restored session list is missing test session");
            }
            return "session restored from persisted chat_message rows";
        });

        runStep(steps, "history_restored", "重启后历史记录恢复", [&] {
            const Json response = parseJsonResponse(
                http.post("/chat/history", {
                    {"sessionId", state["session_id"]},
                }),
                200);
            const Json history = response.value("history", Json::array());
            if (!response.value("success", false)
                || !historyContains(history, true, state["question"])
                || !historyContains(history, false, state["answer"])) {
                throw std::runtime_error(
                    "restored history did not contain exact question and answer");
            }
            return "exact question and AI answer restored after restart";
        });

        runStep(steps, "database_persisted", "重启后数据库记录仍完整", [&] {
            const std::vector<DatabaseMessage> messages = database.messages(
                state["user_id"].get<int>(),
                state["session_id"].get<std::string>());
            if (messages.size() != 2
                || !containsMessage(messages, true, state["question"])
                || !containsMessage(messages, false, state["answer"])) {
                throw std::runtime_error("database messages changed after restart");
            }
            return "2 persisted rows remain exact";
        });

        runStep(steps, "cleanup", "测试数据清理", [&] {
            const Json deleteResponse = parseJsonResponse(
                http.remove("/chat/session", {
                    {"sessionId", state["session_id"]},
                }),
                200);
            if (!deleteResponse.value("success", false)) {
                throw std::runtime_error("session deletion endpoint failed");
            }

            const Clock::time_point deadline =
                Clock::now() + std::chrono::seconds(15);
            while (database.messageCount(
                    state["user_id"].get<int>(),
                    state["session_id"].get<std::string>()) != 0
                && Clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
            parseJsonResponse(http.post("/user/logout", {{"e2e", true}}), 200);
            cleanupState(database, redis, state);
            if (database.findUserId(state["username"].get<std::string>()) != 0
                || database.messageCount(
                    state["user_id"].get<int>(),
                    state["session_id"].get<std::string>()) != 0) {
                throw std::runtime_error("test rows remain after cleanup");
            }
            return "test user, messages, session and Redis keys removed";
        });

        state["cleanup_completed"] = true;
        state["steps"] = steps;
        writeReport(options, state, "passed");
        std::filesystem::remove(options.statePath);
        std::cout << "[PASS] full chat persistence E2E completed" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        state["steps"] = steps;
        writeJsonFile(options.statePath, state);
        writeReport(options, state, "failed", error.what());
        return 1;
    }
}

int runCleanup(const Options& options) {
    if (!std::filesystem::exists(options.statePath)) {
        std::cout << "No E2E state file; nothing to clean" << std::endl;
        return 0;
    }
    const Json state = readJsonFile(options.statePath);
    MySqlClient database(options);
    RedisClient redis(options);
    cleanupState(database, redis, state);
    std::filesystem::remove(options.statePath);
    std::cout << "E2E test data cleaned" << std::endl;
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        const Options options = parseOptions(argc, argv);
        const CurlRuntime curlRuntime;
        if (options.phase == "prepare") {
            return runPrepare(options);
        }
        if (options.phase == "verify") {
            return runVerify(options);
        }
        return runCleanup(options);
    } catch (const std::exception& error) {
        std::cerr << "E2E test failed: " << error.what() << std::endl;
        return 1;
    }
}
