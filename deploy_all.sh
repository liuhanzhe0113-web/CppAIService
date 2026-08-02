#!/bin/bash

echo "=============================================="
echo "    一键部署 AI 聊天服务"
echo "=============================================="

# 进入脚本所在目录
cd "$(dirname "$0")"

# 停止旧服务
echo "停止旧服务..."
docker-compose down

# 构建并启动新服务
echo "构建并启动服务..."
docker-compose up -d --build

# 等待服务启动
echo "等待服务启动..."
sleep 20

# 检查服务状态
echo "检查服务状态..."
docker-compose ps

# 测试服务
echo "测试服务..."
if curl -s http://localhost:8117/entry > /dev/null; then
    echo "✓ 服务启动成功！"
    echo "访问地址: http://localhost:8117"
else
    echo "✗ 服务启动失败，请检查日志"
    docker-compose logs app
fi

echo "=============================================="