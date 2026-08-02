# CppAIService 对话持久化端到端验收

这套测试覆盖以下完整链路：

1. Docker Compose 构建并启动全部服务。
2. 通过 HTTP 注册唯一测试账号，并核对 MySQL 用户记录。
3. 登录并验证 Session Cookie。
4. 通过 RabbitMQ 聊天任务获得真实 AI 回答。
5. 轮询 MySQL，确认用户问题和 AI 回答均已异步写入。
6. 只重启 `chat-app`。
7. 清除 Redis 认证缓存后重新登录。
8. 验证会话列表和精确聊天内容从 MySQL 恢复。
9. 删除临时用户、消息和 Redis 缓存键。

## 运行

在 Ubuntu 虚拟机的项目根目录执行：

```bash
chmod +x tests/e2e/run_chat_persistence_e2e.sh
./tests/e2e/run_chat_persistence_e2e.sh
```

脚本默认使用虚拟机当前端口：

- 应用：`8117`
- MySQL：`13306`
- Redis：`16379`
- RabbitMQ Broker：`15673`
- RabbitMQ 管理页面：`15672`

可以通过同名环境变量覆盖端口。

## 固定结果

每次运行覆盖以下文件：

- `results/chat_persistence_latest.json`
- `results/chat_persistence_latest.md`

跨重启临时状态保存在 `results/chat_persistence_state.json`；成功后自动删除。如果
测试中途失败，退出钩子会尝试删除临时数据库记录和 Redis 键。
