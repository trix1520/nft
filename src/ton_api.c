#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <jansson.h>
#include <time.h>
#include <ctype.h>
#include "bot.h"
#include "utils.h"

struct MemoryStruct {
    char *memory;
    size_t size;
};

static size_t write_callback_ton(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    struct MemoryStruct *mem = (struct MemoryStruct *)userp;
    
    char *ptr = realloc(mem->memory, mem->size + realsize + 1);
    if (!ptr) return 0;
    
    mem->memory = ptr;
    memcpy(&(mem->memory[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->memory[mem->size] = '\0';
    
    return realsize;
}

static int ton_api_request(const char *method, const char *params, 
                          json_t **result, const Config *config) {
    if (!method || !result || !config) return -1;
    
    CURL *curl = curl_easy_init();
    if (!curl) {
        LOG_ERROR("Failed to initialize CURL");
        return -1;
    }
    
    char url[512];
    snprintf(url, sizeof(url), "%s/jsonRPC", config->ton_api_url);
    
    // Build JSON-RPC request
    char request[2048];
    snprintf(request, sizeof(request),
            "{\"id\":1,\"jsonrpc\":\"2.0\",\"method\":\"%s\",\"params\":%s}",
            method, params ? params : "{}");
    
    struct MemoryStruct chunk = {0};
    chunk.memory = malloc(1);
    chunk.size = 0;
    
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    
    if (config->ton_api_key[0]) {
        char auth_header[256];
        snprintf(auth_header, sizeof(auth_header), "X-API-Key: %s", config->ton_api_key);
        headers = curl_slist_append(headers, auth_header);
    }
    
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, strlen(request));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback_ton);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &chunk);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "NFT-Bot/1.0");
    
    CURLcode res = curl_easy_perform(curl);
    
    int ret = -1;
    if (res == CURLE_OK && chunk.memory) {
        LOG_DEBUG("TON API %s response: %s", method, chunk.memory);
        
        json_error_t error;
        json_t *root = json_loads(chunk.memory, 0, &error);
        
        if (root) {
            json_t *json_result = json_object_get(root, "result");
            json_t *error_obj = json_object_get(root, "error");
            
            if (json_result && json_is_object(json_result)) {
                *result = json_incref(json_result);
                ret = 0;
            } else if (error_obj) {
                const char *error_msg = json_dumps(error_obj, JSON_COMPACT);
                LOG_ERROR("TON API %s error: %s", method, error_msg);
                free((void*)error_msg);
            }
            json_decref(root);
        } else {
            LOG_ERROR("Failed to parse TON API JSON for %s: %s", method, error.text);
        }
    } else {
        LOG_ERROR("Failed to call TON API %s: %s", method, curl_easy_strerror(res));
    }
    
    curl_slist_free_all(headers);
    free(chunk.memory);
    curl_easy_cleanup(curl);
    
    return ret;
}

int validate_ton_address(const char *address) {
    if (!address || strlen(address) < 48 || strlen(address) > 48) {
        return 0;
    }
    
    // Check for valid TON address prefixes
    if (strncmp(address, "EQ", 2) != 0 && 
        strncmp(address, "UQ", 2) != 0 &&
        strncmp(address, "0:", 2) != 0) {
        return 0;
    }
    
    // Check for valid characters (base64url with some additions)
    for (int i = 0; i < 48; i++) {
        char c = address[i];
        if (!isalnum(c) && c != '_' && c != '-' && c != ':' && c != '=') {
            return 0;
        }
    }
    
    return 1;
}

int validate_nft_address(const char *nft_address) {
    return validate_ton_address(nft_address);
}

int get_nft_info(const char *nft_address, NFTInfo *info, const Config *config) {
    if (!nft_address || !info || !config) return -1;
    
    LOG_INFO("Fetching NFT info for: %s", nft_address);
    
    // Get basic address info
    char params[512];
    snprintf(params, sizeof(params), "{\"address\":\"%s\"}", nft_address);
    
    json_t *result = NULL;
    int ret = ton_api_request("getAddressInformation", params, &result, config);
    
    if (ret != 0 || !result) {
        LOG_ERROR("Failed to get NFT address info for %s", nft_address);
        return -1;
    }
    
    // Fill basic info
    strncpy(info->nft_address, nft_address, sizeof(info->nft_address) - 1);
    
    // Get balance
    json_t *balance = json_object_get(result, "balance");
    if (balance && json_is_integer(balance)) {
        info->estimated_value = json_integer_value(balance) / 1000000000.0;
    }
    
    // Check if it's an NFT (has NFT interface)
    json_t *interfaces = json_object_get(result, "interfaces");
    if (interfaces && json_is_array(interfaces)) {
        size_t index;
        json_t *value;
        json_array_foreach(interfaces, index, value) {
            const char *iface = json_string_value(value);
            if (iface && (strstr(iface, "nft") || strstr(iface, "NFT"))) {
                info->is_verified = 1;
                LOG_DEBUG("NFT interface detected: %s", iface);
            }
        }
    }
    
    // Try to get collection info
    if (config->ton_api_key[0]) {
        json_t *collection_result = NULL;
        snprintf(params, sizeof(params), "{\"nft_item\":\"%s\"}", nft_address);
        
        if (ton_api_request("getNftCollection", params, &collection_result, config) == 0) {
            if (collection_result) {
                json_t *addr = json_object_get(collection_result, "address");
                if (addr && json_is_string(addr)) {
                    strncpy(info->collection_address, 
                           json_string_value(addr),
                           sizeof(info->collection_address) - 1);
                }
                
                json_t *metadata = json_object_get(collection_result, "metadata");
                if (metadata && json_is_object(metadata)) {
                    json_t *image = json_object_get(metadata, "image");
                    if (image && json_is_string(image)) {
                        strncpy(info->metadata_url,
                               json_string_value(image),
                               sizeof(info->metadata_url) - 1);
                    }
                }
                json_decref(collection_result);
            }
        }
        
        // Try to get NFT item info (owner)
        json_t *nft_result = NULL;
        if (ton_api_request("getNftItem", params, &nft_result, config) == 0) {
            if (nft_result) {
                json_t *owner = json_object_get(nft_result, "owner");
                if (owner && json_is_object(owner)) {
                    json_t *owner_addr = json_object_get(owner, "address");
                    if (owner_addr && json_is_string(owner_addr)) {
                        strncpy(info->owner_address,
                               json_string_value(owner_addr),
                               sizeof(info->owner_address) - 1);
                    }
                }
                json_decref(nft_result);
            }
        }
    }
    
    if (result) {
        json_decref(result);
    }
    
    LOG_INFO("NFT info retrieved: %s, verified: %d, owner: %s", 
             info->nft_address, info->is_verified, info->owner_address);
    
    return 0;
}

int check_nft_ownership(const char *nft_address, const char *owner_address, const Config *config) {
    if (!nft_address || !owner_address || !config) return -1;
    
    NFTInfo info;
    memset(&info, 0, sizeof(info));
    
    if (get_nft_info(nft_address, &info, config) != 0) {
        LOG_ERROR("Failed to get NFT info for ownership check");
        return -1;
    }
    
    if (!info.owner_address[0]) {
        LOG_ERROR("No owner address in NFT info");
        return -1;
    }
    
    // Normalize addresses for comparison
    char normalized_nft_owner[64] = {0};
    char normalized_user_addr[64] = {0};
    
    strncpy(normalized_nft_owner, info.owner_address, sizeof(normalized_nft_owner) - 1);
    strncpy(normalized_user_addr, owner_address, sizeof(normalized_user_addr) - 1);
    
    // Remove "0:" prefix if present
    if (strncmp(normalized_nft_owner, "0:", 2) == 0) {
        memmove(normalized_nft_owner, normalized_nft_owner + 2, strlen(normalized_nft_owner) - 1);
    }
    
    if (strncmp(normalized_user_addr, "0:", 2) == 0) {
        memmove(normalized_user_addr, normalized_user_addr + 2, strlen(normalized_user_addr) - 1);
    }
    
    // Compare
    if (strcmp(normalized_nft_owner, normalized_user_addr) == 0) {
        LOG_INFO("Ownership verified: %s owns %s", owner_address, nft_address);
        return 0;
    }
    
    LOG_ERROR("Ownership mismatch: NFT owned by %s, user claims %s", 
              info.owner_address, owner_address);
    return -1;
}

double estimate_nft_value(const NFTInfo *info) {
    if (!info) return 0.0;
    
    double value = 0.1; // Base value
    
    // Value factors
    if (info->is_verified) {
        value *= 2.0; // Verified NFT
    }
    
    if (info->metadata_url[0]) {
        value *= 1.5; // Has metadata
    }
    
    if (info->collection_address[0]) {
        value *= 3.0; // Part of a collection
        
        // Check for known valuable collections
        const char *valuable_collections[] = {
            "EQDvRFMYLixB8TGhyB_xn2MThpB5zK3qIu-rcnw",  // Example collection
            "EQC-3wVlB_SsoVH8NJ9lqN-6KGrG0hTQcP9MLtUXAcOBkVYh",  // Another example
            NULL
        };
        
        for (int i = 0; valuable_collections[i]; i++) {
            if (strstr(info->collection_address, valuable_collections[i])) {
                value *= 10.0; // Valuable collection multiplier
                break;
            }
        }
    }
    
    LOG_DEBUG("NFT value estimated: %.2f TON for %s", value, info->nft_address);
    return value;
}

int get_ton_balance(const char *address, double *balance, const Config *config) {
    if (!address || !balance || !config) return -1;
    
    char params[512];
    snprintf(params, sizeof(params), "{\"address\":\"%s\"}", address);
    
    json_t *result = NULL;
    int ret = ton_api_request("getAddressInformation", params, &result, config);
    
    if (ret != 0 || !result) {
        return -1;
    }
    
    json_t *json_balance = json_object_get(result, "balance");
    if (json_balance && json_is_integer(json_balance)) {
        // Convert nanotons to TON
        *balance = json_integer_value(json_balance) / 1000000000.0;
        ret = 0;
    } else {
        ret = -1;
    }
    
    if (result) {
        json_decref(result);
    }
    
    return ret;
}

int check_nft_transfer(const char *nft_address, const char *from_address, 
                      const char *to_address, const Config *config) {
    if (!nft_address || !from_address || !to_address || !config) return -1;
    
    LOG_INFO("Checking NFT transfer: %s -> %s (NFT: %s)", 
             from_address, to_address, nft_address);
    
    // Get recent transactions for the NFT
    char params[512];
    snprintf(params, sizeof(params), 
            "{\"address\":\"%s\",\"limit\":20,\"archival\":true}", 
            nft_address);
    
    json_t *result = NULL;
    int ret = ton_api_request("getTransactions", params, &result, config);
    
    if (ret != 0 || !result) {
        LOG_ERROR("Failed to get transactions for NFT %s", nft_address);
        return -1;
    }
    
    ret = -1; // Assume not found
    
    // Parse transactions array
    if (json_is_array(result)) {
        size_t index;
        json_t *value;
        
        json_array_foreach(result, index, value) {
            if (!json_is_object(value)) continue;
            
            // Check for NFT transfer
            json_t *in_msg = json_object_get(value, "in_msg");
            if (!in_msg || !json_is_object(in_msg)) continue;
            
            json_t *source = json_object_get(in_msg, "source");
            json_t *destination = json_object_get(in_msg, "destination");
            json_t *op_code = json_object_get(in_msg, "op_code");
            
            if (!source || !destination || !op_code) continue;
            
            const char *src = json_string_value(source);
            const char *dst = json_string_value(destination);
            int op = json_integer_value(op_code);
            
            // NFT transfer opcodes (simplified)
            if (op == 0x5fcc3d14 || op == 0x05138d91) { // Common NFT transfer opcodes
                // Normalize addresses for comparison
                char normalized_src[64] = {0};
                char normalized_dst[64] = {0};
                char normalized_from[64] = {0};
                char normalized_to[64] = {0};
                
                if (src) strncpy(normalized_src, src, sizeof(normalized_src) - 1);
                if (dst) strncpy(normalized_dst, dst, sizeof(normalized_dst) - 1);
                strncpy(normalized_from, from_address, sizeof(normalized_from) - 1);
                strncpy(normalized_to, to_address, sizeof(normalized_to) - 1);
                
                // Remove "0:" prefix if present
                if (strncmp(normalized_src, "0:", 2) == 0) {
                    memmove(normalized_src, normalized_src + 2, strlen(normalized_src) - 1);
                }
                if (strncmp(normalized_dst, "0:", 2) == 0) {
                    memmove(normalized_dst, normalized_dst + 2, strlen(normalized_dst) - 1);
                }
                if (strncmp(normalized_from, "0:", 2) == 0) {
                    memmove(normalized_from, normalized_from + 2, strlen(normalized_from) - 1);
                }
                if (strncmp(normalized_to, "0:", 2) == 0) {
                    memmove(normalized_to, normalized_to + 2, strlen(normalized_to) - 1);
                }
                
                // Compare addresses
                if (strcmp(normalized_src, normalized_from) == 0 &&
                    strcmp(normalized_dst, normalized_to) == 0) {
                    
                    json_t *hash = json_object_get(value, "hash");
                    if (hash && json_is_string(hash)) {
                        LOG_INFO("NFT transfer found: %s -> %s, hash: %s",
                                from_address, to_address, json_string_value(hash));
                        ret = 0;
                        break;
                    }
                }
            }
        }
    }
    
    if (result) {
        json_decref(result);
    }
    
    return ret;
}
