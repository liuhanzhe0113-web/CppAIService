# Redis 缓存系统集成更新日志

## 版本: 1.0.0
## 日期: 2024-06-03
## 状态: 完成

---

## 一、新增文件

### 1.1 核心组件

#### HttpServer/include/utils/RedisConnection.h
- Redis 连接类（RedisConnection）
- Redis 连接池（RedisConnectionPool）
- 单例模式实现
- 健康检查机制
- 连接复用和自动重连

#### HttpServer/src/utils/RedisConnection.cpp
- Redis 连接管理实现
- 连接池管理实现
- 健康检查线程实现

#### HttpServer/include/utils/CacheManager.h
- 缓存管理器类（CacheManager）
- 多种缓存策略支持（TTL、滑动窗口）
- 键值、哈希、列表操作
- 专用缓存模式（会话、用户、聊天历史）

#### HttpServer/src/utils/CacheManager.cpp
- 缓存管理实现
- Redis 操作封装
- 缓存模式实现

#### HttpServer/include/utils/RedisUtil.h
- Redis 工具类（RedisUtil）
- 简化 API 调用

#### HttpServer/src/utils/RedisUtil.cpp
- Redis 工具类实现

### 1.2 配置文件

#### AIApps/ChatServer/resource/redis.json
- Redis 连接配置
- 缓存 TTL 配置
- 连接池参数
- 启用/禁用开关

### 1.3 文档

#### AIApps/ChatServer/resource/REDIS_GUIDE.md
- Redis 安装指南
- 配置文件说明
- API 使用示例
- 缓存策略详解
- 监控和管理
- 常见问题
- 最佳实践

#### AIApps/ChatServer/resource/REDIS_DOCKER.md
- Docker 部署指南
- Docker Compose 配置
- Redis 配置示例
- 监控工具
- 备份和恢复

---

## 二、修改文件

### 2.1 CMakeLists.txt
**修改内容**:
- 添加 `find_package(hiredis QUIET)` 查找 hiredis 库
- 添加 `${HIREDIS_INCLUDE_DIR}` 到头文件路径
- 添加 `hiredis` 到链接库列表

**影响范围**:
- 编译配置

**兼容性**:
- 向后兼容，无需修改现有代码

### 2.2 main.cpp
**新增内容**:
- 引入 Redis 工具头文件
- 添加 `initRedisCache()` 函数
- 从 `redis.json` 读取配置
- 在启动时初始化 Redis 连接池
- 错误处理和日志输出

**影响范围**:
- 服务器启动流程

**兼容性**:
- 如果 Redis 不可用，系统继续运行（降级到无缓存模式）

### 2.3 ChatLoginHandler.cpp
**新增内容**:
- 用户认证缓存（`auth:{username}:{password}`）
- 用户信息缓存（`user:{userId}`）
- 缓存命中/未命中日志
- 错误处理

**缓存策略**:
- 键: `auth:{username}:{password}`
- 值: 用户 ID
- TTL: 600 秒（10 分钟）

**性能提升**:
- 减少数据库查询次数
- 登录验证更快

### 2.4 AIHelper.cpp
**新增内容**:
- 聊天历史消息缓存（`chat:messages:{sessionId}`）
- 消息序列化（JSON 格式）
- 过期时间自动刷新

**缓存策略**:
- 键: `chat:messages:{sessionId}`
- 值: 聊天消息列表
- TTL: 3600 秒（1 小时）

**性能提升**:
- 减少数据库查询
- 聊天消息实时缓存

### 2.5 ChatServer.cpp
**新增内容**:
- Redis 初始化状态检查
- 聊天历史缓存加载提示
- 错误处理和日志输出

**影响范围**:
- 聊天历史初始化

---

## 三、功能特性

### 3.1 Redis 连接池
- **连接数**: 可配置（默认 10）
- **健康检查**: 每 30 秒自动检查
- **自动重连**: 连接失败自动重连
- **线程安全**: 使用互斥锁保护

### 3.2 缓存策略

| 类型 | 键格式 | TTL | 说明 |
|------|--------|-----|------|
| 用户认证 | `auth:{username}:{password}` | 600s | 登录验证缓存 |
| 用户信息 | `user:{userId}` | 600s | 用户数据缓存 |
| 聊天历史 | `chat:messages:{sessionId}` | 3600s | 聊天记录缓存 |
| Session | `session:{sessionId}` | 1800s | 会话数据缓存 |

### 3.3 支持的数据结构

- **String**: 键值存储
- **Hash**: 哈希表操作
- **List**: 列表操作（聊天消息）
- **计数器**: INCR/DECR
- **批量操作**: MGET/MSET

---

## 四、性能优化

### 4.1 登录功能优化
- **优化前**: 每次登录查询数据库
- **优化后**: 缓存命中直接返回，减少数据库压力

### 4.2 聊天功能优化
- **优化前**: 每次消息都写数据库
- **优化后**: 异步缓存，减少数据库写入压力

### 4.3 连接复用
- **优化前**: 每次操作创建新连接
- **优化后**: 连接池复用，高效利用资源

---

## 五、安全性

### 5.1 密码保护
- 支持 Redis 密码认证
- 配置文件中密码加密存储（可选）

### 5.2 连接安全
- 支持 SSL/TLS（需要 Redis 服务器配置）
- 连接超时保护

### 5.3 错误处理
- 所有 Redis 操作都有异常捕获
- 缓存失败不影响主业务

---

## 六、兼容性

### 6.1 Redis 版本
- Redis 3.0+
- Redis 4.0+
- Redis 5.0+
- Redis 6.0+

### 6.2 操作系统
- Linux (Ubuntu, CentOS, Debian)
- macOS
- Windows (WSL)

### 6.3 依赖库
- hiredis >= 0.13.3
- C++11 或更高
- CMake >= 3.10

---

## 七、部署步骤

### 7.1 环境准备

```bash
# 1. 安装 Redis
sudo apt-get install redis-server

# 2. 安装 hiredis
sudo apt-get install libhiredis-dev

# 3. 启动 Redis
sudo systemctl start redis-server
```

### 7.2 编译项目

```bash
# 1. 创建构建目录
mkdir build && cd build

# 2. CMake 配置
cmake ..

# 3. 编译
make -j4
```

### 7.3 配置 Redis

```bash
# 编辑配置文件
vim AIApps/ChatServer/resource/redis.json

# 设置 Redis 连接信息
{
  "host": "localhost",
  "port": 6379,
  "enabled": true
}
```

### 7.4 启动服务

```bash
# 启动 Redis
sudo systemctl start redis-server

# 启动应用
./http_server
```

---

## 八、监控和维护

### 8.1 日志检查

```bash
# 查看 Redis 日志
docker logs redis-server
# 或
journalctl -u redis-server

# 查看应用日志
tail -f logs/application.log | grep Redis
```

### 8.2 性能监控

```cpp
// 在代码中获取统计
auto stats = cache.getStats();
for (const auto& [key, value] : stats) {
    std::cout << key << ": " << value << std::endl;
}
```

### 8.3 缓存清理

```bash
# 手动清理所有缓存
redis-cli FLUSHALL

# 清理指定模式的键
redis-cli KEYS "auth:*" | xargs redis-cli DEL
```

---

## 九、故障排查

### 9.1 Redis 连接失败
```
[Redis] Failed to create connection
```
**解决方案**:
1. 检查 Redis 服务: `sudo systemctl status redis-server`
2. 检查端口: `netstat -tlnp | grep 6379`
3. 检查防火墙: `sudo ufw status`

### 9.2 缓存未生效
```
[LoginHandler] User auth cache miss
```
**解决方案**:
1. 检查配置: `cat AIApps/ChatServer/resource/redis.json`
2. 检查 `enabled` 字段: 应该是 `true`
3. 查看日志中的错误信息

### 9.3 内存不足
```
OOM command not allowed
```
**解决方案**:
1. 增加 Redis 内存: `maxmemory 512mb`
2. 启用 LRU 淘汰: `maxmemory-policy allkeys-lru`
3. 减少缓存 TTL

---

## 十、未来规划

### 10.1 v1.1.0 (计划中)
- [ ] Redis 集群支持
- [ ] 分布式锁实现
- [ ] 缓存预热工具
- [ ] 缓存监控仪表盘

### 10.2 v1.2.0 (计划中)
- [ ] Redis Sentinel 高可用
- [ ] 缓存数据压缩
- [ ] 异步缓存操作
- [ ] 缓存命中率统计

### 10.3 v2.0.0 (计划中)
- [ ] Redis Cluster 自动分片
- [ ] 多级缓存架构
- [ ] 缓存一致性协议
- [ ] 性能基准测试工具

---

## 十一、测试用例

### 11.1 单元测试

```cpp
void testRedisConnection() {
    // 测试连接
    auto& redis = http::RedisUtil::getInstance();
    EXPECT_TRUE(redis.init("localhost", 6379));
    EXPECT_TRUE(redis.isAvailable());
}

void testCacheSetAndGet() {
    auto& cache = http::CacheManager::getInstance();
    
    // 测试设置和获取
    EXPECT_TRUE(cache.set("test_key", "test_value", 60));
    EXPECT_EQ(cache.get("test_key"), "test_value");
    
    // 测试删除
    EXPECT_TRUE(cache.del("test_key"));
    EXPECT_TRUE(cache.get("test_key").empty());
}

void testCacheExpire() {
    auto& cache = http::CacheManager::getInstance();
    
    // 设置 1 秒过期
    cache.set("expire_key", "value", 1);
    
    // 立即获取
    EXPECT_EQ(cache.get("expire_key"), "value");
    
    // 等待 2 秒
    std::this_thread::sleep_for(std::chrono::seconds(2));
    
    // 应该过期
    EXPECT_TRUE(cache.get("expire_key").empty());
}
```

### 11.2 集成测试

```cpp
void testLoginWithCache() {
    // 模拟登录
    ChatLoginHandler handler;
    
    // 第一次登录（缓存未命中）
    int userId1 = handler.queryUserId("testuser", "password");
    EXPECT_NE(userId1, -1);
    
    // 第二次登录（缓存命中）
    int userId2 = handler.queryUserId("testuser", "password");
    EXPECT_EQ(userId1, userId2);
}
```

---

## 十二、注意事项

1. **错误处理**: 所有 Redis 操作都必须有异常处理，避免影响主业务
2. **超时设置**: 合理设置连接超时和操作超时
3. **内存管理**: 监控 Redis 内存使用，避免 OOM
4. **数据一致性**: 关键数据更新时，及时更新缓存
5. **安全配置**: 生产环境必须设置密码
6. **备份策略**: 定期备份 Redis 数据
7. **监控告警**: 设置缓存命中率、内存使用等监控指标

---

## 十三、联系方式

- **技术支持**: 项目 GitHub Issues
- **文档**: 查看 `REDIS_GUIDE.md` 和 `REDIS_DOCKER.md`
- **邮箱**: [技术支持邮箱]

---

## 十四、许可证

本 Redis 缓存系统集成代码遵循项目主许可证。
