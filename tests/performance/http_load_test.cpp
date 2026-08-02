#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

struct Options {
    std::string baseUrl = "http://127.0.0.1:8117";
    std::string path = "/entry";
    std::vector<int> concurrency{1, 10, 25, 50};
    double durationSeconds = 10.0;
    double warmupSeconds = 2.0;
    double pauseSeconds = 1.0;
    double timeoutSeconds = 5.0;
    long expectedStatus = 200;
    std::filesystem::path jsonOutput =
        "tests/performance/results/http_load_latest.json";
    std::filesystem::path csvOutput =
        "tests/performance/results/http_load_requests_latest.csv";
    std::filesystem::path markdownOutput =
        "tests/performance/results/http_load_latest.md";
};

struct RequestRecord {
    std::string stage;
    int concurrency = 0;
    int workerId = 0;
    double startOffsetMs = 0.0;
    double latencyMs = 0.0;
    long statusCode = 0;
    std::size_t responseBytes = 0;
    bool success = false;
    std::string error;
};

struct StageResult {
    std::vector<RequestRecord> records;
    double elapsedSeconds = 0.0;
};

class CurlRuntime final {
public:
    CurlRuntime() {
        const CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (result != CURLE_OK) {
            throw std::runtime_error(
                std::string("curl_global_init failed: ")
                + curl_easy_strerror(result));
        }
    }

    ~CurlRuntime() {
        curl_global_cleanup();
    }

    CurlRuntime(const CurlRuntime&) = delete;
    CurlRuntime& operator=(const CurlRuntime&) = delete;
};

class StartGate final {
public:
    explicit StartGate(int expectedWorkers)
        : expectedWorkers_(expectedWorkers) {
    }

    Clock::time_point waitForStart() {
        std::unique_lock<std::mutex> lock(mutex_);
        ++readyWorkers_;
        condition_.notify_all();
        condition_.wait(lock, [this] { return released_; });
        return deadline_;
    }

    void waitUntilReady() {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] {
            return readyWorkers_ == expectedWorkers_;
        });
    }

    void release(Clock::time_point deadline) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            deadline_ = deadline;
            released_ = true;
        }
        condition_.notify_all();
    }

private:
    int expectedWorkers_ = 0;
    int readyWorkers_ = 0;
    bool released_ = false;
    Clock::time_point deadline_{};
    std::mutex mutex_;
    std::condition_variable condition_;
};

double roundTo(double value, int digits = 3) {
    const double multiplier = std::pow(10.0, digits);
    return std::round(value * multiplier) / multiplier;
}

std::vector<int> parseConcurrency(const std::string& value) {
    std::vector<int> levels;
    std::stringstream input(value);
    std::string item;
    while (std::getline(input, item, ',')) {
        if (item.empty()) {
            continue;
        }
        const int level = std::stoi(item);
        if (level < 1 || level > 1000) {
            throw std::invalid_argument(
                "concurrency must be between 1 and 1000");
        }
        levels.push_back(level);
    }
    if (levels.empty()) {
        throw std::invalid_argument("at least one concurrency level is required");
    }
    return levels;
}

std::string nextValue(int& index, int argc, char* argv[]) {
    if (index + 1 >= argc) {
        throw std::invalid_argument(
            std::string("missing value for ") + argv[index]);
    }
    return argv[++index];
}

void printHelp(const char* executable) {
    std::cout
        << "Usage: " << executable << " [options]\n\n"
        << "  --base-url URL         Default: http://127.0.0.1:8117\n"
        << "  --path PATH            Default: /entry\n"
        << "  --concurrency LEVELS   Default: 1,10,25,50\n"
        << "  --duration SECONDS     Seconds per measured stage (default: 10)\n"
        << "  --warmup SECONDS       Warm-up duration (default: 2)\n"
        << "  --pause SECONDS        Pause between stages (default: 1)\n"
        << "  --timeout SECONDS      Request timeout (default: 5)\n"
        << "  --expected-status CODE Default: 200\n"
        << "  --json-output PATH     Fixed JSON summary path\n"
        << "  --csv-output PATH      Fixed request-detail CSV path\n"
        << "  --markdown-output PATH Fixed Markdown summary path\n"
        << "  -h, --help             Show help\n";
}

Options parseOptions(int argc, char* argv[]) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "-h" || argument == "--help") {
            printHelp(argv[0]);
            std::exit(0);
        } else if (argument == "--base-url") {
            options.baseUrl = nextValue(index, argc, argv);
        } else if (argument == "--path") {
            options.path = nextValue(index, argc, argv);
        } else if (argument == "--concurrency") {
            options.concurrency = parseConcurrency(nextValue(index, argc, argv));
        } else if (argument == "--duration") {
            options.durationSeconds = std::stod(nextValue(index, argc, argv));
        } else if (argument == "--warmup") {
            options.warmupSeconds = std::stod(nextValue(index, argc, argv));
        } else if (argument == "--pause") {
            options.pauseSeconds = std::stod(nextValue(index, argc, argv));
        } else if (argument == "--timeout") {
            options.timeoutSeconds = std::stod(nextValue(index, argc, argv));
        } else if (argument == "--expected-status") {
            options.expectedStatus = std::stol(nextValue(index, argc, argv));
        } else if (argument == "--json-output") {
            options.jsonOutput = nextValue(index, argc, argv);
        } else if (argument == "--csv-output") {
            options.csvOutput = nextValue(index, argc, argv);
        } else if (argument == "--markdown-output") {
            options.markdownOutput = nextValue(index, argc, argv);
        } else {
            throw std::invalid_argument("unknown argument: " + argument);
        }
    }

    if (options.durationSeconds <= 0.0 || options.timeoutSeconds <= 0.0
        || options.warmupSeconds < 0.0 || options.pauseSeconds < 0.0) {
        throw std::invalid_argument(
            "duration and timeout must be positive; warmup and pause cannot be negative");
    }
    return options;
}

std::string targetUrl(const Options& options) {
    if (options.baseUrl.rfind("http://", 0) != 0
        && options.baseUrl.rfind("https://", 0) != 0) {
        throw std::invalid_argument(
            "--base-url must start with http:// or https://");
    }
    std::string url = options.baseUrl;
    while (url.size() > 1 && url.back() == '/') {
        url.pop_back();
    }
    if (options.path.empty() || options.path.front() != '/') {
        url += '/';
    }
    url += options.path;
    return url;
}

std::size_t countResponseBytes(
    char*, std::size_t size, std::size_t count, void* userData) {
    const std::size_t bytes = size * count;
    *static_cast<std::size_t*>(userData) += bytes;
    return bytes;
}

CURL* createHandle(
    const std::string& url,
    double timeoutSeconds,
    std::size_t* responseBytes,
    char* errorBuffer) {
    CURL* handle = curl_easy_init();
    if (handle == nullptr) {
        throw std::runtime_error("curl_easy_init returned null");
    }
    const long timeoutMs = static_cast<long>(timeoutSeconds * 1000.0);
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, timeoutMs);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, timeoutMs);
    curl_easy_setopt(handle, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(handle, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "CppAIService-Cpp-load-test/1.0");
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, countResponseBytes);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, responseBytes);
    curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, errorBuffer);
    return handle;
}

Json runPreflight(
    const std::string& url, double timeoutSeconds, long expectedStatus) {
    std::size_t responseBytes = 0;
    char errorBuffer[CURL_ERROR_SIZE] = {};
    CURL* handle = createHandle(url, timeoutSeconds, &responseBytes, errorBuffer);
    curl_easy_setopt(handle, CURLOPT_FORBID_REUSE, 1L);
    const CURLcode result = curl_easy_perform(handle);
    long statusCode = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &statusCode);
    curl_easy_cleanup(handle);

    if (result != CURLE_OK) {
        const std::string detail = errorBuffer[0] != '\0'
            ? errorBuffer
            : curl_easy_strerror(result);
        throw std::runtime_error("preflight failed: " + detail);
    }
    if (statusCode != expectedStatus) {
        throw std::runtime_error(
            "preflight returned HTTP " + std::to_string(statusCode)
            + ", expected " + std::to_string(expectedStatus));
    }
    return Json{
        {"status_code", statusCode},
        {"response_bytes", responseBytes},
    };
}

std::vector<RequestRecord> runWorker(
    int workerId,
    int concurrency,
    StartGate& gate,
    Clock::time_point runStarted,
    const std::string& url,
    double timeoutSeconds,
    long expectedStatus) {
    const Clock::time_point deadline = gate.waitForStart();
    std::vector<RequestRecord> records;
    std::size_t responseBytes = 0;
    char errorBuffer[CURL_ERROR_SIZE] = {};
    CURL* handle = createHandle(url, timeoutSeconds, &responseBytes, errorBuffer);
    const std::string stage = "c" + std::to_string(concurrency);

    while (Clock::now() < deadline) {
        responseBytes = 0;
        std::fill(std::begin(errorBuffer), std::end(errorBuffer), '\0');
        const Clock::time_point requestStarted = Clock::now();
        const CURLcode result = curl_easy_perform(handle);
        const Clock::time_point completed = Clock::now();
        long statusCode = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &statusCode);

        std::string error;
        if (result != CURLE_OK) {
            error = errorBuffer[0] != '\0'
                ? errorBuffer
                : curl_easy_strerror(result);
        } else if (statusCode != expectedStatus) {
            error = "unexpected_status";
        }
        records.push_back(RequestRecord{
            stage,
            concurrency,
            workerId,
            std::chrono::duration<double, std::milli>(
                requestStarted - runStarted).count(),
            std::chrono::duration<double, std::milli>(
                completed - requestStarted).count(),
            statusCode,
            responseBytes,
            result == CURLE_OK && statusCode == expectedStatus,
            std::move(error),
        });

        if (result != CURLE_OK) {
            curl_easy_cleanup(handle);
            handle = createHandle(url, timeoutSeconds, &responseBytes, errorBuffer);
        }
    }
    curl_easy_cleanup(handle);
    return records;
}

StageResult runStage(
    int concurrency,
    double durationSeconds,
    Clock::time_point runStarted,
    const std::string& url,
    double timeoutSeconds,
    long expectedStatus) {
    StartGate gate(concurrency);
    std::vector<std::vector<RequestRecord>> perWorker(
        static_cast<std::size_t>(concurrency));
    std::vector<std::exception_ptr> errors(
        static_cast<std::size_t>(concurrency));
    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(concurrency));

    for (int workerId = 0; workerId < concurrency; ++workerId) {
        threads.emplace_back([&, workerId] {
            try {
                perWorker[static_cast<std::size_t>(workerId)] = runWorker(
                    workerId,
                    concurrency,
                    gate,
                    runStarted,
                    url,
                    timeoutSeconds,
                    expectedStatus);
            } catch (...) {
                errors[static_cast<std::size_t>(workerId)] =
                    std::current_exception();
            }
        });
    }

    gate.waitUntilReady();
    const Clock::time_point stageStarted = Clock::now();
    gate.release(stageStarted + std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>(durationSeconds)));
    for (std::thread& thread : threads) {
        thread.join();
    }
    const double elapsedSeconds = std::chrono::duration<double>(
        Clock::now() - stageStarted).count();

    for (const std::exception_ptr& error : errors) {
        if (error) {
            std::rethrow_exception(error);
        }
    }

    std::size_t recordCount = 0;
    for (const auto& records : perWorker) {
        recordCount += records.size();
    }
    std::vector<RequestRecord> records;
    records.reserve(recordCount);
    for (auto& workerRecords : perWorker) {
        records.insert(
            records.end(),
            std::make_move_iterator(workerRecords.begin()),
            std::make_move_iterator(workerRecords.end()));
    }
    return StageResult{std::move(records), elapsedSeconds};
}

double sortedPercentile(const std::vector<double>& values, double percent) {
    if (values.size() == 1) {
        return values.front();
    }
    const double position =
        static_cast<double>(values.size() - 1) * percent / 100.0;
    const std::size_t lower = static_cast<std::size_t>(std::floor(position));
    const std::size_t upper = static_cast<std::size_t>(std::ceil(position));
    return values[lower]
        + (values[upper] - values[lower])
            * (position - static_cast<double>(lower));
}

Json numberOrNull(const std::vector<double>& values, double value) {
    return values.empty() ? Json(nullptr) : Json(roundTo(value));
}

Json summarizeStage(
    int concurrency, double requestedDuration, const StageResult& result) {
    std::vector<double> latencies;
    std::size_t successes = 0;
    std::size_t failures = 0;
    std::size_t successfulBytes = 0;
    std::map<std::string, std::size_t> statusCodes;
    std::map<std::string, std::size_t> errors;

    for (const RequestRecord& record : result.records) {
        ++statusCodes[record.statusCode == 0
            ? "no_response"
            : std::to_string(record.statusCode)];
        if (record.success) {
            ++successes;
            successfulBytes += record.responseBytes;
            latencies.push_back(record.latencyMs);
        } else {
            ++failures;
            ++errors[record.error.empty() ? "unknown_error" : record.error];
        }
    }
    std::sort(latencies.begin(), latencies.end());
    const double mean = latencies.empty()
        ? 0.0
        : std::accumulate(latencies.begin(), latencies.end(), 0.0)
            / static_cast<double>(latencies.size());
    const double errorRate = result.records.empty()
        ? 0.0
        : static_cast<double>(failures)
            / static_cast<double>(result.records.size()) * 100.0;

    return Json{
        {"concurrency", concurrency},
        {"requested_duration_seconds", requestedDuration},
        {"actual_duration_seconds", roundTo(result.elapsedSeconds)},
        {"requests", result.records.size()},
        {"successful_requests", successes},
        {"failed_requests", failures},
        {"error_rate_percent", roundTo(errorRate, 4)},
        {"requests_per_second", roundTo(
            static_cast<double>(result.records.size()) / result.elapsedSeconds)},
        {"successful_requests_per_second", roundTo(
            static_cast<double>(successes) / result.elapsedSeconds)},
        {"response_megabytes_per_second", roundTo(
            static_cast<double>(successfulBytes)
                / result.elapsedSeconds / 1'000'000.0)},
        {"latency_ms", {
            {"minimum", numberOrNull(latencies,
                latencies.empty() ? 0.0 : latencies.front())},
            {"mean", numberOrNull(latencies, mean)},
            {"p50", numberOrNull(latencies,
                latencies.empty() ? 0.0 : sortedPercentile(latencies, 50.0))},
            {"p90", numberOrNull(latencies,
                latencies.empty() ? 0.0 : sortedPercentile(latencies, 90.0))},
            {"p95", numberOrNull(latencies,
                latencies.empty() ? 0.0 : sortedPercentile(latencies, 95.0))},
            {"p99", numberOrNull(latencies,
                latencies.empty() ? 0.0 : sortedPercentile(latencies, 99.0))},
            {"maximum", numberOrNull(latencies,
                latencies.empty() ? 0.0 : latencies.back())},
        }},
        {"status_codes", statusCodes},
        {"errors", errors},
    };
}

std::string csvEscape(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) {
        return value;
    }
    std::string result = "\"";
    for (const char character : value) {
        result += character == '\"' ? "\"\"" : std::string(1, character);
    }
    return result + '\"';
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

template <typename Writer>
void writeResult(const std::filesystem::path& path, Writer writer) {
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
        writer(output);
        output.flush();
        if (!output) {
            throw std::runtime_error("cannot write " + temporary.string());
        }
    }
    replaceFile(temporary, path);
}

void writeCsv(
    const std::filesystem::path& path,
    const std::vector<RequestRecord>& records) {
    writeResult(path, [&](std::ostream& output) {
        output << "\xEF\xBB\xBF"
            << "stage,concurrency,worker_id,start_offset_ms,latency_ms,"
            << "status_code,response_bytes,success,error\n"
            << std::fixed << std::setprecision(3);
        for (const RequestRecord& record : records) {
            output
                << record.stage << ',' << record.concurrency << ','
                << record.workerId << ',' << record.startOffsetMs << ','
                << record.latencyMs << ',';
            if (record.statusCode != 0) {
                output << record.statusCode;
            }
            output << ',' << record.responseBytes << ','
                << (record.success ? "true" : "false") << ','
                << csvEscape(record.error) << '\n';
        }
    });
}

void writeJson(const std::filesystem::path& path, const Json& report) {
    writeResult(path, [&](std::ostream& output) {
        output << report.dump(2) << '\n';
    });
}

std::string jsonNumber(const Json& value) {
    return value.is_null() ? "N/A" : value.dump();
}

void writeMarkdown(
    const std::filesystem::path& path,
    const Json& report) {
    writeResult(path, [&](std::ostream& output) {
        output
            << "# CppAIService C++ HTTP 压测结果\n\n"
            << "- 压测程序：`http_load_test`（C++17 + libcurl）\n"
            << "- 生成时间（UTC）：`" << report["generated_at_utc"].get<std::string>() << "`\n"
            << "- 目标：`" << report["target"].get<std::string>() << "`\n"
            << "- 预期状态码：`" << report["configuration"]["expected_status"] << "`\n"
            << "- 压测主机：`" << report["client"]["hostname"].get<std::string>() << "`\n\n"
            << "| 并发 | 请求数 | RPS | 错误率 | 平均耗时(ms) | P50 | P95 | P99 | 最大耗时(ms) |\n"
            << "|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
        for (const Json& stage : report["stages"]) {
            const Json& latency = stage["latency_ms"];
            output
                << "| " << stage["concurrency"]
                << " | " << stage["requests"]
                << " | " << stage["requests_per_second"]
                << " | " << stage["error_rate_percent"] << "%"
                << " | " << jsonNumber(latency["mean"])
                << " | " << jsonNumber(latency["p50"])
                << " | " << jsonNumber(latency["p95"])
                << " | " << jsonNumber(latency["p99"])
                << " | " << jsonNumber(latency["maximum"])
                << " |\n";
        }
        output
            << "\n说明：压测使用 HTTP Keep-Alive；延迟包含压测程序到目标服务之间的网络耗时。\n"
            << "逐请求明细见 `http_load_requests_latest.csv`。\n";
    });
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

std::string hostName() {
    for (const char* variable : {"HOSTNAME", "COMPUTERNAME"}) {
        if (const char* value = std::getenv(variable)) {
            if (*value != '\0') {
                return value;
            }
        }
    }
    return "unknown";
}

std::string platformName() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "unknown";
#endif
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        const Options options = parseOptions(argc, argv);
        const std::string url = targetUrl(options);
        const CurlRuntime curlRuntime;

        std::cout << "Preflight: " << url << std::endl;
        const Json preflight = runPreflight(
            url, options.timeoutSeconds, options.expectedStatus);

        if (options.warmupSeconds > 0.0) {
            std::cout
                << "Warm-up: concurrency=" << options.concurrency.front()
                << ", duration=" << options.warmupSeconds << "s" << std::endl;
            runStage(
                options.concurrency.front(),
                options.warmupSeconds,
                Clock::now(),
                url,
                options.timeoutSeconds,
                options.expectedStatus);
        }

        const Clock::time_point runStarted = Clock::now();
        std::vector<RequestRecord> allRecords;
        Json stages = Json::array();
        std::size_t successfulRequests = 0;
        std::size_t failedRequests = 0;

        for (std::size_t index = 0; index < options.concurrency.size(); ++index) {
            if (index > 0 && options.pauseSeconds > 0.0) {
                std::this_thread::sleep_for(
                    std::chrono::duration<double>(options.pauseSeconds));
            }
            const int concurrency = options.concurrency[index];
            std::cout
                << "Stage: concurrency=" << concurrency
                << ", duration=" << options.durationSeconds << "s" << std::endl;
            StageResult result = runStage(
                concurrency,
                options.durationSeconds,
                runStarted,
                url,
                options.timeoutSeconds,
                options.expectedStatus);
            Json summary = summarizeStage(
                concurrency, options.durationSeconds, result);
            std::cout
                << "  requests=" << summary["requests"]
                << ", rps=" << summary["requests_per_second"]
                << ", errors=" << summary["failed_requests"]
                << ", p95=" << jsonNumber(summary["latency_ms"]["p95"])
                << "ms" << std::endl;
            successfulRequests += summary["successful_requests"].get<std::size_t>();
            failedRequests += summary["failed_requests"].get<std::size_t>();
            stages.push_back(std::move(summary));
            allRecords.insert(
                allRecords.end(),
                std::make_move_iterator(result.records.begin()),
                std::make_move_iterator(result.records.end()));
        }

        const Json report{
            {"schema_version", 1},
            {"generator", "CppAIService http_load_test (C++17 + libcurl)"},
            {"generated_at_utc", utcTimestamp()},
            {"target", url},
            {"client", {
                {"hostname", hostName()},
                {"platform", platformName()},
                {"language", "C++17"},
                {"libcurl_version", curl_version()},
            }},
            {"configuration", {
                {"method", "GET"},
                {"concurrency_levels", options.concurrency},
                {"duration_seconds_per_stage", options.durationSeconds},
                {"warmup_seconds", options.warmupSeconds},
                {"pause_seconds", options.pauseSeconds},
                {"timeout_seconds", options.timeoutSeconds},
                {"expected_status", options.expectedStatus},
                {"keep_alive", true},
            }},
            {"preflight", preflight},
            {"stages", stages},
            {"totals", {
                {"requests", allRecords.size()},
                {"successful_requests", successfulRequests},
                {"failed_requests", failedRequests},
            }},
        };

        writeCsv(options.csvOutput, allRecords);
        writeJson(options.jsonOutput, report);
        writeMarkdown(options.markdownOutput, report);
        std::cout
            << "JSON: " << std::filesystem::absolute(options.jsonOutput) << '\n'
            << "CSV: " << std::filesystem::absolute(options.csvOutput) << '\n'
            << "Markdown: " << std::filesystem::absolute(options.markdownOutput)
            << std::endl;
        return failedRequests == 0 ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << "Load test failed: " << error.what() << std::endl;
        return 1;
    }
}
