#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include "bot.h"
#include "db.h"
#include "utils.h"

#define DEFAULT_CONFIG "/etc/nft-bot/config.json"
#define LOCAL_CONFIG "./config.json"
#define PID_FILE "/var/run/nft-bot.pid"

static volatile sig_atomic_t running = 1;

void signal_handler(int sig) {
    (void)sig;
    running = 0;
}

void write_pid_file(void) {
    FILE *fp = fopen(PID_FILE, "w");
    if (fp) {
        fprintf(fp, "%d\n", getpid());
        fclose(fp);
    }
}

void remove_pid_file(void) {
    unlink(PID_FILE);
}

void daemonize(void) {
    pid_t pid = fork();
    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);
    
    if (setsid() < 0) exit(EXIT_FAILURE);
    
    pid = fork();
    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);
    
    umask(0);
    chdir("/");
    
    close(STDIN_FILENO);
    close(STDOUT_FILENO);
    close(STDERR_FILENO);
    
    write_pid_file();
}

void print_usage(const char *program_name) {
    printf("Usage: %s [OPTIONS]\n", program_name);
    printf("\nOptions:\n");
    printf("  --daemon    Run as daemon\n");
    printf("  --help      Show this help message\n");
    printf("  --version   Show version information\n");
    printf("\nExamples:\n");
    printf("  %s                 # Run in foreground\n", program_name);
    printf("  %s --daemon        # Run as daemon\n", program_name);
}

void print_version(void) {
    printf("NFT Telegram Bot v1.0.0\n");
    printf("TON API Integration\n");
    printf("Built: %s %s\n", __DATE__, __TIME__);
}

int main(int argc, char *argv[]) {
    int daemon_mode = 0;
    int show_version = 0;
    
    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--daemon") == 0) {
            daemon_mode = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            print_version();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }
    
    // Setup signal handlers
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGHUP, SIG_IGN);
    
    // Load configuration
    Config config;
    memset(&config, 0, sizeof(Config));
    
    if (load_config(DEFAULT_CONFIG, &config) != 0) {
        LOG_WARN("Failed to load config from %s, trying %s", DEFAULT_CONFIG, LOCAL_CONFIG);
        if (load_config(LOCAL_CONFIG, &config) != 0) {
            fprintf(stderr, "Failed to load config from both locations\n");
            return 1;
        }
    }
    
    // Initialize logger
    if (logger_init(config.log_file) != 0) {
        fprintf(stderr, "Failed to initialize logger with file: %s\n", config.log_file);
        return 1;
    }
    
    LOG_INFO("Starting NFT Telegram Bot v1.0.0");
    LOG_INFO("TON API Key: %.8s...", config.ton_api_key);
    
    if (daemon_mode) {
        LOG_INFO("Running in daemon mode");
        daemonize();
    }
    
    // Initialize database
    LOG_INFO("Initializing database: %s", config.database);
    if (db_init(config.database) != 0) {
        LOG_ERROR("Failed to initialize database");
        logger_cleanup();
        return 1;
    }
    
    // Initialize bot
    LOG_INFO("Initializing bot with token: %.10s...", config.bot_token);
    if (bot_init(config.bot_token) != 0) {
        LOG_ERROR("Failed to initialize bot");
        db_cleanup();
        logger_cleanup();
        return 1;
    }
    
    LOG_INFO("Bot started successfully");
    if (config.owner_address[0]) {
        LOG_INFO("Owner address: %s", config.owner_address);
    }
    LOG_INFO("Database: %s", config.database);
    LOG_INFO("Log file: %s", config.log_file[0] ? config.log_file : "stderr");
    LOG_INFO("Max gifts per day: %u", config.max_gifts_per_day);
    LOG_INFO("Min gift value: %.2f TON", config.min_gift_value);
    
    // Main event loop
    int iteration = 0;
    while (running) {
        bot_process();
        usleep(100000); // 100ms
        
        // Log heartbeat every 100 iterations (10 seconds)
        iteration++;
        if (iteration % 100 == 0) {
            LOG_DEBUG("Bot heartbeat - iteration %d", iteration);
        }
        
        // Check if we should reload config every hour
        if (iteration % 36000 == 0) { // 36000 * 100ms = 1 hour
            LOG_INFO("Checking for configuration updates...");
            Config new_config;
            if (load_config(DEFAULT_CONFIG, &new_config) == 0) {
                // Check if bot token changed
                if (strcmp(config.bot_token, new_config.bot_token) != 0) {
                    LOG_WARN("Bot token changed, restart required");
                    running = 0;
                }
                config = new_config;
            }
        }
    }
    
    // Cleanup
    LOG_INFO("Shutting down bot...");
    bot_cleanup();
    db_cleanup();
    
    if (daemon_mode) {
        remove_pid_file();
    }
    
    LOG_INFO("Bot stopped gracefully");
    logger_cleanup();
    
    return 0;
}
