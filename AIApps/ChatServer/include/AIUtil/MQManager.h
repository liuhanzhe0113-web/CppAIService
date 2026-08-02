#pragma once

#include <SimpleAmqpClient/SimpleAmqpClient.h>

#include "../../../../HttpServer/include/utils/JsonUtil.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace mq {
inline constexpr const char* kChatTaskQueue = "ai.chat.tasks";
inline constexpr const char* kImageTaskQueue = "ai.image.tasks";
inline constexpr const char* kDatabaseTaskQueue = "database.write.tasks";
}  // namespace mq

class MQException : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class MQTimeoutException : public MQException {
public:
    using MQException::MQException;
};

class MQManager {
public:
    static MQManager& instance() {
        static MQManager manager;
        return manager;
    }

    // Fire-and-forget task, used by database persistence.
    void publishTask(const std::string& queue,
        const std::string& taskType,
        const json& payload);

    // RabbitMQ RPC. The caller waits for a worker response without executing
    // the expensive task in the HTTP worker thread.
    json requestTask(const std::string& queue,
        const std::string& taskType,
        const json& payload,
        std::chrono::milliseconds timeout);

private:
    struct MQConn {
        AmqpClient::Channel::ptr_t channel;
        std::string replyQueue;
        std::string replyConsumerTag;
        std::mutex mutex;
    };

    MQManager();
    MQManager(const MQManager&) = delete;
    MQManager& operator=(const MQManager&) = delete;

    void ensureConnected(MQConn& connection, bool rpc);
    void resetConnection(MQConn& connection);
    json makeTask(const std::string& taskType, const json& payload);
    std::string nextTaskId();

    std::vector<std::shared_ptr<MQConn>> publishPool_;
    std::vector<std::shared_ptr<MQConn>> rpcPool_;
    std::atomic<size_t> publishCounter_{0};
    std::atomic<size_t> rpcCounter_{0};
    std::atomic<unsigned long long> taskCounter_{0};

    std::string host_;
    int port_{5672};
    std::string username_;
    std::string password_;
    std::string vhost_;
};

class RabbitMQThreadPool {
public:
    using HandlerFunc = std::function<json(const json&)>;

    RabbitMQThreadPool(const std::string& host,
        const std::string& queue,
        int threadCount,
        HandlerFunc handler);

    void start();
    void shutdown();

    ~RabbitMQThreadPool() {
        shutdown();
    }

private:
    void worker(int id);
    void publishReply(const AmqpClient::Channel::ptr_t& channel,
        const json& task,
        json response);

    std::vector<std::thread> workers_;
    std::atomic<bool> stop_{false};
    std::string queueName_;
    int threadCount_;
    std::string rabbitmqHost_;
    int rabbitmqPort_{5672};
    std::string rabbitmqUsername_;
    std::string rabbitmqPassword_;
    std::string rabbitmqVhost_;
    HandlerFunc handler_;
};
