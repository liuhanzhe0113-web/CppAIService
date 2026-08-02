#pragma once

#include <string>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <thread>
#include <iostream>
#include <hiredis/hiredis.h>

namespace http
{

/**
 * Redis 连接类
 * 封装单个 Redis 连接，提供连接管理和错误处理
 */
class RedisConnection {
public:
    // 构造函数
    RedisConnection(const std::string& host, int port, const std::string& password = "", 
                   int db = 0, int timeout = 5);
    
    // 析构函数
    ~RedisConnection();

    // 连接 Redis
    bool connect();

    // 断开连接
    void disconnect();

    // 检查是否已连接
    bool isConnected() const;

    // 执行 Redis 命令（模板方法，支持可变参数）
    template<typename... Args>
    redisReply* command(const char* format, Args&&... args) {
        if (!isConnected()) {
            if (!connect()) {
                return nullptr;
            }
        }
        
        redisReply* reply = (redisReply*)redisCommand(context_, format, std::forward<Args>(args)...);
        
        // 检查是否需要重新连接
        if (reply == nullptr && context_->err) {
            std::cerr << "Redis command error: " << context_->errstr << std::endl;
            // 尝试重连
            disconnect();
            if (connect()) {
                reply = (redisReply*)redisCommand(context_, format, std::forward<Args>(args)...);
            }
        }
        
        return reply;
    }

    // 获取原始上下文（供高级用户使用）
    redisContext* getContext() { return context_; }

private:
    std::string host_;
    int port_;
    std::string password_;
    int db_;
    int timeout_;  // 超时时间（秒）
    redisContext* context_;
    bool connected_;
};

/**
 * Redis 连接池
 * 管理多个 Redis 连接，提供连接复用功能
 */
class RedisConnectionPool {
public:
    // 获取单例实例
    static RedisConnectionPool& getInstance();

    // 初始化连接池
    void init(const std::string& host, int port, const std::string& password = "",
             int db = 0, int poolSize = 10, int timeout = 5);

    // 获取连接
    std::shared_ptr<RedisConnection> getConnection();

    // 释放连接
    void releaseConnection(RedisConnection* conn);

    // 关闭连接池
    void close();

    // 检查连接池是否可用
    bool isAvailable() const;

    // 获取连接池大小
    size_t getPoolSize() const { return poolSize_; }

    // 获取当前空闲连接数
    size_t getFreeConnectionCount();

private:
    // 私有构造函数（单例模式）
    RedisConnectionPool();
    
    // 禁止拷贝和赋值
    RedisConnectionPool(const RedisConnectionPool&) = delete;
    RedisConnectionPool& operator=(const RedisConnectionPool&) = delete;

    // 定期检查连接健康
    void healthCheckThread();

private:
    std::string host_;
    int port_;
    std::string password_;
    int db_;
    int poolSize_;
    int timeout_;

    std::queue<std::shared_ptr<RedisConnection>> freeConnections_;
    std::mutex mutex_;
    std::condition_variable cond_;
    bool available_;
    bool closed_;
    std::thread healthCheckThread_;
};

} // namespace http
