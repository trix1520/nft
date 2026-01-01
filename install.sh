#!/bin/bash
# Installation script for NFT Telegram Bot on Arch Linux

set -e

VERSION="1.0.0"
INSTALL_DIR="/usr/local/bin"
CONFIG_DIR="/etc/nft-bot"
DATA_DIR="/var/lib/nft-bot"
LOG_DIR="/var/log/nft-bot"
SERVICE_FILE="nft-bot.service"

echo "📦 NFT Telegram Bot Installer v${VERSION}"
echo "=========================================="

# Check root
if [[ $EUID -ne 0 ]]; then
    echo "❌ This script must be run as root"
    exit 1
fi

# Check Arch Linux
if ! command -v pacman &> /dev/null; then
    echo "❌ This script is designed for Arch Linux"
    exit 1
fi

echo "[1/6] Installing dependencies..."
pacman -Sy --noconfirm
pacman -S --noconfirm --needed \
    base-devel \
    gcc \
    make \
    curl \
    openssl \
    jansson \
    sqlite

echo "[2/6] Creating system user..."
if ! id "nftbot" &>/dev/null; then
    useradd -r -s /usr/bin/nologin -m -d "${DATA_DIR}" nftbot
    echo "✅ Created user 'nftbot'"
else
    echo "ℹ️ User 'nftbot' already exists"
fi

echo "[3/6] Building application..."
if ! make; then
    echo "❌ Build failed"
    exit 1
fi

echo "[4/6] Installing application files..."
# Create directories
mkdir -p "${CONFIG_DIR}"
mkdir -p "${DATA_DIR}"
mkdir -p "${LOG_DIR}"

# Install binary
install -Dm 755 bin/nft-bot "${INSTALL_DIR}/nft-bot"

# Install configuration
if [[ ! -f "${CONFIG_DIR}/config.json" ]]; then
    install -Dm 600 config.json "${CONFIG_DIR}/config.json"
    echo "⚠️ Please edit ${CONFIG_DIR}/config.json:"
    echo "   - Add your bot token from @BotFather"
    echo "   - Add your TON wallet address"
else
    echo "ℹ️ Config file already exists at ${CONFIG_DIR}/config.json"
fi

# Install systemd service
if [[ -f "${SERVICE_FILE}" ]]; then
    install -Dm 644 "${SERVICE_FILE}" "/usr/lib/systemd/system/${SERVICE_FILE}"
else
    echo "❌ Service file not found"
    exit 1
fi

echo "[5/6] Setting permissions..."
chown -R nftbot:nftbot "${DATA_DIR}"
chown -R nftbot:nftbot "${LOG_DIR}"
chmod 750 "${DATA_DIR}"
chmod 750 "${LOG_DIR}"

# Initialize database
if [[ ! -f "${DATA_DIR}/nft.db" ]]; then
    sqlite3 "${DATA_DIR}/nft.db" ".quit"
    chown nftbot:nftbot "${DATA_DIR}/nft.db"
    echo "✅ Database initialized"
fi

echo "[6/6] Configuring systemd..."
systemctl daemon-reload
systemctl enable nft-bot.service

echo ""
echo "✅ Installation complete!"
echo ""
echo "📝 Next steps:"
echo "1. Edit the configuration file:"
echo "   sudo nano ${CONFIG_DIR}/config.json"
echo "   • Add your bot token from @BotFather"
echo "   • Add your TON wallet address"
echo ""
echo "2. Start the service:"
echo "   sudo systemctl start nft-bot"
echo ""
echo "3. Check the service status:"
echo "   sudo systemctl status nft-bot"
echo ""
echo "4. View logs:"
echo "   sudo journalctl -u nft-bot -f"
echo ""
echo "5. Open Telegram and find your bot!"
echo ""
echo "🛠️  Useful commands:"
echo "   sudo systemctl restart nft-bot    # Restart service"
echo "   sudo systemctl stop nft-bot       # Stop service"
echo "   sudo journalctl -u nft-bot        # View all logs"
echo ""
echo "🔧 For manual testing (foreground mode):"
echo "   sudo -u nftbot /usr/local/bin/nft-bot"
