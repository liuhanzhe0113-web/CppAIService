# RabbitMQ 任务分发

项目通过统一 JSON 信封把 AI 聊天、图像识别和数据库写入任务交给
RabbitMQ 消费线程处理。HTTP 接口保持原有同步响应格式，聊天和图像任务
使用请求/应答模式，数据库聊天记录默认异步持久化。

| 队列 | 任务类型 | 处理方式 |
| --- | --- | --- |
| `ai.chat.tasks` | `ai.chat` | RPC，默认 120 秒超时 |
| `ai.image.tasks` | `ai.image` | RPC，默认 60 秒超时 |
| `database.write.tasks` | `database.write` | 聊天记录异步；注册写入使用 RPC |

每条任务至少包含以下字段：

```json
{
  "task_id": "唯一任务 ID",
  "task_type": "ai.chat",
  "created_at_ms": 0,
  "payload": {}
}
```

RPC 任务还包含独占临时应答队列 `reply_queue`。任务队列是 durable 队列，
任务消息使用 persistent 投递；消费者成功处理后手动 ACK。无法处理且没有
应答队列的数据库消息会 Reject，避免毒消息无限重试。

## 配置

可用环境变量：

- `RABBITMQ_HOST`、`RABBITMQ_PORT`
- `RABBITMQ_USER`、`RABBITMQ_PASSWORD`、`RABBITMQ_VHOST`
- `RABBITMQ_CONNECTION_POOL_SIZE`
- `RABBITMQ_CHAT_WORKERS`
- `RABBITMQ_IMAGE_WORKERS`
- `RABBITMQ_DB_WORKERS`
- `DB_HOST`、`DB_PORT`、`DB_USER`、`DB_PASSWORD`、`DB_NAME`
- `REDIS_HOST`、`REDIS_PORT`、`REDIS_PASSWORD`、`REDIS_DB`
- `IMAGE_MODEL_PATH`、`IMAGE_LABEL_PATH`
- `MYSQL_HOST_PORT`、`REDIS_HOST_PORT`
- `RABBITMQ_HOST_PORT`、`RABBITMQ_MANAGEMENT_PORT`
- `APP_HOST_PORT`

容器配置已经提供非 `guest` RabbitMQ 账号，因为应用与 RabbitMQ 位于不同
容器。启动方式：

```bash
docker compose up --build
```

RabbitMQ 管理页面默认位于 `http://localhost:15672`，Compose 开发配置的
账号和密码分别为 `chat_user`、`chat_pass`。生产环境应通过部署环境覆盖密码。
如果宿主机已有 MySQL、Redis 或 RabbitMQ，可通过上述 `*_HOST_PORT` 环境
变量改用其他宿主端口；容器之间仍使用标准端口通信。
