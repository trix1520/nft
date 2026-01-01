#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <pthread.h>
#include "utils.h"

static FILE *log_file = NULL;
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static int log_level = LOG_LEVEL_INFO;

static const char *level_names[] = {
    "ERROR",
    "WARN",
    "INFO",
    "DEBUG"
};

int logger_init(const char *log_file_path) {
    pthread_mutex_lock(&log_mutex);
    
    // Close previous log file if any
    if (log_file && log_file != stderr && log_file != stdout) {
        fclose(log_file);
    }
    
    if (log_file_path && log_file_path[0] != '\0') {
        log_file = fopen(log_file_path, "a");
        if (!log_file) {
            // Fallback to stderr
            log_file = stderr;
            pthread_mutex_unlock(&log_mutex);
            LOG_ERROR("Failed to open log file %s, using stderr", log_file_path);
            return -1;
        }
        // Line buffered for log files
        setvbuf(log_file, NULL, _IOLBF, 0);
    } else {
        log_file = stderr;
    }
    
    pthread_mutex_unlock(&log_mutex);
    return 0;
}

void log_message(int level, const char *format, ...) {
    if (level < 0 || level > 3 || level > log_level) return;
    
    pthread_mutex_lock(&log_mutex);
    
    if (!log_file) {
        log_file = stderr;
    }
    
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    
    char timestamp[64];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    
    // Print timestamp and level
    fprintf(log_file, "[%s] [%s] ", timestamp, level_names[level]);
    
    // Print message
    va_list args;
    va_start(args, format);
    vfprintf(log_file, format, args);
    va_end(args);
    
    fprintf(log_file, "\n");
    
    pthread_mutex_unlock(&log_mutex);
}

void logger_cleanup(void) {
    pthread_mutex_lock(&log_mutex);
    
    if (log_file && log_file != stderr && log_file != stdout) {
        fclose(log_file);
        log_file = NULL;
    }
    
    pthread_mutex_unlock(&log_mutex);
}

int process_nft_data(const char *data) {
    // Placeholder for NFT data processing
    if (!data) return -1;
    LOG_DEBUG("Processing NFT data: %s", data);
    return 0;
}
