#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>
#include <time.h>
#include "db.h"
#include "utils.h"

static sqlite3 *db = NULL;

// Helper function to escape SQL strings
static void sql_escape(char *dest, const char *src, size_t dest_size) {
    if (!src || !dest || dest_size == 0) {
        if (dest && dest_size > 0) dest[0] = '\0';
        return;
    }
    
    size_t i, j = 0;
    for (i = 0; src[i] != '\0' && j < dest_size - 1; i++) {
        if (src[i] == '\'') {
            if (j < dest_size - 2) {
                dest[j++] = '\'';
                dest[j++] = '\'';
            }
        } else {
            dest[j++] = src[i];
        }
    }
    dest[j] = '\0';
}

int db_init(const char *db_path) {
    if (!db_path) {
        LOG_ERROR("Database path is NULL");
        return -1;
    }
    
    LOG_INFO("Opening database: %s", db_path);
    
    int rc = sqlite3_open(db_path, &db);
    if (rc != SQLITE_OK) {
        LOG_ERROR("Cannot open database '%s': %s", db_path, sqlite3_errmsg(db));
        return -1;
    }
    
    // Configure database
    sqlite3_exec(db, "PRAGMA journal_mode = WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA synchronous = NORMAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA busy_timeout = 5000;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA encoding = 'UTF-8';", NULL, NULL, NULL);
    
    // Create tables
    const char *users_sql = 
        "CREATE TABLE IF NOT EXISTS users ("
        "user_id TEXT PRIMARY KEY,"
        "username TEXT,"
        "ton_address TEXT,"
        "join_date INTEGER,"
        "last_gift INTEGER DEFAULT 0,"
        "gift_count INTEGER DEFAULT 0,"
        "total_value REAL DEFAULT 0"
        ")";
    
    const char *gifts_sql = 
        "CREATE TABLE IF NOT EXISTS gifts ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "user_id TEXT,"
        "nft_address TEXT,"
        "tx_hash TEXT UNIQUE,"
        "timestamp INTEGER,"
        "value REAL,"
        "FOREIGN KEY(user_id) REFERENCES users(user_id) ON DELETE CASCADE"
        ")";
    
    const char *pending_sql = 
        "CREATE TABLE IF NOT EXISTS pending_gifts ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "user_id TEXT,"
        "nft_address TEXT UNIQUE,"
        "tx_hash TEXT,"
        "timestamp INTEGER,"
        "estimated_value REAL,"
        "status INTEGER DEFAULT 0,"  // 0=pending, 1=confirmed, 2=failed, 3=expired
        "expires_at INTEGER DEFAULT (strftime('%s', 'now') + 900),"  // 15 minutes
        "FOREIGN KEY(user_id) REFERENCES users(user_id)"
        ")";
    
    char *err_msg = NULL;
    int ret = SQLITE_OK;
    
    ret = sqlite3_exec(db, users_sql, NULL, NULL, &err_msg);
    if (ret != SQLITE_OK) {
        LOG_ERROR("Failed to create users table: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_close(db);
        db = NULL;
        return -1;
    }
    
    ret = sqlite3_exec(db, gifts_sql, NULL, NULL, &err_msg);
    if (ret != SQLITE_OK) {
        LOG_ERROR("Failed to create gifts table: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_close(db);
        db = NULL;
        return -1;
    }
    
    ret = sqlite3_exec(db, pending_sql, NULL, NULL, &err_msg);
    if (ret != SQLITE_OK) {
        LOG_ERROR("Failed to create pending_gifts table: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_close(db);
        db = NULL;
        return -1;
    }
    
    // Create indexes
    const char *indexes[] = {
        "CREATE INDEX IF NOT EXISTS idx_gifts_timestamp ON gifts(timestamp)",
        "CREATE INDEX IF NOT EXISTS idx_gifts_user ON gifts(user_id)",
        "CREATE INDEX IF NOT EXISTS idx_users_gift_count ON users(gift_count)",
        "CREATE INDEX IF NOT EXISTS idx_users_total_value ON users(total_value)",
        "CREATE INDEX IF NOT EXISTS idx_pending_expires ON pending_gifts(expires_at)",
        "CREATE INDEX IF NOT EXISTS idx_pending_user ON pending_gifts(user_id)"
    };
    
    for (size_t i = 0; i < sizeof(indexes) / sizeof(indexes[0]); i++) {
        if (sqlite3_exec(db, indexes[i], NULL, NULL, &err_msg) != SQLITE_OK) {
            LOG_WARN("Failed to create index %zu: %s", i + 1, err_msg);
            sqlite3_free(err_msg);
        }
    }
    
    LOG_INFO("Database initialized successfully");
    return 0;
}

int db_save_user(const User *user) {
    if (!db || !user || !user->user_id[0]) {
        return -1;
    }
    
    char escaped_username[256] = {0};
    char escaped_user_id[128] = {0};
    
    sql_escape(escaped_user_id, user->user_id, sizeof(escaped_user_id));
    sql_escape(escaped_username, user->username, sizeof(escaped_username));
    
    char sql[512];
    snprintf(sql, sizeof(sql),
            "INSERT OR IGNORE INTO users "
            "(user_id, username, join_date) "
            "VALUES ('%s', '%s', %lu)",
            escaped_user_id, 
            escaped_username, 
            (unsigned long)user->join_date);
    
    char *err_msg = NULL;
    int result = sqlite3_exec(db, sql, NULL, NULL, &err_msg);
    
    if (result != SQLITE_OK) {
        LOG_ERROR("Failed to save user %s: %s", user->user_id, err_msg);
        if (err_msg) sqlite3_free(err_msg);
        return -1;
    }
    
    LOG_DEBUG("User saved: %s (%s)", user->user_id, user->username);
    return 0;
}

bool db_get_user_wallet(const char *user_id, char *wallet, size_t size) {
    if (!db || !user_id || !wallet || size == 0) {
        return false;
    }
    
    char escaped_user_id[128] = {0};
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "SELECT ton_address FROM users WHERE user_id = '%s'",
            escaped_user_id);
    
    sqlite3_stmt *stmt;
    bool found = false;
    
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *addr = sqlite3_column_text(stmt, 0);
            if (addr) {
                strncpy(wallet, (const char *)addr, size - 1);
                wallet[size - 1] = '\0';
                found = true;
            }
        }
        sqlite3_finalize(stmt);
    } else {
        LOG_ERROR("Failed to prepare statement: %s", sqlite3_errmsg(db));
    }
    
    return found;
}

int db_update_user_wallet(const char *user_id, const char *ton_address) {
    if (!db || !user_id || !ton_address) {
        return -1;
    }
    
    char escaped_user_id[128] = {0};
    char escaped_address[96] = {0};
    
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    sql_escape(escaped_address, ton_address, sizeof(escaped_address));
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "UPDATE users SET ton_address = '%s' WHERE user_id = '%s'",
            escaped_address, escaped_user_id);
    
    char *err_msg = NULL;
    int result = sqlite3_exec(db, sql, NULL, NULL, &err_msg);
    
    if (result != SQLITE_OK) {
        LOG_ERROR("Failed to update wallet for user %s: %s", user_id, err_msg);
        if (err_msg) sqlite3_free(err_msg);
        return -1;
    }
    
    LOG_DEBUG("Wallet updated for user %s: %s", user_id, ton_address);
    return 0;
}

int db_save_gift(const char *user_id, const char *nft_address, 
                const char *tx_hash, double value) {
    if (!db || !user_id || !nft_address || !tx_hash) {
        return -1;
    }
    
    char escaped_user_id[128] = {0};
    char escaped_nft_address[256] = {0};
    char escaped_tx_hash[256] = {0};
    
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    sql_escape(escaped_nft_address, nft_address, sizeof(escaped_nft_address));
    sql_escape(escaped_tx_hash, tx_hash, sizeof(escaped_tx_hash));
    
    time_t now = time(NULL);
    
    // Start transaction
    char *err_msg = NULL;
    if (sqlite3_exec(db, "BEGIN TRANSACTION", NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to begin transaction: %s", err_msg);
        sqlite3_free(err_msg);
        return -1;
    }
    
    // Save gift
    char sql[512];
    snprintf(sql, sizeof(sql),
            "INSERT INTO gifts (user_id, nft_address, tx_hash, timestamp, value) "
            "VALUES ('%s', '%s', '%s', %lu, %.2f)",
            escaped_user_id, escaped_nft_address, escaped_tx_hash, 
            (unsigned long)now, value);
    
    if (sqlite3_exec(db, sql, NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to save gift: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return -1;
    }
    
    // Update user stats
    snprintf(sql, sizeof(sql),
            "UPDATE users SET "
            "last_gift = %lu, "
            "gift_count = gift_count + 1, "
            "total_value = total_value + %.2f "
            "WHERE user_id = '%s'",
            (unsigned long)now, value, escaped_user_id);
    
    if (sqlite3_exec(db, sql, NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to update user stats: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return -1;
    }
    
    // Commit transaction
    if (sqlite3_exec(db, "COMMIT", NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to commit transaction: %s", err_msg);
        sqlite3_free(err_msg);
        return -1;
    }
    
    LOG_INFO("Gift saved: user %s, NFT %s, value %.2f", user_id, nft_address, value);
    return 0;
}

uint32_t db_get_today_gift_count(const char *user_id) {
    if (!db || !user_id) {
        return 0;
    }
    
    char escaped_user_id[128] = {0};
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    tm_info->tm_hour = 0;
    tm_info->tm_min = 0;
    tm_info->tm_sec = 0;
    time_t today_start = mktime(tm_info);
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "SELECT COUNT(*) FROM gifts "
            "WHERE user_id = '%s' AND timestamp >= %lu",
            escaped_user_id, (unsigned long)today_start);
    
    sqlite3_stmt *stmt;
    uint32_t count = 0;
    
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            count = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
    }
    
    return count;
}

uint32_t db_get_total_gift_count(const char *user_id) {
    if (!db || !user_id) {
        return 0;
    }
    
    char escaped_user_id[128] = {0};
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "SELECT gift_count FROM users WHERE user_id = '%s'",
            escaped_user_id);
    
    sqlite3_stmt *stmt;
    uint32_t count = 0;
    
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            count = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
    }
    
    return count;
}

int db_save_pending_gift(const char *user_id, const char *nft_address,
                        const char *tx_hash, double value) {
    if (!db || !user_id || !nft_address) {
        return -1;
    }
    
    char escaped_user_id[128] = {0};
    char escaped_nft_address[256] = {0};
    char escaped_tx_hash[256] = {0};
    
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    sql_escape(escaped_nft_address, nft_address, sizeof(escaped_nft_address));
    sql_escape(escaped_tx_hash, tx_hash, sizeof(escaped_tx_hash));
    
    time_t now = time(NULL);
    time_t expires_at = now + 900; // 15 minutes
    
    char sql[512];
    snprintf(sql, sizeof(sql),
            "INSERT OR REPLACE INTO pending_gifts "
            "(user_id, nft_address, tx_hash, timestamp, estimated_value, expires_at) "
            "VALUES ('%s', '%s', '%s', %lu, %.2f, %lu)",
            escaped_user_id, escaped_nft_address, escaped_tx_hash,
            (unsigned long)now, value, (unsigned long)expires_at);
    
    char *err_msg = NULL;
    int result = sqlite3_exec(db, sql, NULL, NULL, &err_msg);
    
    if (result != SQLITE_OK) {
        LOG_ERROR("Failed to save pending gift: %s", err_msg);
        if (err_msg) sqlite3_free(err_msg);
        return -1;
    }
    
    LOG_DEBUG("Pending gift saved: user %s, NFT %s", user_id, nft_address);
    return 0;
}

int db_confirm_gift(const char *nft_address, const char *tx_hash) {
    if (!db || !nft_address || !tx_hash) {
        return -1;
    }
    
    char escaped_nft_address[256] = {0};
    char escaped_tx_hash[256] = {0};
    
    sql_escape(escaped_nft_address, nft_address, sizeof(escaped_nft_address));
    sql_escape(escaped_tx_hash, tx_hash, sizeof(escaped_tx_hash));
    
    // First get the pending gift info
    char select_sql[512];
    snprintf(select_sql, sizeof(select_sql),
            "SELECT user_id, estimated_value FROM pending_gifts "
            "WHERE nft_address = '%s' AND status = 0",
            escaped_nft_address);
    
    sqlite3_stmt *stmt;
    char user_id[64] = {0};
    double value = 0.0;
    
    if (sqlite3_prepare_v2(db, select_sql, -1, &stmt, NULL) != SQLITE_OK) {
        LOG_ERROR("Failed to prepare select statement: %s", sqlite3_errmsg(db));
        return -1;
    }
    
    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        LOG_ERROR("No pending gift found for NFT %s", nft_address);
        return -1;
    }
    
    const unsigned char *user_id_ptr = sqlite3_column_text(stmt, 0);
    if (user_id_ptr) {
        strncpy(user_id, (const char *)user_id_ptr, sizeof(user_id) - 1);
    }
    value = sqlite3_column_double(stmt, 1);
    
    sqlite3_finalize(stmt);
    
    // Start transaction
    char *err_msg = NULL;
    if (sqlite3_exec(db, "BEGIN TRANSACTION", NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to begin transaction: %s", err_msg);
        sqlite3_free(err_msg);
        return -1;
    }
    
    // Update pending gift status
    char update_sql[512];
    snprintf(update_sql, sizeof(update_sql),
            "UPDATE pending_gifts SET status = 1, tx_hash = '%s' "
            "WHERE nft_address = '%s'",
            escaped_tx_hash, escaped_nft_address);
    
    if (sqlite3_exec(db, update_sql, NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to update pending gift: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return -1;
    }
    
    // Save as completed gift
    if (db_save_gift(user_id, nft_address, tx_hash, value) != 0) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return -1;
    }
    
    // Commit transaction
    if (sqlite3_exec(db, "COMMIT", NULL, NULL, &err_msg) != SQLITE_OK) {
        LOG_ERROR("Failed to commit transaction: %s", err_msg);
        sqlite3_free(err_msg);
        return -1;
    }
    
    LOG_INFO("Gift confirmed: NFT %s, tx %s", nft_address, tx_hash);
    return 0;
}

int db_get_pending_gifts(const char *user_id, char **nft_addresses, size_t max_count) {
    if (!db || !user_id || !nft_addresses || max_count == 0) {
        return -1;
    }
    
    char escaped_user_id[128] = {0};
    sql_escape(escaped_user_id, user_id, sizeof(escaped_user_id));
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "SELECT nft_address FROM pending_gifts "
            "WHERE user_id = '%s' AND status = 0 AND expires_at > strftime('%%s', 'now') "
            "ORDER BY timestamp DESC LIMIT %lu",
            escaped_user_id, (unsigned long)max_count);
    
    sqlite3_stmt *stmt;
    int count = 0;
    
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        LOG_ERROR("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }
    
    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        const unsigned char *addr = sqlite3_column_text(stmt, 0);
        if (addr) {
            nft_addresses[count] = strdup((const char *)addr);
            if (!nft_addresses[count]) {
                // Cleanup on allocation failure
                for (int i = 0; i < count; i++) {
                    free(nft_addresses[i]);
                }
                sqlite3_finalize(stmt);
                return -1;
            }
            count++;
        }
    }
    
    sqlite3_finalize(stmt);
    return count;
}

int db_get_top_donors(User *top, size_t max_count, size_t *count) {
    if (!db || !top || !count || max_count == 0) {
        return -1;
    }
    
    char sql[256];
    snprintf(sql, sizeof(sql),
            "SELECT user_id, username, gift_count, total_value "
            "FROM users WHERE gift_count > 0 "
            "ORDER BY total_value DESC, gift_count DESC LIMIT %lu",
            (unsigned long)max_count);
    
    sqlite3_stmt *stmt;
    *count = 0;
    
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        LOG_ERROR("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }
    
    while (sqlite3_step(stmt) == SQLITE_ROW && *count < max_count) {
        User *user = &top[*count];
        memset(user, 0, sizeof(User));
        
        const unsigned char *user_id = sqlite3_column_text(stmt, 0);
        const unsigned char *username = sqlite3_column_text(stmt, 1);
        
        if (user_id) {
            strncpy(user->user_id, (const char *)user_id, sizeof(user->user_id) - 1);
        }
        
        if (username) {
            strncpy(user->username, (const char *)username, sizeof(user->username) - 1);
        }
        
        user->gift_count = sqlite3_column_int(stmt, 2);
        user->total_value = sqlite3_column_double(stmt, 3);
        
        (*count)++;
    }
    
    sqlite3_finalize(stmt);
    return 0;
}

void db_cleanup(void) {
    if (db) {
        // Clean up expired pending gifts
        sqlite3_exec(db, 
            "DELETE FROM pending_gifts WHERE expires_at <= strftime('%s', 'now') AND status = 0",
            NULL, NULL, NULL);
        
        sqlite3_close(db);
        db = NULL;
        LOG_INFO("Database connection closed");
    }
}
