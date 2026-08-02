CREATE DATABASE IF NOT EXISTS ChatHttpServer CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;
USE ChatHttpServer;

CREATE TABLE IF NOT EXISTS users (
    id INT AUTO_INCREMENT PRIMARY KEY,
    username VARCHAR(50) NOT NULL UNIQUE,
    password VARCHAR(255) NOT NULL,
    email VARCHAR(100),
    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS chat_message (
    id INT NOT NULL,
    username VARCHAR(50) NOT NULL,
    session_id VARCHAR(64) NOT NULL,
    is_user TINYINT(1) NOT NULL DEFAULT 1,
    content TEXT NOT NULL,
    ts BIGINT NOT NULL,
    PRIMARY KEY (id, ts)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO users (username, password) VALUES ('admin', 'admin123');
