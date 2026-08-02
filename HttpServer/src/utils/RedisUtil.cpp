#include "../../include/utils/RedisUtil.h"
#include "../../include/utils/CacheManager.h"
#include <iostream>

namespace http
{

RedisUtil& RedisUtil::getInstance()
{
    static RedisUtil instance;
    return instance;
}

RedisUtil::RedisUtil()
{
}

bool RedisUtil::init(const std::string& host, int port, const std::string& password,
                    int db, int poolSize)
{
    try {
        CacheManager::getInstance().init(host, port, password, db, poolSize);
        std::cout << "[RedisUtil] Initialized successfully" << std::endl;
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[RedisUtil] Failed to initialize: " << e.what() << std::endl;
        return false;
    }
}

void RedisUtil::close()
{
    CacheManager::getInstance().close();
    std::cout << "[RedisUtil] Closed" << std::endl;
}

bool RedisUtil::isAvailable() const
{
    return CacheManager::getInstance().isAvailable();
}

CacheManager& RedisUtil::getCache()
{
    return CacheManager::getInstance();
}

} // namespace http
