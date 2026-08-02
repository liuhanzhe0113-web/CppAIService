#pragma once

#include <string>
#include <memory>
#include "CacheManager.h"

namespace http
{

/**
 * Redis 工具类
 * 提供便捷的 Redis 缓存操作接口
 */
class RedisUtil {
public:
    // 获取单例实例
    static RedisUtil& getInstance();
    
    // 初始化 Redis 缓存系统
    bool init(const std::string& host, int port, const std::string& password = "",
             int db = 0, int poolSize = 10);
    
    // 关闭 Redis 连接
    void close();
    
    // 检查是否可用
    bool isAvailable() const;
    
    // 获取缓存管理器
    class CacheManager& getCache();
    
private:
    // 私有构造函数
    RedisUtil();
    
    // 禁止拷贝和赋值
    RedisUtil(const RedisUtil&) = delete;
    RedisUtil& operator=(const RedisUtil&) = delete;
};

} // namespace http
