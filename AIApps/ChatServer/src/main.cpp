#include <string>
#include <iostream>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <muduo/net/TcpServer.h>
#include <muduo/base/Logging.h>
#include <muduo/net/EventLoop.h>

#include"../include/ChatServer.h"
#include "../../../HttpServer/include/utils/RedisUtil.h"
#include "../../../HttpServer/include/utils/JsonUtil.h"

namespace {

std::string getEnvironment(const char* name, const std::string& fallback) {
    if (const char* value = std::getenv(name)) {
        if (*value != '\0') {
            return value;
        }
    }
    return fallback;
}

int getWorkerCount(const char* name, int fallback) {
    try {
        const int value = std::stoi(
            getEnvironment(name, std::to_string(fallback)));
        return value > 0 ? value : fallback;
    } catch (...) {
        return fallback;
    }
}

bool isWriteStatement(const std::string& sql) {
    const auto first = std::find_if_not(
        sql.begin(), sql.end(),
        [](unsigned char character) { return std::isspace(character); });
    std::string keyword;
    for (auto iterator = first;
        iterator != sql.end()
            && !std::isspace(static_cast<unsigned char>(*iterator));
        ++iterator) {
        keyword.push_back(static_cast<char>(
            std::toupper(static_cast<unsigned char>(*iterator))));
    }
    return keyword == "INSERT"
        || keyword == "UPDATE"
        || keyword == "DELETE"
        || keyword == "REPLACE";
}

json executeMysqlTask(const json& task) {
    if (task.value("task_type", "") != "database.write") {
        throw std::invalid_argument(
            "Unexpected task type for database worker");
    }

    const std::string sql =
        task.at("payload").at("sql").get<std::string>();
    if (!isWriteStatement(sql)) {
        throw std::invalid_argument(
            "Database worker accepts write statements only");
    }

    http::MysqlUtil mysqlUtil;
    const int affectedRows = mysqlUtil.executeUpdate(sql);
    json response;
    response["success"] = true;
    response["affected_rows"] = affectedRows;
    return response;
}

}  // namespace

// 初始化 Redis 缓存
bool initRedisCache() {
    std::string redisConfigPath = "../../../AIApps/ChatServer/resource/redis.json";
    
    std::ifstream file(redisConfigPath);
    if (!file.is_open()) {
        std::cerr << "[main] Failed to open Redis config file: " << redisConfigPath << std::endl;
        return false;
    }
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string configStr = buffer.str();
    file.close();
    
    try {
        json config = json::parse(configStr);
        
        if (!config.value("enabled", false)) {
            std::cout << "[main] Redis cache is disabled" << std::endl;
            return false;
        }
        
        std::string host = getEnvironment(
            "REDIS_HOST", config.value("host", "localhost"));
        int port = getWorkerCount(
            "REDIS_PORT", config.value("port", 6379));
        std::string password = getEnvironment(
            "REDIS_PASSWORD", config.value("password", ""));
        int db = std::stoi(getEnvironment(
            "REDIS_DB", std::to_string(config.value("db", 0))));
        int poolSize = getWorkerCount(
            "REDIS_POOL_SIZE", config.value("pool_size", 10));
        
        if (http::RedisUtil::getInstance().init(host, port, password, db, poolSize)) {
            std::cout << "[main] Redis cache initialized successfully" << std::endl;
            std::cout << "[main] Redis connection: " << host << ":" << port << std::endl;
            return true;
        } else {
            std::cerr << "[main] Failed to initialize Redis cache" << std::endl;
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[main] Redis config parse error: " << e.what() << std::endl;
        return false;
    }
}


int main(int argc, char* argv[]) {
	LOG_INFO << "pid = " << getpid();
	std::string serverName = "ChatServer";
	int port = 80;
    // 
    int opt;
    const char* str = "p:";
    while ((opt = getopt(argc, argv, str)) != -1)
    {
        switch (opt)
        {
        case 'p':
        {
            port = atoi(optarg);
            break;
        }
        default:
            break;
        }
    }
    muduo::Logger::setLogLevel(muduo::Logger::WARN);
    ChatServer server(port, serverName);
    server.setThreadNum(4);
    
    std::this_thread::sleep_for(std::chrono::seconds(2));
    
    // 初始化 Redis 缓存
    bool redisEnabled = initRedisCache();
    if (redisEnabled) {
        std::cout << "[main] Redis cache is enabled" << std::endl;
    } else {
        std::cout << "[main] Redis cache is disabled, running without cache" << std::endl;
    }
    
    server.initChatMessage();    


    const std::string rabbitmqHost =
        getEnvironment("RABBITMQ_HOST", "localhost");
    RabbitMQThreadPool databaseWorkers(
        rabbitmqHost,
        mq::kDatabaseTaskQueue,
        getWorkerCount("RABBITMQ_DB_WORKERS", 2),
        executeMysqlTask);
    RabbitMQThreadPool chatWorkers(
        rabbitmqHost,
        mq::kChatTaskQueue,
        getWorkerCount("RABBITMQ_CHAT_WORKERS", 2),
        [&server](const json& task) {
            return server.processChatTask(task);
        });
    RabbitMQThreadPool imageWorkers(
        rabbitmqHost,
        mq::kImageTaskQueue,
        getWorkerCount("RABBITMQ_IMAGE_WORKERS", 2),
        [&server](const json& task) {
            return server.processImageTask(task);
        });

    databaseWorkers.start();
    chatWorkers.start();
    imageWorkers.start();

    server.start();
}
