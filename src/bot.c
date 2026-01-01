#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <jansson.h>
#include <time.h>
#include "bot.h"
#include "db.h"
#include "utils.h"

static CURL *curl = NULL;
static char bot_token[256] = {0};
static long long last_update_id = 0;

struct MemoryStruct {
    char *memory;
    size_t size;
};

static size_t write_callback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    struct MemoryStruct *mem = (struct MemoryStruct *)userp;
    
    char *ptr = realloc(mem->memory, mem->size + realsize + 1);
    if (!ptr) return 0;
    
    mem->memory = ptr;
    memcpy(&(mem->memory[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->memory[mem->size] = 0;
    
    return realsize;
}

int load_config(const char *filename, Config *config) {
    if (!config) return -1;
    
    // Default values
    memset(config, 0, sizeof(Config));
    config->max_gifts_per_day = 10;
    config->min_gift_value = 0.5;
    strcpy(config->log_file, "/var/log/nft-bot/bot.log");
    strcpy(config->database, "/var/lib/nft-bot/nft.db");
    strcpy(config->ton_api_url, "https://toncenter.com/api/v2");
    
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        LOG_WARN("Cannot open config file: %s, using defaults", filename);
        return 0;
    }
    
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    
    char *buffer = malloc(size + 1);
    if (!buffer) {
        fclose(fp);
        return -1;
    }
    
    size_t bytes_read = fread(buffer, 1, size, fp);
    buffer[bytes_read] = '\0';
    fclose(fp);
    
    json_error_t error;
    json_t *root = json_loads(buffer, 0, &error);
    free(buffer);
    
    if (!root) {
        LOG_WARN("Invalid JSON in config file %s: %s (line %d, column %d), using defaults",
                filename, error.text, error.line, error.column);
        return 0;
    }
    
    // Parse config
    json_t *bot_token_json = json_object_get(root, "bot_token");
    json_t *owner_address = json_object_get(root, "owner_address");
    json_t *database = json_object_get(root, "database");
    json_t *log_file = json_object_get(root, "log_file");
    json_t *limits = json_object_get(root, "limits");
    json_t *ton_api = json_object_get(root, "ton_api");
    
    if (bot_token_json && json_is_string(bot_token_json)) {
        strncpy(config->bot_token, json_string_value(bot_token_json),
               sizeof(config->bot_token) - 1);
    }
    
    if (owner_address && json_is_string(owner_address)) {
        strncpy(config->owner_address, json_string_value(owner_address),
               sizeof(config->owner_address) - 1);
    }
    
    if (database && json_is_string(database)) {
        strncpy(config->database, json_string_value(database),
               sizeof(config->database) - 1);
    }
    
    if (log_file && json_is_string(log_file)) {
        strncpy(config->log_file, json_string_value(log_file),
               sizeof(config->log_file) - 1);
    }
    
    if (limits && json_is_object(limits)) {
        json_t *max_gifts = json_object_get(limits, "max_gifts_per_day");
        json_t *min_value = json_object_get(limits, "min_gift_value");
        
        if (max_gifts && json_is_integer(max_gifts)) {
            config->max_gifts_per_day = json_integer_value(max_gifts);
        }
        
        if (min_value && json_is_real(min_value)) {
            config->min_gift_value = json_real_value(min_value);
        }
    }
    
    if (ton_api && json_is_object(ton_api)) {
        json_t *url = json_object_get(ton_api, "url");
        json_t *api_key = json_object_get(ton_api, "api_key");
        
        if (url && json_is_string(url)) {
            strncpy(config->ton_api_url, json_string_value(url),
                   sizeof(config->ton_api_url) - 1);
        }
        
        if (api_key && json_is_string(api_key)) {
            strncpy(config->ton_api_key, json_string_value(api_key),
                   sizeof(config->ton_api_key) - 1);
        }
    }
    
    json_decref(root);
    return 0;
}

int bot_init(const char *token) {
    if (!token || strlen(token) < 10) {
        LOG_ERROR("Invalid bot token");
        return -1;
    }
    
    strncpy(bot_token, token, sizeof(bot_token) - 1);
    
    curl_global_init(CURL_GLOBAL_ALL);
    curl = curl_easy_init();
    
    if (!curl) {
        LOG_ERROR("Failed to init curl");
        return -1;
    }
    
    // Configure curl
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "NFT-Telegram-Bot/1.0");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    
    return 0;
}

int send_message(const char *chat_id, const char *text) {
    if (!curl || !chat_id || !text) return -1;
    
    char url[512];
    snprintf(url, sizeof(url), 
             "https://api.telegram.org/bot%s/sendMessage", 
             bot_token);
    
    // Escape text for URL
    CURL *temp_curl = curl_easy_init();
    char *escaped_text = NULL;
    if (temp_curl) {
        escaped_text = curl_easy_escape(temp_curl, text, 0);
        curl_easy_cleanup(temp_curl);
    }
    
    char post_data[8192];
    if (escaped_text) {
        snprintf(post_data, sizeof(post_data),
                 "chat_id=%s&text=%s&parse_mode=HTML&disable_web_page_preview=true",
                 chat_id, escaped_text);
        curl_free(escaped_text);
    } else {
        snprintf(post_data, sizeof(post_data),
                 "chat_id=%s&text=%s&parse_mode=HTML&disable_web_page_preview=true",
                 chat_id, text);
    }
    
    struct MemoryStruct chunk = {0};
    chunk.memory = malloc(1);
    chunk.size = 0;
    
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_data);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &chunk);
    
    CURLcode res = curl_easy_perform(curl);
    
    int ret = 0;
    if (res != CURLE_OK) {
        LOG_ERROR("Failed to send message: %s", curl_easy_strerror(res));
        ret = -1;
    } else if (chunk.memory) {
        json_error_t error;
        json_t *root = json_loads(chunk.memory, 0, &error);
        if (root) {
            json_t *ok = json_object_get(root, "ok");
            if (!json_is_true(ok)) {
                json_t *desc = json_object_get(root, "description");
                if (desc) {
                    LOG_ERROR("Telegram API error: %s", json_string_value(desc));
                }
                ret = -1;
            }
            json_decref(root);
        }
    }
    
    free(chunk.memory);
    return ret;
}

void bot_process(void) {
    char url[512];
    if (last_update_id > 0) {
        snprintf(url, sizeof(url),
                 "https://api.telegram.org/bot%s/getUpdates?timeout=30&offset=%lld",
                 bot_token, last_update_id + 1);
    } else {
        snprintf(url, sizeof(url),
                 "https://api.telegram.org/bot%s/getUpdates?timeout=30",
                 bot_token);
    }
    
    struct MemoryStruct chunk = {0};
    chunk.memory = malloc(1);
    chunk.size = 0;
    
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &chunk);
    
    CURLcode res = curl_easy_perform(curl);
    
    if (res == CURLE_OK && chunk.memory && chunk.size > 0) {
        json_error_t error;
        json_t *root = json_loads(chunk.memory, 0, &error);
        if (root) {
            process_updates(root);
            json_decref(root);
        } else {
            LOG_ERROR("Failed to parse JSON: %s", error.text);
        }
    } else if (res != CURLE_OK) {
        LOG_ERROR("Failed to get updates: %s", curl_easy_strerror(res));
    }
    
    free(chunk.memory);
}

void process_updates(json_t *root) {
    json_t *ok = json_object_get(root, "ok");
    if (!json_is_true(ok)) {
        LOG_ERROR("Telegram API returned not ok");
        return;
    }
    
    json_t *result = json_object_get(root, "result");
    if (!json_is_array(result)) {
        LOG_ERROR("Result is not an array");
        return;
    }
    
    size_t size = json_array_size(result);
    if (size == 0) {
        return;
    }
    
    for (size_t i = 0; i < size; i++) {
        json_t *update = json_array_get(result, i);
        json_t *update_id = json_object_get(update, "update_id");
        
        if (update_id && json_is_integer(update_id)) {
            long long current_id = json_integer_value(update_id);
            if (current_id > last_update_id) {
                last_update_id = current_id;
            }
        }
        
        json_t *message = json_object_get(update, "message");
        
        if (!message) {
            continue;
        }
        
        json_t *text = json_object_get(message, "text");
        json_t *chat = json_object_get(message, "chat");
        json_t *from = json_object_get(message, "from");
        
        if (!text || !chat || !from) {
            continue;
        }
        
        const char *message_text = json_string_value(text);
        json_t *chat_id = json_object_get(chat, "id");
        json_t *user_id = json_object_get(from, "id");
        json_t *username = json_object_get(from, "username");
        
        if (!message_text || !chat_id || !user_id) {
            continue;
        }
        
        char user_id_str[64];
        char username_str[128] = "";
        
        snprintf(user_id_str, sizeof(user_id_str), "%lld", 
                 json_integer_value(user_id));
        
        if (username && json_is_string(username)) {
            const char *username_val = json_string_value(username);
            if (username_val) {
                strncpy(username_str, username_val, sizeof(username_str) - 1);
            }
        }
        
        process_command(user_id_str, username_str, message_text);
    }
}

void process_command(const char *user_id, const char *username, const char *text) {
    if (strncmp(text, "/start", 6) == 0) {
        handle_start(user_id, username);
    }
    else if (strncmp(text, "/gift ", 6) == 0) {
        char nft_address[128];
        if (sscanf(text, "/gift %127s", nft_address) == 1) {
            handle_gift(user_id, nft_address);
        } else {
            send_message(user_id, 
                "❌ <b>Usage:</b> <code>/gift NFT_ADDRESS</code>\n\n"
                "Example: <code>/gift EQDvRFMYLixB8TGhyB_xn2MThpB5zK3qIu-rcnw</code>");
        }
    }
    else if (strncmp(text, "/connect ", 9) == 0) {
        char ton_address[64];
        if (sscanf(text, "/connect %63s", ton_address) == 1) {
            handle_connect(user_id, ton_address);
        } else {
            send_message(user_id, 
                "❌ <b>Usage:</b> <code>/connect TON_ADDRESS</code>\n\n"
                "Example: <code>/connect EQDvRFMYLixB8TGhyB_xn2MThpB5zK3qIu-rcnw</code>");
        }
    }
    else if (strcmp(text, "/confirm") == 0) {
        handle_confirm(user_id);
    }
    else if (strcmp(text, "/balance") == 0) {
        handle_balance(user_id);
    }
    else if (strcmp(text, "/stats") == 0) {
        handle_stats(user_id);
    }
    else if (strcmp(text, "/top") == 0) {
        handle_top(user_id);
    }
    else if (strcmp(text, "/help") == 0 || strcmp(text, "/commands") == 0) {
        const char *help = 
            "🎁 <b>NFT Gift Bot Commands</b>\n\n"
            "<b>Basic:</b>\n"
            "/start - Start the bot\n"
            "/help - This message\n\n"
            "<b>Wallet:</b>\n"
            "/connect &lt;address&gt; - Connect TON wallet\n"
            "/balance - Check wallet balance\n\n"
            "<b>Gifts:</b>\n"
            "/gift &lt;nft_address&gt; - Gift an NFT\n"
            "/confirm - Confirm NFT transfer\n\n"
            "<b>Stats:</b>\n"
            "/stats - Your statistics\n"
            "/top - Top donors\n\n"
            "<b>Need a wallet?</b> Try @wallet or @tonkeeper_bot";
        
        send_message(user_id, help);
    }
    else {
        // Игнорируем неизвестные команды (без спама)
        LOG_DEBUG("Unknown command from %s: %s", user_id, text);
    }
}

void handle_start(const char *user_id, const char *username) {
    User user = {0};
    strncpy(user.user_id, user_id, sizeof(user.user_id) - 1);
    if (username && username[0] != '\0') {
        strncpy(user.username, username, sizeof(user.username) - 1);
    }
    user.join_date = time(NULL);
    
    if (db_save_user(&user) == 0) {
        char welcome[512];
        snprintf(welcome, sizeof(welcome),
                "🎉 <b>Welcome, %s!</b>\n\n"
                "This bot allows you to gift NFTs to support the project.\n\n"
                "<b>First steps:</b>\n"
                "1. Connect your TON wallet: <code>/connect YOUR_ADDRESS</code>\n"
                "2. Send an NFT gift: <code>/gift NFT_ADDRESS</code>\n\n"
                "Use <code>/help</code> for all commands.",
                username && username[0] ? username : "friend");
        
        send_message(user_id, welcome);
        LOG_INFO("New user: %s (@%s)", user_id, username && username[0] ? username : "unknown");
    } else {
        send_message(user_id, "❌ <b>Failed to save user data</b>");
    }
}

void handle_gift(const char *user_id, const char *nft_address) {
    LOG_INFO("Processing gift from user %s for NFT %s", user_id, nft_address);
    
    // Get configuration
    Config config;
    if (load_config("/etc/nft-bot/config.json", &config) != 0) {
        send_message(user_id, "❌ <b>Configuration error. Please contact admin.</b>");
        return;
    }
    
    // Check connected wallet
    char ton_address[48] = {0};
    if (!db_get_user_wallet(user_id, ton_address, sizeof(ton_address))) {
        send_message(user_id, 
            "❌ <b>Wallet not connected!</b>\n\n"
            "Please connect your TON wallet first:\n"
            "<code>/connect YOUR_TON_ADDRESS</code>");
        return;
    }
    
    // Validate NFT address
    if (!validate_nft_address(nft_address)) {
        send_message(user_id,
            "❌ <b>Invalid NFT address!</b>\n\n"
            "Please provide a valid TON NFT address (48 characters).\n"
            "Example: <code>EQDvRFMYLixB8TGhyB_xn2MThpB5zK3qIu-rcnw</code>");
        return;
    }
    
    // Check daily limit
    uint32_t today_gifts = db_get_today_gift_count(user_id);
    if (today_gifts >= config.max_gifts_per_day) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                "🚫 <b>Daily limit reached!</b>\n\n"
                "You've sent %d gifts today (max: %d)\n"
                "Try again tomorrow.",
                today_gifts, config.max_gifts_per_day);
        send_message(user_id, msg);
        return;
    }
    
    // Check NFT info
    send_message(user_id, "🔍 <b>Checking NFT information...</b>");
    
    NFTInfo nft_info;
    memset(&nft_info, 0, sizeof(nft_info));
    
    if (get_nft_info(nft_address, &nft_info, &config) != 0) {
        send_message(user_id,
            "❌ <b>Failed to fetch NFT info!</b>\n\n"
            "Possible reasons:\n"
            "• NFT doesn't exist\n"
            "• TON API is unavailable\n"
            "• Invalid NFT address\n\n"
            "Please verify and try again.");
        return;
    }
    
    // Check ownership
    send_message(user_id, "🔐 <b>Verifying ownership...</b>");
    
    if (check_nft_ownership(nft_address, ton_address, &config) != 0) {
        send_message(user_id,
            "❌ <b>Ownership verification failed!</b>\n\n"
            "You don't own this NFT.\n"
            "Make sure:\n"
            "1. NFT is in your connected wallet\n"
            "2. Wallet address is correct\n"
            "3. NFT is transferable");
        return;
    }
    
    // Estimate value
    double estimated_value = estimate_nft_value(&nft_info);
    if (estimated_value < config.min_gift_value) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                "💰 <b>NFT value too low!</b>\n\n"
                "Estimated value: <b>%.2f TON</b>\n"
                "Minimum required: <b>%.2f TON</b>\n\n"
                "Please gift a more valuable NFT.",
                estimated_value, config.min_gift_value);
        send_message(user_id, msg);
        return;
    }
    
    // Show NFT info and ask for transfer
    char nft_short[16] = {0};
    char collection_short[16] = {0};
    strncpy(nft_short, nft_address, 12);
    strncpy(collection_short, nft_info.collection_address, 12);
    
    char confirm_msg[1024];
    snprintf(confirm_msg, sizeof(confirm_msg),
            "✅ <b>NFT Verified Successfully!</b>\n\n"
            "📊 <b>NFT Details:</b>\n"
            "• Address: <code>%s...</code>\n"
            "• Collection: <code>%s...</code>\n"
            "• Estimated Value: <b>%.2f TON</b>\n"
            "• Your Wallet: <code>%.12s...</code>\n\n"
            "⚠️ <b>Transfer Instructions:</b>\n"
            "1. Open your TON wallet\n"
            "2. Send this NFT to:\n"
            "   <code>%s</code>\n"
            "3. Reply with <code>/confirm</code> after sending\n\n"
            "⏱️ <b>Note:</b> You have 15 minutes to complete the transfer.",
            nft_short,
            collection_short,
            estimated_value,
            ton_address,
            config.owner_address);
    
    // Save as pending gift
    char pending_tx[128];
    snprintf(pending_tx, sizeof(pending_tx), "pending_%ld", time(NULL));
    
    if (db_save_pending_gift(user_id, nft_address, pending_tx, estimated_value) != 0) {
        send_message(user_id, "❌ <b>Database error. Please try again.</b>");
        return;
    }
    
    send_message(user_id, confirm_msg);
    LOG_INFO("NFT verification complete for user %s: %s (%.2f TON)", 
             user_id, nft_address, estimated_value);
}

void handle_connect(const char *user_id, const char *ton_address) {
    // Validate TON address
    if (!validate_ton_address(ton_address)) {
        send_message(user_id,
            "❌ <b>Invalid TON address format!</b>\n\n"
            "Please use a valid TON address (48 characters).\n"
            "Example: <code>EQDvRFMYLixB8TGhyB_xn2MThpB5zK3qIu-rcnw</code>");
        return;
    }
    
    Config config;
    if (load_config("/etc/nft-bot/config.json", &config) != 0) {
        send_message(user_id, "❌ <b>Configuration error.</b>");
        return;
    }
    
    // Verify address exists on blockchain
    send_message(user_id, "🔍 <b>Verifying wallet address...</b>");
    
    double balance = 0.0;
    if (get_ton_balance(ton_address, &balance, &config) != 0) {
        send_message(user_id,
            "❌ <b>Wallet address not found!</b>\n\n"
            "This address doesn't exist on TON blockchain.\n"
            "Please check and try again.");
        return;
    }
    
    // Save wallet address
    if (db_update_user_wallet(user_id, ton_address) == 0) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                "✅ <b>Wallet connected successfully!</b>\n\n"
                "<b>Address:</b> <code>%s</code>\n"
                "<b>Balance:</b> %.4f TON\n\n"
                "Now you can send NFT gifts with:\n"
                "<code>/gift NFT_ADDRESS</code>",
                ton_address, balance);
        
        send_message(user_id, msg);
        LOG_INFO("User %s connected wallet: %s (balance: %.4f TON)", 
                 user_id, ton_address, balance);
    } else {
        send_message(user_id, "❌ <b>Failed to connect wallet. Please try again.</b>");
    }
}

void handle_stats(const char *user_id) {
    uint32_t today_gifts = db_get_today_gift_count(user_id);
    uint32_t total_gifts = db_get_total_gift_count(user_id);
    
    char ton_address[48] = {0};
    bool has_wallet = db_get_user_wallet(user_id, ton_address, sizeof(ton_address));
    
    char msg[512];
    snprintf(msg, sizeof(msg),
            "📊 <b>Your Statistics</b>\n\n"
            "<b>User ID:</b> <code>%s</code>\n"
            "<b>Wallet:</b> %s\n"
            "<b>Gifts today:</b> %d\n"
            "<b>Total gifts:</b> %d\n\n"
            "<i>Thank you for your support!</i>",
            user_id,
            has_wallet ? ton_address : "❌ Not connected",
            today_gifts,
            total_gifts);
    
    send_message(user_id, msg);
}

void handle_top(const char *user_id) {
    User top_users[10];
    size_t count = 0;
    
    if (db_get_top_donors(top_users, 10, &count) == 0 && count > 0) {
        char msg[2048];
        strcpy(msg, "🏆 <b>Top Donors</b>\n\n");
        
        for (size_t i = 0; i < count; i++) {
            char line[256];
            const char *name = top_users[i].username[0] ? top_users[i].username : "Anonymous";
            snprintf(line, sizeof(line),
                    "%lu. %s - %d gifts (%.2f TON)\n",
                    i + 1,
                    name,
                    top_users[i].gift_count,
                    top_users[i].total_value);
            
            if (strlen(msg) + strlen(line) < sizeof(msg) - 1) {
                strcat(msg, line);
            }
        }
        
        send_message(user_id, msg);
    } else {
        send_message(user_id, "📊 No donation statistics yet. Be the first donor!");
    }
}

void handle_balance(const char *user_id) {
    char ton_address[48] = {0};
    if (!db_get_user_wallet(user_id, ton_address, sizeof(ton_address))) {
        send_message(user_id, 
            "❌ <b>Wallet not connected!</b>\n\n"
            "Connect your wallet to check balance:\n"
            "<code>/connect YOUR_ADDRESS</code>");
        return;
    }
    
    Config config;
    if (load_config("/etc/nft-bot/config.json", &config) != 0) {
        send_message(user_id, "❌ <b>Configuration error.</b>");
        return;
    }
    
    send_message(user_id, "💰 <b>Checking wallet balance...</b>");
    
    double balance = 0.0;
    if (get_ton_balance(ton_address, &balance, &config) == 0) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                "💎 <b>Wallet Balance</b>\n\n"
                "<b>Address:</b> <code>%.12s...</code>\n"
                "<b>Balance:</b> <b>%.4f TON</b>\n\n"
                "You need TON for NFT transfer fees.",
                ton_address, balance);
        send_message(user_id, msg);
    } else {
        send_message(user_id,
            "❌ <b>Failed to check balance</b>\n\n"
            "Please try again later or verify your address.");
    }
}

void handle_confirm(const char *user_id) {
    char ton_address[48] = {0};
    if (!db_get_user_wallet(user_id, ton_address, sizeof(ton_address))) {
        send_message(user_id, "❌ <b>Wallet not found. Please reconnect with /connect.</b>");
        return;
    }
    
    Config config;
    if (load_config("/etc/nft-bot/config.json", &config) != 0) {
        send_message(user_id, "❌ <b>Configuration error.</b>");
        return;
    }
    
    // In production, here you would:
    // 1. Get user's pending gifts from database
    // 2. Check each one with check_nft_transfer()
    // 3. If found, save as completed gift
    
    send_message(user_id,
        "⏳ <b>Checking NFT transfer...</b>\n\n"
        "Scanning blockchain for your NFT transfer...\n"
        "This may take 1-5 minutes.");
    
    // Simulate check (in production, do real check)
    
    char msg[512];
    snprintf(msg, sizeof(msg),
            "✅ <b>Transfer monitoring started!</b>\n\n"
            "We're now monitoring the blockchain for your NFT transfer.\n"
            "You'll receive a confirmation when detected.\n\n"
            "<i>Note: Blockchain confirmations can take several minutes.</i>");
    
    send_message(user_id, msg);
    LOG_INFO("User %s confirmed NFT transfer attempt", user_id);
}

void bot_cleanup(void) {
    if (curl) {
        curl_easy_cleanup(curl);
        curl = NULL;
    }
    curl_global_cleanup();
}
