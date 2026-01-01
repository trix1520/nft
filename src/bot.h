#ifndef BOT_H
#define BOT_H

#include <stdbool.h>
#include <stdint.h>
#include <jansson.h>

typedef struct {
    char bot_token[256];
    char owner_address[48];
    char database[256];
    char log_file[256];
    uint32_t max_gifts_per_day;
    double min_gift_value;
    char ton_api_url[256];
    char ton_api_key[128];
} Config;

typedef struct {
    char user_id[64];
    char username[128];
    char ton_address[48];
    uint64_t join_date;
    uint64_t last_gift;
    uint32_t gift_count;
    double total_value;
} User;

typedef struct {
    char nft_address[128];
    char collection_address[128];
    char owner_address[48];
    double estimated_value;
    bool is_verified;
    char metadata_url[256];
} NFTInfo;

// Config functions
int load_config(const char *filename, Config *config);

// Bot functions
int bot_init(const char *token);
void bot_cleanup(void);
void bot_process(void);
int send_message(const char *chat_id, const char *text);

// Command handlers
void handle_start(const char *user_id, const char *username);
void handle_gift(const char *user_id, const char *nft_address);
void handle_connect(const char *user_id, const char *ton_address);
void handle_stats(const char *user_id);
void handle_top(const char *user_id);
void handle_balance(const char *user_id);
void handle_confirm(const char *user_id);

// TON API functions (implemented in ton_api.c)
int validate_ton_address(const char *address);
int validate_nft_address(const char *nft_address);
int get_nft_info(const char *nft_address, NFTInfo *info, const Config *config);
int check_nft_ownership(const char *nft_address, const char *owner_address, const Config *config);
double estimate_nft_value(const NFTInfo *info);
int get_ton_balance(const char *address, double *balance, const Config *config);
int check_nft_transfer(const char *nft_address, const char *from_address, 
                      const char *to_address, const Config *config);

// Update processing
void process_updates(json_t *root);
void process_command(const char *user_id, const char *username, const char *text);

#endif // BOT_H
