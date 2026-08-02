# Redis 分布式缓存系统使用指南

## 一、安装 Redis

### 1.1 Ubuntu/Debian
```bash
sudo apt-get update
sudo apt-get install redis-server
```

### 1.2 CentOS/RHEL
```bash
sudo yum install epel-release
sudo yum install redis
```

### 1.3 macOS
```bash
brew install redis
```

### 1.4 启动 Redis
```bash
# 启动 Redis 服务
sudo systemctl start redis-server
# 或
redis-server

# 设置开机自启动
sudo systemctl enable redis-server
```

## 二、项目依赖

### 2.1 安装 hiredis (C++ Redis 客户端库)

```bash
# Ubuntu/Debian
sudo apt-get install libhiredis-dev

# CentOS/RHEL
sudo yum install hiredis-devel

# 源码编译安装
git clone https://github.com/redis/hiredis.git
cd hiredis
make
sudo make install
sudo ldconfig
```

## 三、配置文件

项目根目录：`AIApps/ChatServer/resource/redis.json`

```json
{
  "host": "localhost",           // Redis 服务器地址
  "port": 6379,                  // Redis 端口
  "password": "",                // Redis 密码（无密码留空）
  "db": 0,                       // 使用的数据库编号
  "pool_size": 10,               // 连接池大小
  "timeout": 5,                  // 连接超时时间（秒）
  "cache": {
    "session_ttl": 1800,         // Session 缓存过期时间（秒）
    "user_cache_ttl": 600,       // 用户缓存过期时间（秒）
    "chat_history_ttl": 3600,    // 聊天历史缓存过期时间（秒）
    "default_ttl": 300           // 默认缓存过期时间（秒）
  },
  "enabled": true                // 是否启用缓存（false=禁用）
}
```

## 四、Redis 缓存策略

### 4.1 用户认证缓存

**键格式**: `auth:{username}:{password}`  
**缓存内容**: 用户 ID  
**过期时间**: 600 秒（10 分钟）

```cpp
// 在登录时自动使用
std::string cacheKey = "auth:" + username + ":" + password;
cache.set(cacheKey, std::to_string(userId), 600);
```

### 4.2 用户信息缓存

**键格式**: `user:{userId}`  
**缓存内容**: 用户信息 JSON  
**过期时间**: 600 秒（10 分钟）

```cpp
// 自动在登录时更新
json userData;
userData["userId"] = userId;
userData["username"] = username;
cache.setUserCache(userId, userData.dump(), 600);
```

### 4.3 聊天历史缓存

**键格式**: `chat:messages:{sessionId}`  
**缓存内容**: 聊天消息列表  
**过期时间**: 3600 秒（1 小时）

```cpp
// 自动在发送消息时更新
std::string listKey = "chat:messages:" + sessionId;
cache.rpush(listKey, chatMsg.dump());
cache.expire(listKey, 3600);
```

## 五、API 使用示例

### 5.1 基本使用

```cpp
#include "../../../HttpServer/include/utils/RedisUtil.h"
#include "../../../HttpServer/include/utils/CacheManager.h"

// 检查 Redis 是否可用
if (http::RedisUtil::getInstance().isAvailable()) {
    
    auto& cache = http::RedisUtil::getInstance().getCache();
    
    // 设置缓存
    cache.set("key", "value", 300);  // 300秒过期
    
    // 获取缓存
    std::string value = cache.get("key");
    
    // 删除缓存
    cache.del("key");
    
    // 检查是否存在
    bool exists = cache.exists("key");
}
```

### 5.2 哈希操作

```cpp
auto& cache = http::RedisUtil::getInstance().getCache();

// 设置哈希字段
cache.hset("user:1", "name", "张三");
cache.hset("user:1", "email", "zhangsan@example.com");

// 获取哈希字段
std::string name = cache.hget("user:1", "name");

// 获取所有哈希字段
auto userData = cache.hgetall("user:1");

// 删除哈希字段
cache.hdel("user:1", "email");

// 检查字段是否存在
bool exists = cache.hexists("user:1", "name");
```

### 5.3 列表操作

```cpp
auto& cache = http::RedisUtil::getInstance().getCache();

// 添加到列表头部
cache.lpush("mylist", "item1");

// 添加到列表尾部
cache.rpush("mylist", "item2");

// 获取列表长度
long long len = cache.llen("mylist");

// 获取列表范围
auto items = cache.lrange("mylist", 0, -1);  // 获取所有元素
```

### 5.4 批量操作

```cpp
auto& cache = http::RedisUtil::getInstance().getCache();

// 批量获取
std::vector<std::string> keys = {"key1", "key2", "key3"};
auto values = cache.mget(keys);

// 批量设置
std::unordered_map<std::string, std::string> pairs;
pairs["key1"] = "value1";
pairs["key2"] = "value2";
cache.mset(pairs, 300);  // 300秒过期
```

### 5.5 计数器操作

```cpp
auto& cache = http::RedisUtil::getInstance().getCache();

// 递增
long long count = cache.incr("counter");

// 递减
count = cache.decr("counter");
```

## 六、缓存预热

### 6.1 用户认证缓存预热

```cpp
// 在系统启动时，从数据库加载热点用户到缓存
void warmupUserCache() {
    auto& cache = http::RedisUtil::getInstance().getCache();
    
    // 查询热点用户（根据业务逻辑选择）
    std::string sql = "SELECT id, username, password FROM users WHERE last_login > DATE_SUB(NOW(), INTERVAL 30 DAY)";
    auto res = mysqlUtil_.executeQuery(sql);
    
    while (res->next()) {
        int id = res->getInt("id");
        std::string username = res->getString("username");
        std::string password = res->getString("password");
        
        std::string cacheKey = "auth:" + username + ":" + password;
        cache.set(cacheKey, std::to_string(id), 3600);  // 1小时过期
    }
}
```

### 6.2 聊天历史缓存预热

```cpp
// 预热最近活跃会话的聊天历史
void warmupChatHistory() {
    auto& cache = http::RedisUtil::getInstance().getCache();
    
    // 查询最近活跃的会话
    std::string sql = "SELECT DISTINCT session_id, id FROM chat_message WHERE ts > UNIX_TIMESTAMP(NOW() - INTERVAL 7 DAY)";
    auto res = mysqlUtil_.executeQuery(sql);
    
    while (res->next()) {
        std::string sessionId = res->getString("session_id");
        int userId = res->getInt("id");
        
        // 加载聊天历史到缓存
        std::string historySql = "SELECT content, is_user, ts FROM chat_message WHERE session_id = ? ORDER BY ts ASC";
        auto historyRes = mysqlUtil_.executeQuery(historySql, sessionId);
        
        while (historyRes->next()) {
            json msg;
            msg["content"] = historyRes->getString("content");
            msg["is_user"] = historyRes->getInt("is_user");
            msg["ts"] = historyRes->getInt64("ts");
            
            std::string listKey = "chat:messages:" + sessionId;
            cache.rpush(listKey, msg.dump());
        }
        
        cache.expire("chat:messages:" + sessionId, 3600);
    }
}
```

## 七、Redis 监控

### 7.1 查看 Redis 连接状态

```cpp
// 获取缓存统计信息
auto stats = http::RedisUtil::getInstance().getCache().getStats();

// 打印统计信息
for (const auto& [key, value] : stats) {
    std::cout << key << ": " << value << std::endl;
}
```

### 7.2 Redis 命令行监控

```bash
# 连接到 Redis
redis-cli

# 查看连接信息
INFO clients

# 查看内存使用
INFO memory

# 查看键数量
DBSIZE

# 监控实时操作
MONITOR
```

## 八、常见问题

### 8.1 Redis 连接失败

**问题**: `[Redis] Failed to create connection`  
**解决方案**:
1. 检查 Redis 服务是否启动: `sudo systemctl status redis-server`
2. 检查配置文件中的 host 和 port 是否正确
3. 检查防火墙设置
4. 如果有密码，检查密码是否正确

### 8.2 缓存未生效

**问题**: 缓存键值对返回空  
**解决方案**:
1. 检查 `redis.json` 中 `enabled` 是否为 `true`
2. 检查 Redis 连接是否正常
3. 查看日志中的错误信息
4. 确认键名和过期时间设置正确

### 8.3 性能问题

**问题**: 缓存操作耗时较长  
**解决方案**:
1. 增加连接池大小（`pool_size`）
2. 使用 Redis 集群分散负载
3. 优化缓存键设计，减少大键
4. 考虑使用 Redis Pipeline 批量操作

## 九、最佳实践

1. **缓存粒度**: 根据业务需求选择合适的缓存粒度，避免缓存过多无用数据
2. **过期策略**: 合理设置过期时间，平衡内存使用和数据新鲜度
3. **错误处理**: 缓存操作必须添加异常处理，避免影响主业务
4. **监控告警**: 监控 Redis 连接数、内存使用、命中率等指标
5. **数据一致性**: 关键数据更新时，及时更新或删除缓存
6. **容灾方案**: Redis 故障时，系统应能降级到数据库直接访问

## 十、Redis 键命名规范

```
格式: {业务模块}:{数据类型}:{标识符}

示例:
- auth:{username}:{password}     // 用户认证
- user:{userId}                   // 用户信息
- session:{sessionId}             // Session 数据
- chat:messages:{sessionId}       // 聊天消息
- cache:{table}:{id}              // 通用缓存
- counter:{type}:{id}             // 计数器
```

## 十一、安全配置

### 11.1 生产环境配置

```json
{
  "host": "redis.example.com",
  "port": 6379,
  "password": "your-strong-password",
  "db": 0,
  "pool_size": 20,
  "timeout": 3,
  "enabled": true
}
```

### 11.2 Redis 安全设置

```bash
# 编辑 Redis 配置
sudo nano /etc/redis/redis.conf

# 设置密码
requirepass your-strong-password

# 绑定 IP（仅允许本地或内网访问）
bind 127.0.0.1 内网IP

# 禁用危险命令
rename-command FLUSHALL ""
rename-command FLUSHDB ""
rename-command CONFIG ""
```
