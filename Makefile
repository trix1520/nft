CC = gcc
CFLAGS = -Wall -Wextra -O2 -pthread -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L
LDFLAGS = -lpthread -lcurl -ljansson -lsqlite3

SRC_DIR = src
OBJ_DIR = obj
BIN_DIR = bin

SOURCES = $(SRC_DIR)/main.c $(SRC_DIR)/bot.c $(SRC_DIR)/db.c \
          $(SRC_DIR)/utils.c $(SRC_DIR)/ton_api.c
OBJECTS = $(patsubst $(SRC_DIR)/%.c, $(OBJ_DIR)/%.o, $(SOURCES))
TARGET = $(BIN_DIR)/nft-bot

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): $(OBJECTS) | $(BIN_DIR)
	$(CC) $(OBJECTS) -o $@ $(LDFLAGS)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR)

install: all
	install -d /usr/local/bin
	install -m 755 $(TARGET) /usr/local/bin/nft-bot
	install -d /etc/nft-bot
	[ -f /etc/nft-bot/config.json ] || install -m 600 config.json /etc/nft-bot/config.json
	install -d /var/lib/nft-bot
	install -d /var/log/nft-bot
	install -m 644 nft-bot.service /usr/lib/systemd/system/
	systemctl daemon-reload

uninstall:
	rm -f /usr/local/bin/nft-bot
	rm -f /usr/lib/systemd/system/nft-bot.service
	systemctl daemon-reload
	@echo "Note: Config files in /etc/nft-bot and data in /var/lib/nft-bot were not removed"
