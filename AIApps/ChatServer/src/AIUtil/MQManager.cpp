#include "../include/AIUtil/MQManager.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace {

std::string GetEnvironment(const char* name, const std::string& fallback) {
    if (const char* value = std::getenv(name)) {
        if (*value != '\0') {
            return value;
        }
    }
    return fallback;
}

int GetPositiveEnvironmentInt(const char* name, int fallback) {
    try {
        const int value = std::stoi(GetEnvironment(name, std::to_string(fallback)));
        return value > 0 ? value : fallback;
    } catch (...) {
        return fallback;
    }
}

AmqpClient::BasicMessage::ptr_t CreateJsonMessage(
    const std::string& body,
    bool persistent,
    const std::string& expiration = "")
{
    auto message = AmqpClient::BasicMessage::Create(body);
    message->ContentType("application/json");
    message->ContentEncoding("utf-8");
    message->DeliveryMode(persistent
        ? AmqpClient::BasicMessage::dm_persistent
        : AmqpClient::BasicMessage::dm_nonpersistent);
    if (!expiration.empty()) {
        message->Expiration(expiration);
    }
    return message;
}

}  // namespace

MQManager::MQManager()
    : host_(GetEnvironment("RABBITMQ_HOST", "localhost")),
      port_(GetPositiveEnvironmentInt("RABBITMQ_PORT", 5672)),
      username_(GetEnvironment("RABBITMQ_USER", "guest")),
      password_(GetEnvironment("RABBITMQ_PASSWORD", "guest")),
      vhost_(GetEnvironment("RABBITMQ_VHOST", "/"))
{
    const size_t poolSize = static_cast<size_t>(
        GetPositiveEnvironmentInt("RABBITMQ_CONNECTION_POOL_SIZE", 5));
    publishPool_.reserve(poolSize);
    rpcPool_.reserve(poolSize);
    for (size_t index = 0; index < poolSize; ++index) {
        publishPool_.push_back(std::make_shared<MQConn>());
        rpcPool_.push_back(std::make_shared<MQConn>());
    }
}

void MQManager::ensureConnected(MQConn& connection, bool rpc) {
    if (connection.channel) {
        return;
    }

    connection.channel = AmqpClient::Channel::Create(
        host_, port_, username_, password_, vhost_);

    if (rpc) {
        connection.replyQueue =
            connection.channel->DeclareQueue("", false, false, true, true);
        connection.replyConsumerTag = connection.channel->BasicConsume(
            connection.replyQueue, "", true, true, true);
    }
}

void MQManager::resetConnection(MQConn& connection) {
    connection.replyConsumerTag.clear();
    connection.replyQueue.clear();
    connection.channel.reset();
}

std::string MQManager::nextTaskId() {
    const auto now = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto sequence = taskCounter_.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream id;
    id << now << '-' << sequence << '-'
       << std::hash<std::thread::id>{}(std::this_thread::get_id());
    return id.str();
}

json MQManager::makeTask(const std::string& taskType, const json& payload) {
    json task;
    task["task_id"] = nextTaskId();
    task["task_type"] = taskType;
    task["created_at_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    task["payload"] = payload;
    return task;
}

void MQManager::publishTask(const std::string& queue,
    const std::string& taskType,
    const json& payload)
{
    auto& connection =
        publishPool_[publishCounter_.fetch_add(1) % publishPool_.size()];
    std::lock_guard<std::mutex> lock(connection->mutex);

    try {
        ensureConnected(*connection, false);
        connection->channel->DeclareQueue(queue, false, true, false, false);
        const json task = makeTask(taskType, payload);
        connection->channel->BasicPublish(
            "", queue, CreateJsonMessage(task.dump(), true));
    } catch (const std::exception& error) {
        resetConnection(*connection);
        throw MQException("RabbitMQ publish failed for queue '" + queue +
            "': " + error.what());
    }
}

json MQManager::requestTask(const std::string& queue,
    const std::string& taskType,
    const json& payload,
    std::chrono::milliseconds timeout)
{
    auto& connection = rpcPool_[rpcCounter_.fetch_add(1) % rpcPool_.size()];
    std::lock_guard<std::mutex> lock(connection->mutex);

    try {
        ensureConnected(*connection, true);
        connection->channel->DeclareQueue(queue, false, true, false, false);

        json task = makeTask(taskType, payload);
        task["reply_queue"] = connection->replyQueue;
        const std::string taskId = task.at("task_id").get<std::string>();
        connection->channel->BasicPublish(
            "", queue,
            CreateJsonMessage(task.dump(), true, std::to_string(timeout.count())));

        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            const int waitMilliseconds = static_cast<int>(
                std::max<long long>(1, remaining.count()));

            AmqpClient::Envelope::ptr_t envelope;
            const bool received = connection->channel->BasicConsumeMessage(
                connection->replyConsumerTag, envelope, waitMilliseconds);
            if (!received || !envelope) {
                break;
            }

            json response = json::parse(envelope->Message()->Body());
            if (response.value("task_id", "") == taskId) {
                return response;
            }
            // A late response for a timed-out task may still be in this
            // connection's private reply queue. Ignore it and keep waiting.
        }
    } catch (const MQTimeoutException&) {
        throw;
    } catch (const std::exception& error) {
        resetConnection(*connection);
        throw MQException("RabbitMQ RPC failed for queue '" + queue +
            "': " + error.what());
    }

    throw MQTimeoutException("RabbitMQ task timed out for queue '" + queue + "'");
}

RabbitMQThreadPool::RabbitMQThreadPool(
    const std::string& host,
    const std::string& queue,
    int threadCount,
    HandlerFunc handler)
    : queueName_(queue),
      threadCount_(threadCount),
      rabbitmqHost_(host.empty()
          ? GetEnvironment("RABBITMQ_HOST", "localhost")
          : host),
      rabbitmqPort_(GetPositiveEnvironmentInt("RABBITMQ_PORT", 5672)),
      rabbitmqUsername_(GetEnvironment("RABBITMQ_USER", "guest")),
      rabbitmqPassword_(GetEnvironment("RABBITMQ_PASSWORD", "guest")),
      rabbitmqVhost_(GetEnvironment("RABBITMQ_VHOST", "/")),
      handler_(std::move(handler))
{
}

void RabbitMQThreadPool::start() {
    if (!workers_.empty()) {
        return;
    }
    stop_ = false;
    for (int index = 0; index < threadCount_; ++index) {
        workers_.emplace_back(&RabbitMQThreadPool::worker, this, index);
    }
}

void RabbitMQThreadPool::shutdown() {
    stop_ = true;
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
}

void RabbitMQThreadPool::publishReply(
    const AmqpClient::Channel::ptr_t& channel,
    const json& task,
    json response)
{
    const std::string replyQueue = task.value("reply_queue", "");
    if (replyQueue.empty()) {
        return;
    }

    response["task_id"] = task.value("task_id", "");
    channel->BasicPublish(
        "", replyQueue, CreateJsonMessage(response.dump(), false));
}

void RabbitMQThreadPool::worker(int id) {
    while (!stop_) {
        try {
            auto channel = AmqpClient::Channel::Create(
                rabbitmqHost_,
                rabbitmqPort_,
                rabbitmqUsername_,
                rabbitmqPassword_,
                rabbitmqVhost_);
            channel->DeclareQueue(queueName_, false, true, false, false);
            const std::string consumerTag = channel->BasicConsume(
                queueName_, "", true, false, false, 1);

            std::cout << "[RabbitMQ] worker " << id << " consuming "
                      << queueName_ << std::endl;

            while (!stop_) {
                AmqpClient::Envelope::ptr_t envelope;
                const bool received = channel->BasicConsumeMessage(
                    consumerTag, envelope, 500);
                if (!received || !envelope) {
                    continue;
                }

                json task;
                try {
                    task = json::parse(envelope->Message()->Body());
                    json response = handler_(task);
                    if (!response.contains("success")) {
                        response["success"] = true;
                    }
                    publishReply(channel, task, std::move(response));
                    channel->BasicAck(envelope);
                } catch (const std::exception& error) {
                    std::cerr << "[RabbitMQ] task failed on " << queueName_
                              << ": " << error.what() << std::endl;
                    const bool hasReplyQueue = task.is_object()
                        && !task.value("reply_queue", "").empty();
                    if (hasReplyQueue) {
                        json response;
                        response["success"] = false;
                        response["error"] = error.what();
                        publishReply(channel, task, std::move(response));
                        channel->BasicAck(envelope);
                    } else {
                        // Do not endlessly requeue a poison database message.
                        channel->BasicReject(envelope, false);
                    }
                }
            }

            channel->BasicCancel(consumerTag);
        } catch (const std::exception& error) {
            if (!stop_) {
                std::cerr << "[RabbitMQ] worker " << id << " on "
                          << queueName_ << " disconnected: "
                          << error.what() << "; retrying" << std::endl;
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        }
    }
}
