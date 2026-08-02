# Redis Docker 部署配置

## 一、快速启动

```bash
# 1. 启动 Redis 容器
docker run -d \
  --name redis-server \
  -p 6379:6379 \
  redis:latest \
  redis-server --appendonly yes

# 2. 验证 Redis 运行
docker exec -it redis-server redis-cli ping
# 应输出: PONG
```

## 二、带密码的 Redis

```bash
# 启动带密码的 Redis
docker run -d \
  --name redis-server \
  -p 6379:6379 \
  redis:latest \
  redis-server --appendonly yes --requirepass your-password

# 测试连接
docker exec -it redis-server redis-cli -a your-password ping
```

## 三、持久化 Redis 数据

```bash
# 创建数据目录
mkdir -p /data/redis

# 启动带持久化的 Redis
docker run -d \
  --name redis-server \
  -p 6379:6379 \
  -v /data/redis:/data \
  redis:latest \
  redis-server --appendonly yes
```

## 四、Docker Compose 部署

创建 `docker-compose-redis.yml`:

```yaml
version: '3.8'

services:
  redis:
    image: redis:latest
    container_name: chat-redis
    ports:
      - "6379:6379"
    volumes:
      - redis-data:/data
      - ./redis.conf:/usr/local/etc/redis/redis.conf
    command: redis-server /usr/local/etc/redis/redis.conf
    restart: unless-stopped
    networks:
      - chat-network
    healthcheck:
      test: ["CMD", "redis-cli", "ping"]
      interval: 5s
      timeout: 3s
      retries: 5

volumes:
  redis-data:
    driver: local

networks:
  chat-network:
    driver: bridge
```

启动:
```bash
docker-compose -f docker-compose-redis.yml up -d
```

## 五、Redis 配置示例

创建 `redis.conf`:

```conf
# 网络配置
bind 0.0.0.0
port 6379
timeout 0

# 持久化配置
appendonly yes
appendfilename "appendonly.aof"
appendfsync everysec

# 内存配置
maxmemory 256mb
maxmemory-policy allkeys-lru

# 日志配置
loglevel notice
logfile ""

# 安全配置（生产环境启用）
# requirepass your-password
```

## 六、项目集成

### 6.1 修改 redis.json

```json
{
  "host": "redis-server",
  "port": 6379,
  "password": "",
  "db": 0,
  "pool_size": 10,
  "timeout": 5,
  "cache": {
    "session_ttl": 1800,
    "user_cache_ttl": 600,
    "chat_history_ttl": 3600,
    "default_ttl": 300
  },
  "enabled": true
}
```

### 6.2 Docker 网络配置

确保项目容器和 Redis 容器在同一个网络:

```bash
# 创建网络
docker network create chat-network

# 将 Redis 加入网络
docker network connect chat-network redis-server

# 将项目容器加入网络（在启动项目容器时）
docker run --network chat-network ...
```

## 七、Redis 集群（可选）

对于大规模部署，可以使用 Redis 集群:

```yaml
version: '3.8'

services:
  redis-node-1:
    image: redis:latest
    container_name: redis-node-1
    ports:
      - "7001:6379"
    volumes:
      - redis-node-1:/data
    command: redis-server --cluster-enabled yes --cluster-config-file nodes.conf --cluster-node-timeout 5000 --appendonly yes
    networks:
      - chat-network

  redis-node-2:
    image: redis:latest
    container_name: redis-node-2
    ports:
      - "7002:6379"
    volumes:
      - redis-node-2:/data
    networks:
      - chat-network

  redis-node-3:
    image: redis:latest
    container_name: redis-node-3
    ports:
      - "7003:6379"
    volumes:
      - redis-node-3:/data
    networks:
      - chat-network

volumes:
  redis-node-1:
  redis-node-2:
  redis-node-3:

networks:
  chat-network:
    driver: bridge
```

## 八、监控和管理

### 8.1 Redis Insight（可视化工具）

```bash
docker run -d \
  --name redis-insight \
  -p 8001:8001 \
  redislabs/redisinsight:latest
```

访问: http://localhost:8001

### 8.2 redis-commander

```bash
docker run -d \
  --name redis-commander \
  -p 8081:8081 \
  --env REDIS_HOSTS=local:redis-server:6379 \
  rediscommander/redis-commander:latest
```

访问: http://localhost:8081

## 九、备份和恢复

### 9.1 手动备份

```bash
# 连接到 Redis 容器
docker exec -it redis-server /bin/bash

# 执行 BGSAVE
redis-cli BGSAVE

# 备份 AOF 文件
docker cp redis-server:/data/appendonly.aof ./backup/

# 备份 RDB 文件
docker cp redis-server:/data/dump.rdb ./backup/
```

### 9.2 恢复数据

```bash
# 停止 Redis
docker stop redis-server

# 复制备份文件
docker cp ./backup/dump.rdb redis-server:/data/dump.rdb

# 启动 Redis
docker start redis-server
```

## 十、常见问题排查

### 10.1 查看日志

```bash
docker logs redis-server
```

### 10.2 连接测试

```bash
docker exec -it redis-server redis-cli
> ping
PONG
> info clients
```

### 10.3 性能测试

```bash
# 使用 redis-benchmark
docker exec -it redis-server redis-benchmark -h localhost -p 6379 -n 10000 -c 50
```
