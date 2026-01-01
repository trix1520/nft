#ifndef DB_H
#define DB_H

#include <stdint.h>
#include <stdbool.h>
#include "bot.h"

// Database functions
int db_init(const char *db_path);
void db_cleanup(void);

// User functions
int db_save_user(const User *user);
bool db_get_user_wallet(const char *user_id, char *wallet, size_t size);
int db_update_user_wallet(const char *user_id, const char *ton_address);

// Gift functions
int db_save_gift(const char *user_id, const char *nft_address, 
                const char *tx_hash, double value);
uint32_t db_get_today_gift_count(const char *user_id);
uint32_t db_get_total_gift_count(const char *user_id);

// Pending gifts functions
int db_save_pending_gift(const char *user_id, const char *nft_address,
                        const char *tx_hash, double value);
int db_confirm_gift(const char *nft_address, const char *tx_hash);
int db_get_pending_gifts(const char *user_id, char **nft_addresses, size_t max_count);

// Stats functions
int db_get_top_donors(User *top, size_t max_count, size_t *count);

#endif // DB_H
