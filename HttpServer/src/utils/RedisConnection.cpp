#include "../../include/utils/RedisConnection.h"
#include <iostream>
#include <thread>
#include <chrono>
#include <queue>

namespace http
{

// ==================== RedisConnection 实现 ====================

RedisConnection::RedisConnection(const std::string& host, int port, const std::string& password,
                                 int db, int timeout)
    : host_(host), port_(port), password_(password), db_(db), timeout_(timeout), context_(nullptr), connected_(false)
{
}

RedisConnection::~RedisConnection()
{
    disconnect();
}

bool RedisConnection::connect()
{
    if (connected_ && context_ != nullptr) {
        return true;
    }

    // 配置连接参数
    struct timeval tv;
    tv.tv_sec = timeout_;
    tv.tv_usec = 0;

    // 创建连接上下文
    context_ = redisConnectWithTimeout(host_.c_str(), port_, tv);

    if (context_ == nullptr || context_->err) {
        if (context_) {
            std::cerr << "Redis connection error: " << context_->errstr << std::endl;
            redisFree(context_);
            context_ = nullptr;
        } else {
            std::cerr << "Redis connection error: Can't allocate redis context" << std::endl;
        }
        connected_ = false;
        return false;
    }

    // 如果设置了密码，进行认证
    if (!password_.empty()) {
        redisReply* reply = (redisReply*)redisCommand(context_, "AUTH %s", password_.c_str());
        if (reply == nullptr || reply->type == REDIS_REPLY_ERROR) {
            std::cerr << "Redis auth error" << std::endl;
            if (reply) freeReplyObject(reply);
            redisFree(context_);
            context_ = nullptr;
            connected_ = false;
            return false;
        }
        if (reply) freeReplyObject(reply);
    }

    // 选择数据库
    if (db_ != 0) {
        redisReply* reply = (redisReply*)redisCommand(context_, "SELECT %d", db_);
        if (reply == nullptr || reply->type == REDIS_REPLY_ERROR) {
            std::cerr << "Redis select db error" << std::endl;
            if (reply) freeReplyObject(reply);
            redisFree(context_);
            context_ = nullptr;
            connected_ = false;
            return false;
        }
        if (reply) freeReplyObject(reply);
    }

    connected_ = true;
    std::cout << "[Redis] Connected to " << host_ << ":" << port_ << std::endl;
    return true;
}

void RedisConnection::disconnect()
{
    if (context_ != nullptr) {
        redisFree(context_);
        context_ = nullptr;
    }
    connected_ = false;
}

bool RedisConnection::isConnected() const
{
    return connected_ && context_ != nullptr && context_->err == 0;
}

// ==================== RedisConnectionPool 实现 ====================

RedisConnectionPool& RedisConnectionPool::getInstance()
{
    static RedisConnectionPool instance;
    return instance;
}

RedisConnectionPool::RedisConnectionPool()
    : port_(6379), poolSize_(10), timeout_(5), available_(false), closed_(false)
{
}

void RedisConnectionPool::init(const std::string& host, int port, const std::string& password,
                               int db, int poolSize, int timeout)
{
    std::lock_guard<std::mutex> lock(mutex_);
    
    host_ = host;
    port_ = port;
    password_ = password;
    db_ = db;
    poolSize_ = poolSize;
    timeout_ = timeout;
    
    // 创建连接池
    for (int i = 0; i < poolSize_; ++i) {
        auto conn = std::make_shared<RedisConnection>(host_, port_, password_, db_, timeout_);
        if (conn->connect()) {
            freeConnections_.push(conn);
        } else {
            std::cerr << "[Redis] Failed to create connection " << i << std::endl;
        }
    }
    
    available_ = true;
    closed_ = false;
    
    std::cout << "[Redis] Connection pool initialized with " << freeConnections_.size() 
              << " connections" << std::endl;
    
    // 启动健康检查线程
    healthCheckThread_ = std::thread(&RedisConnectionPool::healthCheckThread, this);
}

std::shared_ptr<RedisConnection> RedisConnectionPool::getConnection()
{
    std::unique_lock<std::mutex> lock(mutex_);
    
    // 等待直到有可用连接或池关闭
    cond_.wait(lock, [this] {
        return !freeConnections_.empty() || closed_;
    });
    
    if (closed_) {
        return nullptr;
    }
    
    auto conn = freeConnections_.front();
    freeConnections_.pop();
    
    // 检查连接是否有效
    if (!conn->isConnected()) {
        if (!conn->connect()) {
            // 连接失败，尝试创建一个新的
            conn = std::make_shared<RedisConnection>(host_, port_, password_, db_, timeout_);
            conn->connect();
        }
    }
    
    return conn;
}

void RedisConnectionPool::releaseConnection(RedisConnection* conn)
{
    if (conn == nullptr) {
        return;
    }
    
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (closed_) {
        return;
    }
    
    // 检查连接是否有效
    if (conn->isConnected()) {
        freeConnections_.push(std::shared_ptr<RedisConnection>(conn, [](RedisConnection*) {}));
    } else {
        // 连接无效，尝试重新连接
        auto newConn = std::make_shared<RedisConnection>(host_, port_, password_, db_, timeout_);
        if (newConn->connect()) {
            freeConnections_.push(newConn);
        }
    }
    
    cond_.notify_one();
}

void RedisConnectionPool::close()
{
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (closed_) {
        return;
    }
    
    closed_ = true;
    available_ = false;
    
    // 清空所有连接
    while (!freeConnections_.empty()) {
        freeConnections_.pop();
    }
    
    // 停止健康检查线程
    if (healthCheckThread_.joinable()) {
        healthCheckThread_.join();
    }
    
    std::cout << "[Redis] Connection pool closed" << std::endl;
}

bool RedisConnectionPool::isAvailable() const
{
    return available_ && !closed_;
}

size_t RedisConnectionPool::getFreeConnectionCount()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return freeConnections_.size();
}

void RedisConnectionPool::healthCheckThread()
{
    while (!closed_) {
        std::this_thread::sleep_for(std::chrono::seconds(30));  // 每30秒检查一次
        
        if (closed_) {
            break;
        }
        
        std::lock_guard<std::mutex> lock(mutex_);
        
        std::queue<std::shared_ptr<RedisConnection>> newQueue;
        
        while (!freeConnections_.empty()) {
            auto conn = freeConnections_.front();
            freeConnections_.pop();
            
            // 检查连接是否有效
            if (conn->isConnected()) {
                // 执行 ping 命令检查
                redisReply* reply = (redisReply*)redisCommand(conn->getContext(), "PING");
                if (reply != nullptr && reply->type == REDIS_REPLY_STATUS) {
                    freeReplyObject(reply);
                    newQueue.push(conn);
                } else {
                    if (reply) freeReplyObject(reply);
                    // 连接无效，尝试重新连接
                    if (conn->connect()) {
                        newQueue.push(conn);
                    }
                }
            } else {
                // 尝试重新连接
                if (conn->connect()) {
                    newQueue.push(conn);
                }
            }
        }
        
        freeConnections_ = std::move(newQueue);
        
        std::cout << "[Redis] Health check completed. Free connections: " 
                  << freeConnections_.size() << std::endl;
    }
}

} // namespace http
