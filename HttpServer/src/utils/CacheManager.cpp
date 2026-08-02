#include "../../include/utils/CacheManager.h"
#include <iostream>
#include <sstream>
#include <chrono>

namespace http
{

// ==================== CacheManager 实现 ====================

CacheManager& CacheManager::getInstance()
{
    static CacheManager instance;
    return instance;
}

CacheManager::CacheManager() : redisPort_(6379), initialized_(false)
{
}

void CacheManager::init(const std::string& redisHost, int redisPort, 
                        const std::string& redisPassword, int redisDb, int poolSize)
{
    std::lock_guard<std::mutex> lock(mutex_);
    
    redisHost_ = redisHost;
    redisPort_ = redisPort;
    
    // 初始化连接池
    RedisConnectionPool::getInstance().init(redisHost, redisPort, redisPassword, 
                                           redisDb, poolSize, 5);
    
    initialized_ = true;
    std::cout << "[CacheManager] Initialized with Redis at " << redisHost << ":" << redisPort << std::endl;
}

void CacheManager::close()
{
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!initialized_) {
        return;
    }
    
    RedisConnectionPool::getInstance().close();
    initialized_ = false;
    
    std::cout << "[CacheManager] Closed" << std::endl;
}

std::shared_ptr<RedisConnection> CacheManager::getConnection()
{
    return RedisConnectionPool::getInstance().getConnection();
}

void CacheManager::releaseConnection(RedisConnection* conn)
{
    RedisConnectionPool::getInstance().releaseConnection(conn);
}

// ==================== 基础操作 ====================

bool CacheManager::set(const std::string& key, const std::string& value, int ttlSeconds)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = nullptr;
    if (ttlSeconds > 0) {
        reply = conn->command("SETEX %s %d %s", key.c_str(), ttlSeconds, value.c_str());
    } else {
        reply = conn->command("SET %s %s", key.c_str(), value.c_str());
    }
    
    bool success = (reply != nullptr && reply->type != REDIS_REPLY_ERROR);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

std::string CacheManager::get(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return "";
    
    redisReply* reply = conn->command("GET %s", key.c_str());
    
    std::string result;
    if (reply != nullptr && reply->type == REDIS_REPLY_STRING) {
        result = std::string(reply->str, reply->len);
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

bool CacheManager::del(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("DEL %s", key.c_str());
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER && reply->integer > 0);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

bool CacheManager::exists(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("EXISTS %s", key.c_str());
    
    bool exists = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER && reply->integer > 0);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return exists;
}

bool CacheManager::expire(const std::string& key, int ttlSeconds)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("EXPIRE %s %d", key.c_str(), ttlSeconds);
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER && reply->integer > 0);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

long long CacheManager::ttl(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return -2;
    
    redisReply* reply = conn->command("TTL %s", key.c_str());
    
    long long result = -2;
    if (reply != nullptr && reply->type == REDIS_REPLY_INTEGER) {
        result = reply->integer;
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

// ==================== 哈希操作 ====================

bool CacheManager::hset(const std::string& key, const std::string& field, const std::string& value)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("HSET %s %s %s", key.c_str(), field.c_str(), value.c_str());
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

std::string CacheManager::hget(const std::string& key, const std::string& field)
{
    auto conn = getConnection();
    if (!conn) return "";
    
    redisReply* reply = conn->command("HGET %s %s", key.c_str(), field.c_str());
    
    std::string result;
    if (reply != nullptr && reply->type == REDIS_REPLY_STRING) {
        result = std::string(reply->str, reply->len);
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

std::unordered_map<std::string, std::string> CacheManager::hgetall(const std::string& key)
{
    auto conn = getConnection();
    std::unordered_map<std::string, std::string> result;
    
    if (!conn) return result;
    
    redisReply* reply = conn->command("HGETALL %s", key.c_str());
    
    if (reply != nullptr && reply->type == REDIS_REPLY_ARRAY) {
        for (size_t i = 0; i < reply->elements; i += 2) {
            if (i + 1 < reply->elements) {
                std::string field(reply->element[i]->str, reply->element[i]->len);
                std::string value(reply->element[i + 1]->str, reply->element[i + 1]->len);
                result[field] = value;
            }
        }
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

bool CacheManager::hdel(const std::string& key, const std::string& field)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("HDEL %s %s", key.c_str(), field.c_str());
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER && reply->integer > 0);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

bool CacheManager::hexists(const std::string& key, const std::string& field)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("HEXISTS %s %s", key.c_str(), field.c_str());
    
    bool exists = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER && reply->integer > 0);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return exists;
}

// ==================== 列表操作 ====================

bool CacheManager::lpush(const std::string& key, const std::string& value)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("LPUSH %s %s", key.c_str(), value.c_str());
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

bool CacheManager::rpush(const std::string& key, const std::string& value)
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("RPUSH %s %s", key.c_str(), value.c_str());
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_INTEGER);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

long long CacheManager::llen(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return 0;
    
    redisReply* reply = conn->command("LLEN %s", key.c_str());
    
    long long len = 0;
    if (reply != nullptr && reply->type == REDIS_REPLY_INTEGER) {
        len = reply->integer;
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return len;
}

std::vector<std::string> CacheManager::lrange(const std::string& key, long long start, long long stop)
{
    auto conn = getConnection();
    std::vector<std::string> result;
    
    if (!conn) return result;
    
    redisReply* reply = conn->command("LRANGE %s %lld %lld", key.c_str(), start, stop);
    
    if (reply != nullptr && reply->type == REDIS_REPLY_ARRAY) {
        for (size_t i = 0; i < reply->elements; ++i) {
            if (reply->element[i]->type == REDIS_REPLY_STRING) {
                result.emplace_back(reply->element[i]->str, reply->element[i]->len);
            }
        }
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

// ==================== 高级缓存操作 ====================

std::string CacheManager::getOrSet(const std::string& key, 
                                   const std::function<std::string()>& factory,
                                   int ttlSeconds)
{
    // 先尝试从缓存获取
    std::string cached = get(key);
    if (!cached.empty()) {
        return cached;
    }
    
    // 缓存不存在，调用 factory 生成
    std::string value = factory();
    if (!value.empty()) {
        set(key, value, ttlSeconds);
    }
    
    return value;
}

std::vector<std::string> CacheManager::mget(const std::vector<std::string>& keys)
{
    std::vector<std::string> result;
    
    if (keys.empty()) {
        return result;
    }
    
    auto conn = getConnection();
    if (!conn) return result;
    
    // 构建 MGET 命令
    std::vector<const char*> argv;
    argv.reserve(keys.size() + 1);
    argv.push_back("MGET");
    for (const auto& key : keys) {
        argv.push_back(key.c_str());
    }
    
    redisReply* reply = nullptr;
    // 手动构建命令
    std::string cmd = "MGET";
    for (const auto& key : keys) {
        cmd += " " + key;
    }
    reply = conn->command(cmd.c_str());
    
    if (reply != nullptr && reply->type == REDIS_REPLY_ARRAY) {
        for (size_t i = 0; i < reply->elements; ++i) {
            if (reply->element[i]->type == REDIS_REPLY_STRING) {
                result.emplace_back(reply->element[i]->str, reply->element[i]->len);
            } else {
                result.emplace_back();  // 空字符串
            }
        }
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

bool CacheManager::mset(const std::unordered_map<std::string, std::string>& kvPairs, int ttlSeconds)
{
    if (kvPairs.empty()) {
        return true;
    }
    
    auto conn = getConnection();
    if (!conn) return false;
    
    // 构建 MSET 命令
    std::string cmd = "MSET";
    for (const auto& kv : kvPairs) {
        cmd += " " + kv.first + " " + kv.second;
    }
    
    redisReply* reply = conn->command(cmd.c_str());
    
    bool success = (reply != nullptr && reply->type != REDIS_REPLY_ERROR);
    
    // 如果设置了 TTL
    if (success && ttlSeconds > 0) {
        for (const auto& kv : kvPairs) {
            expire(kv.first, ttlSeconds);
        }
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

long long CacheManager::incr(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return 0;
    
    redisReply* reply = conn->command("INCR %s", key.c_str());
    
    long long result = 0;
    if (reply != nullptr && reply->type == REDIS_REPLY_INTEGER) {
        result = reply->integer;
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

long long CacheManager::decr(const std::string& key)
{
    auto conn = getConnection();
    if (!conn) return 0;
    
    redisReply* reply = conn->command("DECR %s", key.c_str());
    
    long long result = 0;
    if (reply != nullptr && reply->type == REDIS_REPLY_INTEGER) {
        result = reply->integer;
    }
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return result;
}

// ==================== 缓存模式 ====================

bool CacheManager::setSession(const std::string& sessionId, const std::string& data, int ttlSeconds)
{
    std::string key = "session:" + sessionId;
    return set(key, data, ttlSeconds);
}

std::string CacheManager::getSession(const std::string& sessionId)
{
    std::string key = "session:" + sessionId;
    return get(key);
}

bool CacheManager::delSession(const std::string& sessionId)
{
    std::string key = "session:" + sessionId;
    return del(key);
}

bool CacheManager::setUserCache(int userId, const std::string& data, int ttlSeconds)
{
    std::string key = "user:" + std::to_string(userId);
    return set(key, data, ttlSeconds);
}

std::string CacheManager::getUserCache(int userId)
{
    std::string key = "user:" + std::to_string(userId);
    return get(key);
}

bool CacheManager::delUserCache(int userId)
{
    std::string key = "user:" + std::to_string(userId);
    return del(key);
}

bool CacheManager::setChatHistory(const std::string& sessionId, const std::string& data, int ttlSeconds)
{
    std::string key = "chat:history:" + sessionId;
    return set(key, data, ttlSeconds);
}

std::string CacheManager::getChatHistory(const std::string& sessionId)
{
    std::string key = "chat:history:" + sessionId;
    return get(key);
}

bool CacheManager::delChatHistory(const std::string& sessionId)
{
    std::string key = "chat:history:" + sessionId;
    return del(key);
}

// ==================== 管理操作 ====================

bool CacheManager::flushAll()
{
    auto conn = getConnection();
    if (!conn) return false;
    
    redisReply* reply = conn->command("FLUSHALL");
    
    bool success = (reply != nullptr && reply->type == REDIS_REPLY_STATUS);
    
    if (reply) freeReplyObject(reply);
    releaseConnection(conn.get());
    
    return success;
}

std::unordered_map<std::string, std::string> CacheManager::getStats()
{
    std::unordered_map<std::string, std::string> stats;
    
    auto conn = getConnection();
    if (!conn) return stats;
    
    // 获取 Redis INFO
    redisReply* reply = conn->command("INFO");
    
    if (reply != nullptr && reply->type == REDIS_REPLY_STRING) {
        std::string info(reply->str, reply->len);
        std::istringstream stream(info);
        std::string line;
        
        while (std::getline(stream, line)) {
            if (!line.empty() && line[0] != '#') {
                size_t pos = line.find(':');
                if (pos != std::string::npos) {
                    std::string key = line.substr(0, pos);
                    std::string value = line.substr(pos + 1);
                    stats[key] = value;
                }
            }
        }
    }
    
    if (reply) freeReplyObject(reply);
    
    // 添加连接池统计
    stats["pool_size"] = std::to_string(RedisConnectionPool::getInstance().getPoolSize());
    stats["free_connections"] = std::to_string(RedisConnectionPool::getInstance().getFreeConnectionCount());
    
    releaseConnection(conn.get());
    
    return stats;
}

bool CacheManager::isAvailable() const
{
    return initialized_ && RedisConnectionPool::getInstance().isAvailable();
}

} // namespace http
