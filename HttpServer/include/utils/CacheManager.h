#pragma once

#include "RedisConnection.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <mutex>
#include <chrono>

namespace http
{

/**
 * 缓存过期策略
 */
enum class CacheExpireStrategy {
    NONE,           // 永不过期
    TTL,            // 固定TTL（秒）
    SLIDING_WINDOW  // 滑动窗口（访问时刷新TTL）
};

/**
 * 缓存条目
 */
struct CacheEntry {
    std::string value;
    int ttlSeconds;
    CacheExpireStrategy strategy;
    std::chrono::steady_clock::time_point createdTime;
    std::chrono::steady_clock::time_point lastAccessTime;
    
    CacheEntry() : ttlSeconds(0), strategy(CacheExpireStrategy::NONE) {}
    
    CacheEntry(const std::string& v, int ttl, CacheExpireStrategy s = CacheExpireStrategy::TTL)
        : value(v), ttlSeconds(ttl), strategy(s) {
        createdTime = std::chrono::steady_clock::now();
        lastAccessTime = createdTime;
    }
    
    bool isExpired() const {
        if (strategy == CacheExpireStrategy::NONE) {
            return false;
        }
        auto now = std::chrono::steady_clock::now();
        auto age = std::chrono::duration_cast<std::chrono::seconds>(now - createdTime).count();
        return age >= ttlSeconds;
    }
    
    void updateAccess() {
        lastAccessTime = std::chrono::steady_clock::now();
    }
};

/**
 * Redis 缓存管理器
 * 提供多种缓存策略：
 * 1. 键值缓存
 * 2. 哈希缓存
 * 3. 列表缓存
 * 4. LRU 缓存
 */
class CacheManager {
public:
    // 获取单例实例
    static CacheManager& getInstance();
    
    // 初始化缓存管理器
    void init(const std::string& redisHost, int redisPort, const std::string& redisPassword = "",
             int redisDb = 0, int poolSize = 10);
    
    // 关闭缓存管理器
    void close();
    
    // ==================== 基础操作 ====================
    
    // 设置键值（支持 TTL）
    bool set(const std::string& key, const std::string& value, int ttlSeconds = 0);
    
    // 获取值
    std::string get(const std::string& key);
    
    // 删除键
    bool del(const std::string& key);
    
    // 检查键是否存在
    bool exists(const std::string& key);
    
    // 设置过期时间
    bool expire(const std::string& key, int ttlSeconds);
    
    // 获取剩余 TTL
    long long ttl(const std::string& key);
    
    // ==================== 哈希操作 ====================
    
    // 设置哈希字段
    bool hset(const std::string& key, const std::string& field, const std::string& value);
    
    // 获取哈希字段
    std::string hget(const std::string& key, const std::string& field);
    
    // 获取所有哈希字段
    std::unordered_map<std::string, std::string> hgetall(const std::string& key);
    
    // 删除哈希字段
    bool hdel(const std::string& key, const std::string& field);
    
    // 检查哈希字段是否存在
    bool hexists(const std::string& key, const std::string& field);
    
    // ==================== 列表操作 ====================
    
    // 添加到列表头部
    bool lpush(const std::string& key, const std::string& value);
    
    // 添加到列表尾部
    bool rpush(const std::string& key, const std::string& value);
    
    // 获取列表长度
    long long llen(const std::string& key);
    
    // 获取列表范围
    std::vector<std::string> lrange(const std::string& key, long long start, long long stop);
    
    // ==================== 高级缓存操作 ====================
    
    // 获取或设置（如果不存在则调用 factory）
    std::string getOrSet(const std::string& key, 
                        const std::function<std::string()>& factory,
                        int ttlSeconds = 300);
    
    // 批量获取
    std::vector<std::string> mget(const std::vector<std::string>& keys);
    
    // 批量设置
    bool mset(const std::unordered_map<std::string, std::string>& kvPairs, int ttlSeconds = 0);
    
    // 递增
    long long incr(const std::string& key);
    
    // 递减
    long long decr(const std::string& key);
    
    // ==================== 缓存模式 ====================
    
    // 会话缓存
    bool setSession(const std::string& sessionId, const std::string& data, int ttlSeconds = 1800);
    std::string getSession(const std::string& sessionId);
    bool delSession(const std::string& sessionId);
    
    // 用户缓存
    bool setUserCache(int userId, const std::string& data, int ttlSeconds = 600);
    std::string getUserCache(int userId);
    bool delUserCache(int userId);
    
    // 聊天历史缓存
    bool setChatHistory(const std::string& sessionId, const std::string& data, int ttlSeconds = 3600);
    std::string getChatHistory(const std::string& sessionId);
    bool delChatHistory(const std::string& sessionId);
    
    // ==================== 管理操作 ====================
    
    // 清空所有缓存
    bool flushAll();
    
    // 获取缓存统计信息
    std::unordered_map<std::string, std::string> getStats();
    
    // 检查 Redis 是否可用
    bool isAvailable() const;

private:
    // 私有构造函数（单例模式）
    CacheManager();
    
    // 禁止拷贝和赋值
    CacheManager(const CacheManager&) = delete;
    CacheManager& operator=(const CacheManager&) = delete;
    
    // 辅助方法：获取 Redis 连接
    std::shared_ptr<RedisConnection> getConnection();
    
    // 辅助方法：释放 Redis 连接
    void releaseConnection(RedisConnection* conn);

private:
    std::string redisHost_;
    int redisPort_;
    bool initialized_;
    mutable std::mutex mutex_;
};

} // namespace http
