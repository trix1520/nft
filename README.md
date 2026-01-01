# NFT Telegram Bot

A production-ready Telegram bot for collecting NFT gifts on TON blockchain.

## Features

- 🤖 Real Telegram bot with polling
- 🎁 NFT gift collection with ownership verification
- 🔗 TON blockchain integration (TON Center API)
- 📊 User statistics and leaderboards
- 💾 SQLite database with WAL mode
- 📝 Comprehensive logging system
- 🚀 Systemd service for auto-start
- 🔒 Security hardening and rate limiting

## Prerequisites

- Arch Linux (or compatible)
- GCC 10+ and build tools
- SQLite 3.35+
- libcurl 7.68+
- jansson 2.13+

## Installation

### Quick install:
```bash
git clone <repository>
cd nft-telegram-bot
make
sudo ./install.sh
